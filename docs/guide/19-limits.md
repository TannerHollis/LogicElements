# Limits and known problems

This chapter lists what LogicElements can't do, and what it does wrong today. Read it before a circuit controls something real. Each problem was found while writing this guide, and the text says whether it was seen in a run or only in the code.

> **In this chapter:** You learn the following:
>
> - Which problems to avoid, and how.
> - Which limits are by design.
> - What nobody has tested.

<a id="checklist"></a>

## Before you trust a program

Go through the following list for each circuit that matters:

1. Compile with the profile of your board, and with `scan_rate_hz`.
2. Read the listing. Each element needs its instruction, and no input may read `FALSE` or `0.0f` by surprise.
3. Run it on your computer, with inputs that should cause a reaction, and with inputs that shouldn't.
4. On the board, measure the longest scan.
5. Give each output a [safe value](04-circuits-and-elements.md#safe). Stop the program on the board, and check the pins.
6. Make sure that your firmware checks the result of every scan.
7. Have something outside the microcontroller that makes the machine safe.

<a id="compiler"></a>

## Problems in the compiler

The following problems were all seen in a run.

| Problem | What to do | Details |
| --- | --- | --- |
| The property `alpha` of `LPF` and `DERIVATIVE` has no effect | Connect a constant to the port `alpha` | [Chapter 11](11-timers-and-control.md#filters) |
| The port `out` of `PHASOR_3P` gives phase C | Use `phasor_a`, `phasor_b`, and `phasor_c` | [Elements](A-elements.md#phasors) |
| A custom node with a number below 128 runs a built-in function. The profile for the STM32F401 has such numbers. | Use 128 to 255 | [Chapter 16](16-custom-nodes.md#describe) |
| A register with `retentive` but without `id` isn't kept | Write the name as `name` and as `id` | [Chapter 14](14-storage-and-swaps.md#retained) |

<a id="runtime"></a>

## Problems in the runtime

The following problem was seen in a run:

- **Force is a single write.** The program or the port overwrites the value in the next scan. See [chapter 8](08-scan-cycle.md#force).

The following ones come from reading the code, and weren't tried:

- `le monitor` shows outputs in the wrong place if the program was compiled without the profile of the board.
- Nothing in the repository sets a key for [signatures](09-program-file.md#sign), so boards run any program.
- The STM32 port keeps programs in memory only, and reading the ADC and the serial port isn't written yet.
- The settings in `ports/template` use names that the runtime doesn't define.

<a id="design"></a>

## Limits by design

The following limits belong to the concept, and the defaults can be changed in `le_config.h`:

| What | Limit |
| --- | --- |
| Memory for signals and states | 2048 bytes |
| Size of a program | 2048 bytes per slot, 3 slots |
| Pins | 64 digital inputs, 64 digital outputs, 16 analog each |
| Aliases | 32, with up to 7 characters |
| Window of `RMS` and `MOVING_AVG` | 32 values |
| Points of `LUT_1D` | 16 |
| Samples per period of a phasor | 64 |
| Pulses at the same time | 8 |
| [Records of signals](15-communicate.md#records) | 4 at the same time, with up to 16 signals each |

Other limits can't be changed with a setting:

- All numbers are 32-bit. A floating-point value has about seven digits. A `TOTALIZER` that has reached a large sum no longer notices small additions.
- Records of signals are in RAM only, and are lost with the power.
- There is one program, and one scan rate. There are no tasks with priorities.
- There are no subroutines, and no loops that depend on data.
- The virtual machine has no protection against electromagnetic interference, and no redundancy.

## Accuracy

The examples in this guide compare the runtime with calculations by hand, on ideal signals. The largest differences are these:

| Quantity | Difference | Reason |
| --- | --- | --- |
| Timers | Up to one period | Changes happen only at a scan |
| Trip time of `OVERCURRENT_51` | 9 to 14 ms longer, at 960 Hz | The phasor needs a period to see the fault |
| `RMS`, `LPF` | None in four digits | |
| Operate and restraint current, impedance | None in three digits | |

Noise, harmonics, an offset in the current, and saturated transformers weren't tested.

<a id="untested"></a>

## What nobody has tested

- **Any microcontroller.** Times, memory, and the behavior of flash are estimates or come from the code.
- **The estimate of the scan time.** The 600 ns per cycle are a value in a file. The cost of a sine or an exponential function is counted as low as an addition.
- **Linux and macOS,** for this guide. The build files support them.
- **Any standard.** LogicElements isn't certified for functional safety, or as a protective relay.

## Security

The serial port has no password. Whoever reaches it controls the machine. [Chapter 15](15-communicate.md#security) describes what that means, and what a signature does and doesn't protect.

## What to remember

- Read the listing. A missing net isn't an error, and shows up as `FALSE` or `0.0f`.
- A swap finds timers and registers by their number. Keep them in order, or select the new program instead.
- Nothing here was tested on a real board, so your own tests count.

This was the last chapter. The appendixes are for looking things up, starting with the [elements](A-elements.md).
