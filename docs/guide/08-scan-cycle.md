# The scan cycle

The virtual machine does one thing: it goes through the list of instructions from top to bottom, again and again. Each pass is a *scan*. This chapter shows what a scan sees, what it misses, and how you watch or change signals from outside.

> **In this chapter:** You learn the following:
>
> - What happens in a scan, and in which order.
> - Why short signals get lost.
> - Where each signal is in memory, and how to read its address.
> - What forcing and pulsing a signal does.

<a id="scan"></a>

## Read, run, write

The following figure shows two scans. Three things happen in each one, always in the same order.

![Each period consists of reading the inputs, running the instructions, writing the outputs, and free time. A short signal that falls into the free time is missed.](figures/08-scan.svg "Two scans, and two signals on an input pin")

1. **Read.** The port copies all input pins into the process image.
2. **Run.** The virtual machine goes through all instructions once. They see only the process image, and never a pin.
3. **Write.** The port copies the outputs from the process image to the pins.

The rest of the period is free. The main loop uses it for the serial port and for storage.

> **Key idea:** During a scan, the inputs stand still. If two instructions read `%DIN0`, they get the same value, even if the pin changes between them. This is what makes a circuit predictable.

<a id="missed"></a>

## What a scan misses

A signal that comes and goes between two reads leaves no trace. The script `ch08_scan.py` presses START twice, once too briefly and once long enough:

```output
A START pulse that ends before the scan:
  pump = 0
A START pulse that lasts through one scan:
  pump = 1
```

To be sure that a signal is seen, it has to last longer than one period. At 100 scans per second, that is 10 ms. If an input can be shorter, have your port catch it, for example with an interrupt or a hardware counter, and hand over the result.

### Worked example: the longest reaction time

How long can it take until an output reacts to a pin, at 100 scans per second? In the worst case, the pin changes right after it was read. The change then waits for a whole period $T$, and takes the scan itself, $t_\text{scan}$, to get to the output:

```math
t_\text{max} = T + t_\text{scan} \qquad \text{(8.1)}
```

