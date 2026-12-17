# Full walkthrough

This chapter takes one project from a requirement to a program that you could upload: a relay that protects a feeder. Each step uses a chapter of this guide, and links to it. All numbers come from the script `ch18_feeder.py`.

> **In this chapter:** You follow these steps:
>
> - Turn requirements into settings and a circuit.
> - Compile, check the budget, and read the program.
> - Test it with a fault, by hand and in the runtime.
> - Prepare it for a board.

<a id="requirements"></a>

## The requirements

A feeder at 60 Hz carries up to 3 A on the secondary side of its current transformer. The relay needs to do the following:

- Never trip on the load of 3 A.
- Trip at 20 A within 2.5 s, so that fuses further out have time to act first.
- Keep the trip signal until someone resets it.
- Show the current to a connected computer.

<a id="settings"></a>

## The settings

The pickup has to be above the load, with some room. 5 A is 1.67 times the load.

At 20 A, the multiple of the pickup is $M = 20/5 = 4$. With the curve IEC very inverse from [chapter 12](12-protection.md#overcurrent), the time is as follows:

```math
t = D \cdot \frac{13.5}{M - 1} = D \cdot 4.5\ \text{s} \qquad \text{(18.1)}
```

For at most 2.5 s, the time dial $D$ can be up to 0.55. The relay uses 0.5, which gives 2.25 s.

For the phasor, the scan rate has to be a multiple of 60 Hz. 16 samples per period need $16 \cdot 60 = 960$ scans per second.

<a id="circuit"></a>

## The circuit

The following figure shows the circuit. It's in `docs/guide/examples/feeder.json`.

![Samples go to a phasor element, then to the overcurrent element, whose output sets a latch for the trip. A reset input clears the latch. A second path measures the size of the phasor.](figures/12-feeder.svg "The feeder relay")

Two details are worth a look:

- The phasor gives the peak, so the pickup is written as `"%PICKUP_RMS% * sqrt(2)"`. The [variable](04-circuits-and-elements.md#variables) keeps the number that people know, 5 A.
- The latch is an `SR`, in which *set* wins. If someone presses reset during a fault, the trip stays.

The register `AMPS` holds the size of the current, and has an [alias](04-circuits-and-elements.md#aliases), so a computer can find it.

<a id="compile"></a>

## Compile and check

Compile with the profile of the board:

```powershell
build/guide/tools/le.exe compile docs/guide/examples/feeder.json `
    -b ports/stm32/stm32f401.leconfig -o build/feeder.lebin --no-cse
```

The script reports what matters for the board:

```output
6 instructions, 610 bytes, 303 bytes of state
estimated scan 47.7 us, period 1041.7 us
```

The program fits into a slot of 2048 bytes, and the state into the workspace. The scan takes 4.6% of the [period](10-timing.md#budget), if the estimate is right.

Then read the listing, and look for inputs that show `FALSE` or `0.0f` without a reason. In this circuit, every wire is there.

<a id="test"></a>

## Test it

A relay has to pass two kinds of tests: it trips when it should, and it doesn't when it shouldn't. The script plays the following story, with a breaker that opens half a second after the trip:

```output
  2.001 s  3 A load for 2 s                 3.00 A rms  trip=0
  3.001 s  20 A fault for 1 s              20.00 A rms  trip=0
  8.003 s  fault cleared elsewhere, 5 s     3.00 A rms  trip=0
 10.262 s  20 A fault that stays           20.00 A rms  trip=1
 10.762 s  breaker open                     0.00 A rms  trip=1
 10.772 s  RESET pressed                    0.00 A rms  trip=0
```

The following figure shows the same run over time.

![The current rises to 20 A twice. The first time it falls again after a second. The second time, the trip comes on after 2.26 s, the breaker opens, and reset clears the trip.](figures/18-run.svg "The feeder relay in a run of eleven seconds")

### Worked example: check the run by hand

Does the first fault leave something behind? After 1 s of 2.25 s, the sum in the relay is $1/2.25 = 0.44$. Below the pickup, it goes down at a speed that depends on the current. At 3 A, $M = 0.6$, and a full sum needs this time to reach zero:

```math
t_\text{reset} = D \cdot \frac{4.6}{1 - M^2} = 0.5 \cdot \frac{4.6}{1 - 0.36} = 3.59\ \text{s}
```

So 0.44 are gone after $0.44 \cdot 3.59 = 1.6$ s. The load lasts for 5 s, so the second fault starts from zero, and has to take the full 2.25 s.

The fault starts at 8.003 s, and the relay trips at 10.262 s, which is 2.259 s later. The 9 ms of difference are the time that the [phasor](12-protection.md#phasors) needs to see the fault. The requirement of 2.5 s is met.

> **Try it:** Shorten the pause between the two faults to 0.5 s. How much of the sum is left, and when does the relay trip now? Calculate it first, and then change the script.

<a id="board"></a>

## Prepare it for a board

The following steps are left, and this guide can't do them for you:

1. **Sign the program,** if you use [signatures](09-program-file.md#sign). It grows to 690 bytes.
2. **Scale the input.** The circuit takes the raw reading as amperes. With a real converter, use the mode `scaled`, as the pump does, with the range of your current transformer and your circuit.
3. **Hold the rate.** Run the scans with [`le_vm_run_scan`](10-timing.md#late), and let the firmware turn the outputs off if a scan fails.
4. **Measure the scan time,** with `info` in the terminal.
5. **Upload it** to a slot that isn't active, and [select](14-storage-and-swaps.md#swap) the slot while the breaker is out of service.
6. **Test the relay with a test set.** Inject currents, and compare the times with the table in [chapter 12](12-protection.md#example-51).

> **Caution:** Don't let this circuit trip a real breaker on the strength of this chapter. A relay for real use needs a certified device, or at least a watchdog, supervision of its inputs, and tests that go far beyond a simulation.

## What to remember

- Calculate the settings first, then draw.
- Compile with a profile, and read the listing.
- Test what should happen, and also what shouldn't.
- Compare each result with a calculation by hand. If both agree to the last 10 ms, and you know where the 10 ms come from, you understand your circuit.

Next, [Limits and known problems](19-limits.md) collects what you need to know before you rely on any of this.
