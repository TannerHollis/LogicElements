# The compiler

The compiler turns a drawing into a list of instructions. This chapter follows a circuit through it, shows how one instruction is built, and finds the place of a setting in the file.

> **In this chapter:** You learn the following:
>
> - What the compiler does, step by step.
> - How eight bytes describe an instruction.
> - Where the settings of timers and filters go.

<a id="steps"></a>

## The steps

The following figure shows the steps of the compiler, in order.

![Eight steps: read, expand, optimize, order, place, emit, check, and pack.](figures/06-pipeline.svg "From circuit to program")

The steps do the following:

1. **Read.** It parses the JSON, looks up [every name](04-circuits-and-elements.md#checks), and replaces variables and formulas with numbers. If a name doesn't exist, it stops here.
2. **Expand.** It turns each [HDL block](05-hdl-blocks.md) into elements and nets.
3. **Optimize.** It removes and combines elements. [The next chapter](07-optimizer.md) covers this step.
4. **Order.** It sorts the elements so that each one comes after the elements that feed it.
5. **Place.** It gives every signal [an address](08-scan-cycle.md#regions), and lets signals share one when they aren't needed at the same time.
6. **Emit.** It writes the instructions and the starting state.
7. **Check.** If you pass a board profile, it compares the program with the limits of the board.
8. **Pack.** It puts everything into [chunks with checksums](09-program-file.md).

The compiler is one library, `le_compiler`, written in C++17. The command `le compile`, the Python package, and the tests all call it, so they give the same bytes for the same circuit.

<a id="order"></a>

## Order, and what happens in a circle

In the pump, `HIGH` needs `AMPS`, so `AMPS` comes first. For most circuits, an order like this exists, and every signal then gets through the whole circuit in one scan.

If the output of an element leads back to its own input, no such order exists. One of the elements has to read a value from the previous scan. To control which one, put a register into the loop, or write the loop as an HDL block with a `reg`.

<a id="sharing"></a>

## Sharing memory

Each intermediate result needs a place, but only until the last element has read it. The compiler tracks this, and reuses places. In the pump, `HIGH`, `OVERLOAD`, and `HALT` all use `%B[2]`:

```output
[0001]  CMP_GT         0x00      %F[1]        %F[0]        -> %B[2]
[0002]  TON            #0        %B[2]        -            -> %B[2]
[0003]  SR             0x00      %B[2]        %DIN[0]       -> %B[1]
[0004]  OR             0x00      %DIN[1]       %B[2]        -> %B[2]
```

This is safe, because line 3 is the last one that needs the timer on its own, and line 4 reads `%B[2]` before it writes it.

Latches such as `RUN` and `ALARM` can't share. They need their value in the next scan, so they keep `%B[0]` and `%B[1]` for themselves.

> **Note:** Python's `disassembly_text` writes the shared places as `T_B[0]` and `T_F[0]`, with a T for temporary. The command `le disasm` has only the file to go by, and shows them as ordinary registers, such as `%B[2]`.

<a id="instruction"></a>

## One instruction

Every instruction has eight bytes. The following figure shows the second instruction of the pump.

![Eight bytes: 60 is the opcode, 00 the modifier, 01 80 the first input, 00 80 the second input, and 02 40 the output.](figures/06-instruction.svg "The instruction CMP_GT %F1 %F0 -> %B2")

It has the following fields:

- **Opcode**, one byte: what to do. [Instructions](D-instructions.md) lists them.
- **Modifier**, one byte: which inputs to invert, or which timer or filter to use.
- **Three addresses**, two bytes each: two inputs and one output. `0xFFFF` means that the field isn't used.

An element with more inputs or outputs, such as a multiplexer or a relay, becomes a *block call*. Its instruction points to a list of addresses in a separate part of the file. The disassembler writes the list in brackets, inputs first:

```output
[0002]  MUX            fn:0x01   BLK[0]       -            -> 3->1 [T_B[0] %B[0] TRUE | T_B[0]]
```

### Worked example: read an instruction by hand

The bytes are `60 00 01 80 00 80 02 40`, and numbers have their low byte first. The fields are as follows:

- Opcode `0x60` is `CMP_GT`, greater than.
- Modifier `0x00` means that nothing is inverted.
- The first input is `0x8001`. Floating-point registers [start at `0x8000`](08-scan-cycle.md#regions), so this is `%F1`.
- The second input is `0x8000`, which is `%F0`.
- The output is `0x4002`. `0x4000` is the region of Boolean registers, so this is `%B2`.

So the instruction means `%B2 = %F1 > %F0`. The disassembler says the same in line 1.

<a id="settings"></a>

## Where settings go

A timer needs more than an instruction. It needs its preset, the time when it started, and its state. The runtime keeps these in a C structure, as in the following shortened version:

```c
typedef struct {
    uint32_t start_time_ms;
    uint32_t preset_ms;
    uint32_t elapsed_ms;
    bool     prev_in;
    bool     q;
} le_timer_state_t;
```

The compiler writes this structure, filled in, into a part of the file that is called the *state image*. The loader copies it to memory as it is. So the board never has to read a property by name.

> **Key idea:** Settings aren't in the instructions. They're part of the starting state. That makes loading fast and small. When you
> [replace a running program](14-storage-and-swaps.md#takes-over), the runtime has to keep the two apart.

<a id="example-settings"></a>

### Worked example: find the delay in the file

The pump has one timer and one scaler, so its state image starts with the timer. `start_time_ms` takes bytes 0 to 3, and `preset_ms` bytes 4 to 7. If you change the delay from 2 s to 5 s, the preset goes from 2000 = `0x07D0` to 5000 = `0x1388`. Only its two low bytes differ, so
exactly the bytes 4 and 5 of the state image have to change.

The script `ch06_settings.py` compiles both, and compares them chunk by chunk:

```output
sizes: 293 293
HEAD: bytes [40, 41, 42, 43] differ
INST: same
STAT: same
SIMG: bytes [4, 5] differ
  as 32-bit numbers: 2000 5000 ms
RIMG: same
TIME: same
```

`SIMG` is the state image. The four bytes in `HEAD` are a checksum over the content.

<a id="profile"></a>

## The board profile

A *board profile* is a JSON file with the extension `.leconfig`. It lists what a board has: pins, memory, speed, and features. Pass it with `-b`:

```powershell
build/guide/tools/le.exe compile docs/guide/examples/pump.json `
    -b ports/stm32/stm32f401.leconfig -o build/pump.lebin
```

The compiler then refuses circuits that don't fit. The following list shows messages for circuits that are too much for a board:

- `Circuit uses 1 digital inputs (%DIN), but target board 'STM32F401RE-Nucleo' only supports up to 16.` The circuit has only one input, but on pin 40. The message doesn't name the pin.
- `Circuit requires 3508 bytes of RAM … but target board … has a 2048-byte RAM workspace.` This one had 250 timers.
- `Compiled binary size (610 bytes) exceeds slot storage capacity (512 bytes) of target board 'Small board'.` This is the feeder relay with the profile `docs/guide/examples/small_board.leconfig`. The same message adds that the board has protection disabled.
- `Circuit requires … bytes element state + … bytes event recorder samples …`, if a [record](15-communicate.md#records) is too long. A [list of changes](15-communicate.md#changes) shows up as `… bytes sequence of events`.
- `Timing Error …`, if a scan [takes too long](10-timing.md#budget).

Always pass a profile when you compile for hardware. With a profile, the program also reserves all pins of the board and not only the ones it uses. The pump then has 417 bytes instead of 293.

## What to remember

- The compiler orders elements so that a signal gets through the circuit in one scan, unless there is a loop.
- An instruction has eight bytes: opcode, modifier, two inputs, and one output.
- Settings are in the state image, which the board copies without reading it.
- Compile with a board profile.

Next, [The optimizer](07-optimizer.md) looks at the step that changes your circuit.
