# Phasors and protection

A protective relay watches currents and voltages, and opens a breaker when something is wrong in a power system. LogicElements has the building blocks of such a relay. This chapter explains seven of them, and checks four of these against a
calculation by hand.

> **In this chapter:** You learn the following:
>
> - How samples become a phasor.
> - When an overcurrent element trips.
> - How to find the direction of a fault, and how to reclose the breaker after it.
> - What to do when a breaker doesn't open.
> - How differential and distance elements decide.

> **Caution:** LogicElements isn't a certified relay. The checks in this chapter use perfect sine waves in a simulation. They say nothing about noise, saturated current transformers, or your hardware.

<a id="phasors"></a>

## From samples to a phasor

A *phasor* describes a sine wave with one complex number: its size and its angle. `PHASOR_1P` calculates it from the last $N$ samples, with one term of a discrete Fourier transform:

```math
X = \frac{2}{N} \sum_{k=0}^{N-1} x_k\, e^{-j 2\pi k/N} \qquad \text{(12.1)}
```

The factor of 2 makes the size of the phasor the *peak* of the wave. To get the effective value, divide by $\sqrt{2}$.

The element needs to know how many samples one period has. At 960 scans per second and 60 Hz, that's $960/60 = 16$. Choose the rate so that you get a whole number between 4 and 64, and set `samples_per_cycle` to the same.

