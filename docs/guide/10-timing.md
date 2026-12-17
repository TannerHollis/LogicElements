# Timing

A controller that is late is wrong. Filters and relays also depend on *when* each scan runs, because they calculate with the time between two scans. This chapter shows how LogicElements estimates the time of a scan, and what you can do if it's too long.

> **In this chapter:** You learn the following:
>
> - How to calculate the time budget of a circuit.
> - What happens when a scan comes late.
> - What multi-rate execution does, and why to be careful with it.

<a id="budget"></a>

## The budget

The compiler gives each instruction a cost in *abstract cycles*. Most cost 1. A division costs 4, a timer 2, and an overcurrent relay 8. The board profile says how long one such cycle takes on the board. The estimate adds 50% for safety:

```math
t_\text{scan} = 1.5 \cdot N \cdot t_\text{cycle} \qquad \text{(10.1)}
```

$N$ is the sum of all costs. If $t_\text{scan}$ is longer than the period from `scan_rate_hz`, the compiler refuses the circuit, and the loader does the same check again on the board.

<a id="example-budget"></a>

### Worked example: the pump on an STM32F401

The profile in `ports/stm32/stm32f401.leconfig` gives 600 ns per cycle. The pump has eight instructions. The scaler costs 3, the timer 2, and the other six cost 1 each, which makes $N = 11$. With equation (10.1):

```math
t_\text{scan} = 1.5 \cdot 11 \cdot 0.6 = 9.9\ \mu\text{s}
```

The compiler reports the same:

```output
pump: 11 cycles, 9.90 us on the STM32F401 profile
```

The period is 10 ms, so the scan takes about a thousandth of it.

### The feeder relay

The feeder relay runs 960 times per second, and calculates a [phasor](12-protection.md#phasors) in each scan. The following figure compares its budget at two rates.

![At 960 Hz, the scan takes 4.6% of the period. At 25,000 Hz, it takes longer than the period.](figures/10-budget.svg "The same scan at two rates")

The compiler stops at 25,000 Hz, and suggests what to do:

```output
Timing Error: the circuit's declared 25000 Hz scan_rate_hz needs a 0.04 ms period, but the
worst-case scan is estimated at 0.05 ms (53 abstract cycles x 600 ns/cycle x 150% safety) on
target board 'STM32F401RE-Nucleo'. Lower scan_rate_hz to at most 20964 Hz, or reduce
samples_per_cycle / block input counts.
```

> **Important:** The estimate is only as good as the numbers in the profile. The 600 ns per cycle are a rough value that nobody measured for this guide. The cost table also counts `SIN`, `EXP`, `SQRT`, and `POW` as 1, although they take much longer than an addition on
> most microcontrollers. If your circuit uses them, measure.

To measure, run the program on the board, and type `info` in the [terminal](15-communicate.md#terminal). The line `Timing` shows the estimate next to the longest scan that the board has observed. Then raise `ns_per_abstract_cycle` in your profile until the estimate is above the measured time.

<a id="late"></a>

## Late scans

Elements that depend on time assume that scans are exactly one period apart. `RMS`, the phasors, and the relays use the number of scans as their clock. If a scan comes late and nobody notices, their results are wrong.

The firmware can ask the virtual machine to insist on the period:

```c
le_vm_set_enforce_fixed_rate(&vm, true);
```

A scan at any other time then returns status -9, and doesn't run. The script `ch10_timing.py` calls two scans on time, and one that is a microsecond late:

```output
on time: 0 0  1 us late: -9
```

This is strict on purpose: the time that you pass has to be the time when the scan was *due*, and not the time when your code got around to it. The function `le_vm_run_scan` does this for you. It waits for the next due time, and runs one scan.

> **Important:** Don't combine the enforced rate with `le_vm_scan_due`. That function already stores the new due time, so the scan after it looks a period too early, and every scan fails with -9. Use either the [main loop with `le_vm_scan_due`](08-scan-cycle.md#loop), or the enforced rate with `le_vm_run_scan`.

After a scan that was skipped, all later ones fail too, because they're no longer one period after the last good one. Treat -9 as a fault: turn the outputs off, and call `le_vm_set_enforce_fixed_rate` again to start over.

<a id="multi-rate"></a>

## Multi-rate execution

Not everything needs the full rate. With the option `-m`, the compiler sorts instructions into three groups, as the following figure shows.

![Fast instructions run in every scan, medium ones in every fourth, and slow ones in every twelfth.](figures/10-rates.svg "Three groups with different rates")

Gates and relays are fast, filters and timers are medium, and totalizers, counters, and bus transfers are slow. You can set the divisors with `--med-div` and `--slow-div`, and move an element with the property `"rate"`.

> **Caution:** Don't use `-m` in this version without checking every value. The script adds up a flow of 2.0 per second for 10 s, once normally and once with `-m`. The correct total is 20:
>
> ```
> 2.0 per second for 10 s, every scan: 19.998
> 2.0 per second for 10 s, multi-rate: 0.000
> ```

Two problems come together here:

- **Order.** The compiler puts all fast instructions before the slow ones. The output is fast and its source is slow, so the output no longer finds its source, and is connected to the constant 0. The disassembly shows `MOVE_F 0.0f -> %AOUT[0]`.
- **Time.** The slow totalizer still calculates with the period of a fast scan. With a divisor of 100, it reaches only a hundredth of the total, 0.198.

Without `-m`, the total is 19.998 and not 20, because the totalizer starts to count with the second scan. $2.0 \cdot 9.999 = 19.998$.

## What to remember

- The estimate is 1.5 times the cycles times the time per cycle. Check it against a measurement on your board.
- Set `scan_rate_hz`, so that both the compiler and the board check the budget.
- Turn on the enforced rate for circuits with phasors and relays, and run the scans with `le_vm_run_scan`.
- Leave multi-rate execution off.

Next, [Timers, filters, and control](11-timers-and-control.md) uses the scan to work with time.
