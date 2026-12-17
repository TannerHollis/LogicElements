# Timers, filters, and control

Gates answer at once. Real machines need time: wait two seconds, ignore noise, or approach a setpoint slowly. This chapter covers the elements that remember something from scan to scan.

> **In this chapter:** You learn the following:
>
> - How the three timers differ.
> - How to smooth a signal, and how strongly.
> - How to connect and tune a control loop.

## Timers

There are three timers, and they all have one input, one output, and a preset in milliseconds:

- `TON`, *on-delay*, turns on when its input has been on for the whole preset.
- `TOF`, *off-delay*, turns on at once, and stays on for the preset after its input turns off.
- `TP`, *pulse*, turns on for exactly the preset, however long its input lasts.

The following figure shows all three with a preset of 50 ms and an input that is on for 100 ms.

![The input is on from 30 to 130 ms. TON is on from 80 to 130 ms, TOF from 30 to 180 ms, and TP from 30 to 80 ms.](figures/11-timers.svg "Three timers with the same input, recorded at 10 ms per scan")

Use a `TON` to ignore something short, such as the starting current of a motor. Use a `TOF` to let something run on, such as a fan. Use a `TP` to give a pulse of known length.

Timers use the clock in milliseconds that your firmware passes to the virtual machine. They count from the scan in which they first see the input, and they can only change at a scan. So the real delay is between the preset and the preset plus one period, measured from the pin.

Set the time with `preset`, which takes a number or a [formula](04-circuits-and-elements.md#variables). `preset_ms` is another name for it.

## Counters and edges

`CTU` counts each time that its input `cu` turns on, and turns its output on when the count reaches `preset`. The input `reset` sets it back to 0. `CTD` counts down, and `CTUD` does both.

`RTRIG` gives a pulse of one scan when its input turns on, and `FTRIG` when it turns off.

<a id="filters"></a>

## Smooth a signal

The low-pass filter `LPF` moves its output a part of the way to its input in each scan:

```math
y_k = y_{k-1} + \alpha\,(x_k - y_{k-1}) \qquad \text{(11.1)}
```

A small $\alpha$ smooths more, and reacts more slowly. To choose it for a time constant $\tau$ and a period $T$, use $\alpha = T/(\tau + T)$.

### Worked example: a step through a low-pass filter

The input jumps from 0 to 1. With $\alpha = 0.1$, the remaining distance shrinks by a factor of 0.9 in each scan. After 10 scans, the output is as follows:

```math
y_{10} = 1 - 0.9^{10} = 1 - 0.3487 = 0.6513
```

The script `ch11_signals.py` gets the same from the runtime:

```output
LPF alpha 0.1: after 10 scans 0.6513, by hand 0.6513
```

### Connect alpha

> **Important:** Connect the input `alpha` of an `LPF` to a `CONSTANT`. The property `"alpha"` alone isn't enough in this version. An input that isn't connected reads 0, the runtime takes that 0 for $\alpha$, and the output stays at its first value forever. `DERIVATIVE` has the
> same problem with its `alpha`.

The following excerpt shows a filter that works:

```json
{ "name": "SMOOTH", "type": "LPF" },
{ "name": "ALPHA",  "type": "CONSTANT", "dataType": "Float", "value": 0.1 }
```

It also needs a net from `ALPHA` to the port `alpha` of `SMOOTH`.

## Other filters

The following table lists more elements that turn one signal into another. [Elements](A-elements.md#filters) has all of them with their properties.

| To do this | Use | Main property |
| --- | --- | --- |
| Average the last few values | `MOVING_AVG` | `window_size`, up to 32 |
| Remove single spikes | `MEDIAN` | `window_size`, up to 9 |
| Measure an alternating signal | `RMS` | `window_size`, up to 32 |
| Limit how fast a value changes | `RATE_LIMITER` | `rising_rate`, `falling_rate` |
| Ignore small changes around a point | `DEADBAND` | `threshold`, `center` |
| Add up a flow | `TOTALIZER` | `time_base_sec` |
| Follow a curve given by points | `LUT_1D` | `x`, `y`, up to 16 points |

For `RMS`, the window has to hold a whole number of periods of the signal. At 1000 scans per second, a 50 Hz signal has 20 samples per period, so the script uses a window of 20. A sine with a peak of 10 V has an effective value of $10/\sqrt{2} = 7.0711$ V:

```output
RMS of a 10 V peak, 50 Hz sine over 20 samples: 7.0711, by hand 7.0711
```

<a id="pid"></a>

## A control loop

A `PID` compares a setpoint with a measured value, and adjusts its output until they agree. It adds three parts:

```math
u = K_p\,e + K_i \int e\,dt + K_d\,\frac{de}{dt}, \qquad e = \text{setpoint} - \text{measured value} \qquad \text{(11.2)}
```

The properties are `kp`, `ki`, and `kd`, and the limits `out_min` and `out_max`. The integral stays within the same limits, so it doesn't run away while the output is at its end.

Connect the setpoint to the port `sp`, and the measured value to `pv`. The other names of these ports are `a` and `b`.

> **Caution:** Older compilers didn't know `sp`, and took `pv` for the setpoint. If you compile an older circuit again, check which signal it connects to `pv`.

The script controls a simulated tank. Its level follows the output of the controller with a time constant of 2 s, and settles at 0.8 times the output. The setpoint is 50%, with $K_p = 2$ and $K_i = 1$:

![The level rises to the setpoint of 50 percent in about six seconds. The output of the PID starts at 100 and settles at 62.5.](figures/11-pid.svg "The controller brings the level to its setpoint")

The output settles at 62.5%, as it has to: $0.8 \cdot 62.5 = 50$. The script prints some of the points:

```output
PID after  0.01 s: level   0.40, output 100.00
PID after  1.00 s: level  27.67, output  79.48
PID after  2.00 s: level  40.00, output  70.02
PID after  5.00 s: level  49.08, output  63.15
PID after 10.00 s: level  49.98, output  62.51
```

> **Try it:** Set `ki` to 0 in the script. Where does the level settle now? With $K_p = 2$, solve $y = 0.8 \cdot 2(50 - y)$, and compare.

## What to remember

- `TON` waits, `TOF` lingers, and `TP` gives a pulse of fixed length.
- Connect `alpha` of a filter to a constant. On a `PID`, connect the setpoint to `a` and the measured value to `b`.
- The window of an `RMS` has to hold whole periods. 60 Hz at 1000 scans per second doesn't work.

Next, [Phasors and protection](12-protection.md) uses samples of an alternating current to decide when to trip a breaker.
