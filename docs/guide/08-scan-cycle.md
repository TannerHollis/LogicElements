# The scan cycle

The virtual machine does one thing: it goes through the list of instructions from top to bottom, again and again. Each pass is a *scan*. This chapter shows what a scan sees, what it misses, and how you watch or change signals from outside.

> **In this chapter:** You learn the following:
>
> - What happens in a scan, and in which order.
> - Why short signals get lost.
> - What forcing and pulsing a signal does.

<a id="scan"></a>

## Read, run, write

The following figure shows two scans. Three things happen in each one, always in the same order.

![Each period consists of reading the inputs, running the instructions, writing the outputs, and free time. A short signal that falls into the free time is missed.](figures/08-scan.svg "Two scans, and two signals on an input pin")

1. **Read.** The port copies all input pins into the process image.
2. **Run.** The virtual machine goes through all instructions once. They see only the process image, and never a pin.
3. **Write.** The port copies the outputs from the process image to the pins.

The rest of the period is free. The main loop uses it for the serial port and for storage.

> **Key idea:** During a scan, the inputs stand still. If two instructions read `%IN0`, they get the same value, even if the pin changes between them. This is what makes a circuit predictable.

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

All signals are in one block of static memory. When a program loads, the runtime cuts the block to the sizes that the program asks for, as the following figure shows.

![One block of memory, divided into bits for inputs, outputs, and Boolean registers, and numbers for floating-point, integer, complex, and analog values.](figures/08-memory.svg "The process image in memory")

The state of timers and filters follows in the same workspace, and [records of signals](15-communicate.md#records) are at its end. With the default settings, the workspace has 2048 bytes. If a program needs more, the loader refuses it with status -5.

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

The result of `le_vm_step_us` matters. If it isn't `LE_OK`, the scan stopped halfway, and the outputs are a mix of old and new values.

> **Caution:** The loop in this example, like the ones in the older documents, ignores the result of `le_vm_step_us`. In firmware that controls something real, check it, and call `le_port_deenergize_outputs` if the scan failed.

<a id="force"></a>

## Watch and change signals from outside

While a program runs, a connected computer can read the process image, and change it in two ways:

- **Force** sets a signal to a value, once.
- **Pulse** sets a Boolean signal to true for a time, and then back to false.

Both write into the process image between two scans, so the program has the last word. If an instruction writes the same signal, the value is gone after the next scan. The script forces the output of the running pump to off:

```output
Force the output off, then scan once:
  before the scan: pump = 0
  after the scan:  pump = 1
```

> **Limitation:** In other controllers, *force* means that a signal keeps its value until you release it. Here, it's a single write. Don't rely on it to keep a machine off. On a real board, a forced input also lasts only until the port reads the pins again.

A pulse is useful for signals that nothing else writes, such as a start command from a computer. The following line shows the input during a pulse of 0.05 s, at 10 ms per scan:

```output
A 0.05 s pulse on the alias START, at 10 ms per scan: 1 1 1 1 1 0 0 0
```

## What to remember

- A scan reads the inputs, runs all instructions, and writes the outputs.
- A signal has to last longer than one period to be seen.
- The worst reaction time is one period plus the time of one scan.
- A force is a single write. The program can overwrite it in the next scan.

Next, [The program file](09-program-file.md) opens a `.lebin` file and looks at each part.