With $T = 10$ ms and an estimated scan of 0.01 ms, the longest reaction is 10.01 ms. If the signal has to pass a register of an [HDL block](05-hdl-blocks.md#registers), add one period for each register.

<a id="image"></a>

## The process image

A board doesn't know the names in your circuit file. `START` and `PUMP` stay on your computer, because text would take memory and time. The board only knows places in memory, and the process image is the block that holds them: one place for each signal.

You meet these places in three situations:

- The listing shows them instead of names, such as `%B[2]`. To read it, you need to know what the letters mean.
- A connected computer uses them to [watch or change a signal](#set).
- Your [custom nodes](16-custom-nodes.md) get them as arguments.

When a program loads, the runtime cuts the block to the sizes that the program asks for, as the following figure shows.

![One block of memory, divided into bits for inputs, outputs, and Boolean registers, and numbers for floating-point, integer, complex, and analog values.](figures/08-memory.svg "The process image in memory")

<a id="regions"></a>

### Regions and addresses

An address is a number of 16 bits. That is enough for every signal, and small enough for three of them to fit into one [instruction](06-compiler.md#instruction). The upper bits say what kind of signal it is, which is called the *region*. The lower bits count within the region. The following table lists the regions.

| Region | Written as | First address | One place holds |
| --- | --- | --- | --- |
| Digital inputs | `%DIN0` | `0x0000` | One bit |
| Digital outputs | `%DOUT0` | `0x1000` | One bit |
| Analog inputs | `%AIN0` | `0x2000` | A floating-point number |
| Analog outputs | `%AOUT0` | `0x3000` | A floating-point number |
| Boolean registers | `%B0` | `0x4000` | One bit |
| Integer registers | `%N0` | `0x6000` | A 32-bit integer |
| Floating-point registers | `%F0` | `0x8000` | A floating-point number |
| Complex registers | `%C0` | `0xA000` | Two floating-point numbers |
| Constants | `TRUE`, `0.0f` | `0xC000` | A fixed value, such as 0, 1, or 60 |

For example, `0x8001` is in the region that starts at `0x8000`, and is place 1 there. So it's `%F1`, the second floating-point register.

The part before the number says what the signal is, and it has only this one spelling. The four regions with `IN` and `OUT` are copies of the pins, and [your circuit says which pin is which](04-circuits-and-elements.md#pins). The registers hold everything in between, such as the result of a comparison. The compiler hands them out, so you never choose a number, and it can change when you edit the circuit. If you give a register an `address`, the compiler stops with a message.

> **Tip:** Don't write the number of a register into a program on your computer. Give the signal an [alias](04-circuits-and-elements.md#aliases), and look it up by name.

### Memory

The process image shares its memory with the state of timers and filters. This block is called the *workspace*. [Records of signals](15-communicate.md#records) are at its end. With the default settings, the workspace has 2048 bytes. If a program needs more, the loader refuses it with status -5.

Boolean values take one bit each. An access to an address outside its region stops the scan with status -6.

<a id="loop"></a>

## The main loop

Your firmware calls the runtime in a loop. The following one is complete, apart from starting things up:

```c
while (1) {
    uint32_t now_us = (uint32_t)hal->get_time_us();
    if (le_vm_scan_due(&vm, now_us)) {
        le_port_read_inputs(&vm.image);
        le_vm_step_us(&vm, now_us);
        le_port_write_outputs(&vm.image);
    }
    le_comms_cli_pump(&comms, &cli, hal);
}
```

`le_vm_scan_due` says whether the next period has begun. It counts from the time when the last scan was *due* and not from when it ran, so small delays don't add up.

The result of `le_vm_step_us` matters. If it isn't `LE_OK`, the scan stopped halfway. Outputs with a [safe value](04-circuits-and-elements.md#safe) have taken it. The others are a mix of old and new values.

The loop also writes the outputs while the program is stopped. Keep it that way, because that's how the safe values reach the pins.

> **Caution:** The loop in this example, like the ones in the older documents, ignores the result of `le_vm_step_us`. In firmware that controls something real, check it, and call `le_port_deenergize_outputs` if the scan failed.

<a id="set"></a>

## Watch and change signals from outside

While a program runs, a connected computer can read the process image, and change it in two ways:

- **Set** gives a signal a value, once.
- **Pulse** sets a Boolean signal to true for a time, and then back to false. It [holds an output on](#pulse), even against the program.

A set writes into the process image between two scans, so the program has the last word. If an instruction writes the same signal, the value is gone after the next scan. The script sets the output of the running pump to off:

```output
Set the output to off, then scan once:
  before the scan: pump = 0
  after the scan:  pump = 1
```

> **Important:** Nothing holds a value that you set. Don't rely on it to keep a machine off. On a real board, an input that you set also lasts only until the port reads the pins again. If you know other controllers, this isn't what they call *force*.

A pulse of an input or a register works the same way. It's useful for signals that nothing else writes, such as a start command from a computer. The following line shows the input during a pulse of 0.05 s, at 10 ms per scan:

```output
A 0.05 s pulse on the alias START, at 10 ms per scan: 1 1 1 1 1 0 0 0
```

<a id="pulse"></a>

### Pulse an output

A pulse of a digital output is for tests, for example to see whether a relay picks up. The runtime turns the output on again after each scan, whatever the program wrote:

```output
The same on the output MOTOR, while the pump is off:   1 1 1 1 1 0 0 0
```

The program doesn't notice. When it reads the output, it gets what it wrote itself. That's why the pump, which holds itself on through its own output, doesn't keep running. At the end, the output gets the program's value back, which can also be on.

A stop, a failed scan, a reset, or another program ends the pulse at once. While the program is stopped, the runtime refuses to pulse an output.

> **Caution:** The pulse goes past every interlock in the program. Before you pulse an output, make sure that whatever it switches may start to move, or trip.

## What to remember

- A scan reads the inputs, runs all instructions, and writes the outputs.
- A signal has to last longer than one period to be seen.
- The board knows places and not names. The compiler chooses the places of all signals except pins.
- The worst reaction time is one period plus the time of one scan.
- Setting a signal from outside is a single write. The program can overwrite it in the next scan. Only the pulse of an output lasts against the program.

Next, [The program file](09-program-file.md) opens a `.lebin` file and looks at each part.