> **Important:** The phasor counts scans and not seconds. If the scan rate is wrong or uneven, so is the phasor. Set `scan_rate_hz`, and let the firmware [insist on the period](10-timing.md#late).

After a change in the current, the window holds old and new samples for one period, about 17 ms at 60 Hz. During this time, the phasor is in between.

A wave that isn't a perfect sine also has *harmonics*, which are sine waves at multiples of its frequency. The window of a whole period makes them cancel out. To measure one, set `harmonic`, such as 2 for the second one. It needs more than two samples in each cycle of the harmonic: at 60 Hz, that's 300 scans per second for the second harmonic, and 660 for the fifth.

With `"self_sync": true`, the element gives its own angle as the reference. Without it, connect another phasor to `sync`. Only the angle of that phasor counts: the size of the result stays that of the signal. To compare the angles of several signals, give all of them the same reference.

## Overcurrent

An overcurrent element trips faster when the current is higher. Its time depends on the multiple $M$ of the setting `pickup`:

```math
t = D \left( \frac{A}{M^p - 1} + B \right), \qquad M = \frac{|I|}{\text{pickup}} \qquad \text{(12.2)}
```

$D$ is the time dial, and $A$, $B$, and $p$ come from the curve. The following table lists the standard curves. Choose one with `curve_type`, such as `IEC_VERY`.

| Family | Curve | $A$ | $B$ | $p$ |
| --- | --- | ---: | ---: | ---: |
| IEC | Normal inverse | 0.14 | 0 | 0.02 |
| IEC | Very inverse, the default | 13.5 | 0 | 1 |
| IEC | Extremely inverse | 80 | 0 | 2 |
| IEC | Long time inverse | 120 | 0 | 1 |
| IEC | Short time inverse | 0.05 | 0 | 0.04 |
| U.S. | Moderately inverse, U1 | 0.0104 | 0.0226 | 0.02 |
| U.S. | Inverse, U2 | 5.95 | 0.18 | 2 |
| U.S. | Very inverse, U3 | 3.88 | 0.0963 | 2 |
| U.S. | Extremely inverse, U4 | 5.67 | 0.0352 | 2 |
| U.S. | Short time inverse, U5 | 0.00342 | 0.00262 | 0.02 |
| IEEE | Moderately inverse | 0.0515 | 0.114 | 0.02 |
| IEEE | Very inverse | 19.61 | 0.491 | 2 |
| IEEE | Extremely inverse | 28.2 | 0.1217 | 2 |
| IEEE | Short time | 0.00342 | 0.00262 | 0.02 |
| IEEE | Long time | 26.13 | 0.349 | 2 |

In each scan, the element adds $\Delta t / t$ to a sum, and trips when the sum reaches 1. So it gives the right time for a constant current, and a sensible one for a current that changes. Below the pickup, the sum goes back down. The output `pickup` is on as soon as the current is above the pickup, long before the trip.

The feeder relay uses this element, as the following figure shows.

![Samples go to a phasor element, then to the overcurrent element, whose output sets a latch for the trip. A reset input clears the latch. A second path measures the size of the phasor.](figures/12-feeder.svg "The feeder relay")

The phasor holds the peak, so the pickup has to be a peak as well. The file sets it with a formula: `"pickup": "%PICKUP_RMS% * sqrt(2)"`.

<a id="example-51"></a>

### Worked example: a fault of three times the pickup

The pickup is 5 A, the time dial 0.5, and the curve IEC very inverse. A current of 15 A is $M = 3$. Equation (12.2) gives the time:

```math
t = 0.5 \cdot \frac{13.5}{3 - 1} = 3.375\ \text{s}
```

The script `ch12_protection.py` feeds sine waves into the feeder relay, sample by sample, and measures:

```output
Time overcurrent: IEC very inverse, time dial 0.5
   0.95 x pickup: measured  4.750 A rms, no trip, by hand   never
   1.50 x pickup: measured  7.500 A rms,  13.514 s, by hand  13.500 s
   2.00 x pickup: measured 10.000 A rms,   6.763 s, by hand   6.750 s
   3.00 x pickup: measured 15.000 A rms,   3.386 s, by hand   3.375 s
   5.00 x pickup: measured 25.000 A rms,   1.697 s, by hand   1.688 s
  10.00 x pickup: measured 50.000 A rms,   0.760 s, by hand   0.750 s
```

The runtime takes 3.386 s, which is 11 ms longer. The phasor needs most of a period until it sees the whole current. This delay of 9 to 14 ms is the same size for all currents.

### More points on the curve

The following figure shows trip times from 1.3 to 10 times the pickup.

![The trip times of the runtime lie on the curve from the formula, between 1.3 and 10 times the pickup.](figures/12-curve.svg "Trip times of the runtime, and the formula")

### A time that doesn't depend on the current

With the curve `DEFINITE_TIME`, the element trips `time_dial` seconds after the current went above the pickup, and resets at once below it. A time of 0 trips in the first scan, so this is the instantaneous element too.

<a id="direction"></a>

## Direction

In a network with more than one source, a relay should only trip for faults in front of it. The size of the current doesn't tell where the fault is, but its angle to a voltage does. `DIRECTIONAL_67` compares the two, and has the outputs `forward` and `reverse`. Connect one of them to the input `enable` of an `OVERCURRENT_51`.

There are two methods. Choose one by the voltage and current that you have:

- **`Angle`** is for phases, and for the positive sequence. In a line with an angle of 64°, the current of a fault in front lags the voltage by about 64°, so `angle` is 64. The fault is in front if the real angle is less than `sector` away from that. If the voltage collapses, the element uses the voltage from before the fault.
- **`Impedance`** is for the negative and zero sequence, which only exist during an unbalanced fault. The fault itself is their source, so a fault in front shows the impedance *behind* the relay, with a negative sign. The element calculates the part of the impedance along the angle of the line:

```math
z = \frac{\operatorname{Re}\left[ V \cdot (I \cdot 1\angle\theta)^* \right]}{|I|^2} \qquad \text{(12.3)}
```

It says forward below `z_forward`, and reverse above `z_reverse`. Half of the impedance of the line is a good start for both, because it lies between the two cases.

A small current has no reliable angle. Set `min_current` above the unbalance of the load, and connect the positive sequence to `restraint` to demand more in proportion to the load.

> **Tip:** Give all phasors the same reference, such as the voltage of phase A. Then they stand still while the frequency drifts, and you can compare them on the screen. The element doesn't need it: its memory turns along with the voltage.

<a id="reclosing"></a>

## Reclosing

Most faults on overhead lines are gone as soon as the voltage is. So a relay trips, waits, and closes the breaker again. If the fault is still there, it tries again a few times, and then leaves the line off, which is called *lockout*.

`RECLOSE_79` does this with only two connections: `start`, the trip, and `closed`, a contact of the breaker. Its output `close` goes to the close coil. The following table shows a cycle with two shots and a fault that stays:

| What happens | `state` | `shot` |
| --- | ---: | ---: |
| Normal operation | 1, ready | 0 |
| The relay trips | 2, waits for the breaker | 0 |
| The breaker is open. The time `open_time_1` runs | 3, open time | 0 |
| It closes, and the breaker follows | 5, then 6, closed again | 1 |
| The relay trips again, and waits for `open_time_2` | 2, then 3 | 1 |
| It closes again | 5, then 6 | 2 |
| The relay trips for the third time | 7, lockout | 2 |

If the breaker stays closed for `reset_time`, the shots start over. In lockout, somebody has to close the breaker first.

The other inputs are optional. They let you build your own scheme around the element:

- **Save fuses.** Let fast elements trip only while `shot` is 0. The later trips are slow, so that the fuse behind the fault melts first.
- **Check the line first.** Connect a voltage check to `permit`. The element waits for it when the open time is over.
- **Follow another recloser.** Connect a pickup that ended without a trip to `advance`. It counts along, and both stay at the same shot.
- **Trip for good.** Connect what mustn't reclose to `block`, such as a breaker failure or work on the live line.
- **Choose the time yourself.** A number at `dead_time` replaces the list, such as a longer time after a fault with a high current.

> **Caution:** After it's switched on, the element is in lockout until the breaker was closed for a while, so that a power cut never leads to a closing. With `"power_up": "Ready"`, you skip this wait. An open breaker still means lockout.

<a id="breaker-failure"></a>

## Breaker failure

A trip is only a request. If the breaker is stuck, the fault goes on, and the breakers around have to open instead. `BREAKER_FAILURE_50BF` waits for that. Connect the trip to `start`, and the currents through the breaker to `a`, `b`, and `c`. If a current still flows after `trip_time`, the output `trip` comes on.

The time has to be longer than a healthy opening. The following example is for a breaker that needs 3 periods:

| Part | Periods | At 60 Hz |
| --- | ---: | ---: |
| The breaker opens | 3 | 50 ms |
| The phasor sees that the current is gone | 1 | 17 ms |
| Margin | 5 | 83 ms |
| `trip_time` | 9 | 150 ms |

The output `retrip` gives the same breaker a second chance, right at the start or after `retrip_time`. For a breaker that opens without much current, such as after a mechanical trip of a transformer, set `check` to `Either` and connect a contact to `closed`.

<a id="differential"></a>

## Differential

What flows into a healthy transformer or bus flows out again. A differential element adds the currents of all terminals as phasors, each counted into the zone. The size of the sum is the *operate* current, and it's close to 0 unless there is a fault inside.

Real current transformers aren't perfect, and their error grows with the current. So the element compares the operate current with a threshold that rises with the *restraint* current, the sum of the sizes:

```math
I_\text{op} = \left| \sum I_k \right|, \qquad I_\text{rt} = \sum |I_k|, \qquad I_\text{op} > \begin{cases} 0.3 + 0.25\, I_\text{rt} & I_\text{rt} \le 1.5 \\ 0.3 + 0.25 \cdot 1.5 + 0.6\,(I_\text{rt} - 1.5) & I_\text{rt} > 1.5 \end{cases} \qquad \text{(12.4)}
```

The numbers are the defaults of `o87p`, `slp1`, `irs1`, and `slp2`.

> **Note:** Many relays use *half* the sum, or the largest current, as the restraint. Here it's the full sum, unless you choose another one with `restraint_mode`. In many relays, the slope also starts at 0 instead of `o87p`. Set `slope_from` to `Zero` for that.

### Worked example: a fault inside the zone

A current of 5 A flows in, and only 1 A comes out. The operate current is $5 - 1 = 4$ A. The restraint is $5 + 1 = 6$ A, so the threshold is as follows:

```math
0.3 + 0.25 \cdot 1.5 + 0.6 \cdot (6 - 1.5) = 3.375\ \text{A}
```

4 A is above it, so the element trips. The script agrees, also for four other cases:

```output
Differential: current in at one end, out at the other
  5.0 in, 5.0 out: operate 0.00, threshold 5.775, trip=0
  5.0 in, 4.5 out: operate 0.50, threshold 5.475, trip=0
  5.0 in, 1.0 out: operate 4.00, threshold 3.375, trip=1
  0.5 in, 0.0 out: operate 0.50, threshold 0.425, trip=1
  0.3 in, 0.0 out: operate 0.30, threshold 0.375, trip=0
```

### The whole characteristic

The following figure tests a whole grid of currents. Every dot is one decision of the runtime.

![Dots above the line with two slopes trip, and those below don't.](figures/12-differential.svg "Decisions of the differential element, and the threshold")

For a transformer, the two sides differ in phase. Put a `PHASE_COMP` element in front, which applies one of 12 standard matrices. The [element reference](../ELEMENTS.md) lists them.

### Switching on a transformer

When a transformer is switched on, it can draw several times its rated current for a while, and only on one side. To the differential element, this *inrush* looks like a fault. But it isn't a sine wave: it has a large second harmonic, and often a fourth. A transformer with too much voltage draws a current with a fifth harmonic.

Measure the harmonics of the operate current with `PHASOR_1P` or `PHASOR_3P` elements, and connect them to `second`, `fourth`, and `fifth`. Above a part of the operate current, such as `second_ratio`, they block the trip. With `harmonics` set to `Restrain`, the second and fourth raise the threshold instead, so a fault can still trip during the inrush.

A saturated current transformer makes harmonics too, so a large fault inside could block its own trip. For this case, set `u87p` above the largest inrush, such as 8 to 10 times the rated current. Above it, the element trips whatever the harmonics are.

> **Caution:** If the scan rate is too low for a harmonic, its phasor is 0, and the element trips on inrush. The compiler warns about this only if the circuit has a `scan_rate_hz`.

## Distance

A distance element divides voltage by current. The result is an impedance, and on a power line, impedance grows with distance. If the result lies inside a zone, the fault is on the protected part of the line.

`DIST_21` uses a *mho* zone: a circle through the origin. Its diameter is the `reach`, at the angle `line_angle`. For an impedance with the angle $\varphi$, the edge of the circle is here:

```math
|Z|_\text{edge} = Z_r \cos(\varphi - \theta) \qquad \text{(12.5)}
```

### Worked example: an impedance at 45 degrees

The reach is 8 Ω at 75°. A fault with resistance measures 6 Ω at 45°. At this angle, the circle ends at $8 \cdot \cos(45^\circ - 75^\circ) = 6.928\ \Omega$. 6 Ω is inside, so the element trips. The script confirms it, with five more:

```output
Distance: reach 8 ohms at 75 degrees
  7.9 ohm at   75 deg: circle ends at  8.000, trip=1
  8.1 ohm at   75 deg: circle ends at  8.000, trip=0
  6.0 ohm at   45 deg: circle ends at  6.928, trip=1
  2.0 ohm at    0 deg: circle ends at  2.071, trip=1
  4.0 ohm at    0 deg: circle ends at  2.071, trip=0
  4.0 ohm at -105 deg: circle ends at -8.000, trip=0
```

In the last line, the fault is behind the relay, and the circle doesn't reach there.

### The whole zone

The following figure tests a grid of impedances.

![Dots inside a circle through the origin trip, and those outside don't.](figures/12-mho.svg "Decisions of the distance element")<!-- medium -->

Two properties handle faults that are so close that the voltage collapses. Below `prefault_v_threshold`, the element uses the voltage from before the fault, for as long as `prefault_v_duration` says.

`DIST_21` measures one voltage and one current. For a line with three phases, use `DISTANCE_21`.

### Three phases: `DISTANCE_21`

A fault can involve any phase, with or without the ground, so `DISTANCE_21` measures six *loops* at once. The loop `ab` divides $V_a - V_b$ by $I_a - I_b$. In a fault between A and B, this is the impedance from the relay to the fault, whatever the source is.

The loop `ag` divides $V_a$ by $I_a$, plus a part of the residual current $I_r = I_a + I_b + I_c$:

```math
Z_{ag} = \frac{V_a}{I_a + k_0 I_r} \qquad k_0 = \frac{Z_0 - Z_1}{3 Z_1} \qquad \text{(12.6)}
```

The residual current flows back through the ground, which has its own impedance. $k_0$ makes up for this, so that a fault to ground measures the same impedance as a fault between phases at the same place. $Z_1$ and $Z_0$ are the impedances of the whole line in the positive and zero sequence.

Each loop compares its voltage with a voltage remembered from before the fault. This is the *polarizing* voltage. With it, a fault right at the relay, which leaves no voltage, still trips if it is in front. It also widens the circle backwards, by the impedance of the source, so that faults with some resistance trip too.

For faults with a lot of resistance, use the quadrilateral: `shape_ground` set to `Quadrilateral` or `Both`. Its sides are `resistance_ground` ohms from the line, and its top is at the reach.

Use one element for each zone. For a zone that looks behind, such as zone 3 of a POTT scheme, set `direction` to `Reverse`. The outputs trip at once: add the time of the zone with a `TON`.

### Which phases: `FAULT_TYPE`

In a fault of two phases to ground, the loop to ground of the third phase can see an impedance inside its zone, although that phase is healthy. A single-pole trip would then open the wrong phase. `FAULT_TYPE` finds the phases of the fault from the currents alone. Load is balanced, so the negative-sequence current $I_2$ and the zero-sequence current $I_0$ come only from the fault. For a fault of A to ground, both are the same current:

```math
I_{2A} = I_0 \qquad \text{and for B and C:} \qquad I_{2A} = a^2 I_0 \ \text{(B)}, \quad I_{2A} = a\, I_0 \ \text{(C)} \qquad \text{(12.7)}
```

So the angle of $I_{2A}$ against $I_0$ is near 0°, -120°, or +120°, and tells the phase. A fault of B and C to ground lies in the same sector as A to ground; then phase A has the smallest current, not the largest. The outputs `ag` to `ca` say which loops may trip: connect each one with an `AND` to the same loop of `DISTANCE_21`. The output `single` is on only for one phase to ground, when a single-pole trip is right.

> **Caution:** The memory needs the angle of the voltage from before the fault. If the phasors are synchronized to one of the voltages, that angle is lost when the voltage collapses. Use phasors that are synchronized to a fixed reference, or not at all.

## What to remember

- A phasor needs a whole number of samples per period, and an even scan rate. Its size is the peak.
- The overcurrent element follows the formula, plus about 10 ms for the phasor.
- The angle between a voltage and a current gives the direction. Compare them in the way that fits their sequence.
- The reclosing relay needs a trip and a breaker contact. Everything else is optional.
- The breaker failure element trips the breakers around, if the current still flows after a time.
- The restraint of the differential element is the full sum of the currents, unless you choose another one.
- A transformer needs the harmonics of the operate current, or it trips when it's switched on.
- One distance element is a circle for one pair of voltage and current.

Next, [Port a board](13-port-a-board.md) turns to real hardware.
