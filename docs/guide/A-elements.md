# Elements

This appendix lists the elements with their ports and main properties. The names of the ports were tried with the compiler, one by one. Where an element has several names for a port, the table gives one of them.

The [element reference](../ELEMENTS.md) in the repository has more text on each element. Where it disagrees with this appendix on a name of a port, use this one.

> **Note:** In the column for inputs, a colon separates the port from its meaning. If no output is named, it's `out`.

<a id="pins"></a>

## Pins, registers, and constants

| Type | Ports | Properties |
| --- | --- | --- |
| `DIGITALINPUT` | `out` | `address`, such as `%DIN0` |
| `DIGITALOUTPUT` | `in` | `address`, such as `%DOUT0`; `safe_state`: 0 or 1 |
| `ANALOGINPUT` | `out` | `channel`, or `address`, such as `%AIN0`; `mode`: `raw` or `scaled`; with `scaled`: `raw_min` and `raw_max`, in the unit that the board supplies, such as 0 and 3.3 for volts (default: 0 and 4095), `scale_min`, `scale_max`, `clamp` |
| `ANALOGOUTPUT` | `in` | `channel`, or `address`, such as `%AOUT0`; `safe_value` |
| `BOOLREGISTER`, `INTREGISTER`, `FLOATREGISTER`, `COMPLEXREGISTER` | `in`, `out` | `value` at the start, [`alias`](04-circuits-and-elements.md#aliases), [`retentive`](14-storage-and-swaps.md#retained). The compiler chooses the place. |
| `CONSTANT` | `out` | `dataType`: `bool`, `Int`, or `Float`; `value`: a number, a formula, `true`, or `false` |
| `TAG` | `in` or `out` | `direction`: `send` or `receive`; `tag_name`. Tags with the same name are a wire without a line. |

## Logic

| Type | Inputs | Result |
| --- | --- | --- |
| `AND`, `OR`, `XOR`, `NAND`, `NOR` | `a`, `b` | One bit |
| `NOT` | `in` | The opposite |
| `MUX` | `sel`, `in0`, `in1` | `in1` if `sel` is on, else `in0`. Works for all types of signals. |
| `SR` | `set`, `reset` | A latch. If both are on, it's on. |
| `RS` | `set`, `reset` | A latch. If both are on, it's off. |
| `RTRIG`, `FTRIG` | `in` | On for one scan when the input turns on, or off |
| `WORD_AND`, `WORD_OR`, `WORD_XOR`, `WORD_NOT` | `a`, `b` | 32 bits of an integer at once |

<a id="timers"></a>

## Timers and counters

| Type | Inputs | Outputs | Properties |
| --- | --- | --- | --- |
| `TON`, `TOF`, `TP` | `in` | `out`; `et`: elapsed milliseconds, as an integer | `preset`: milliseconds, number or formula |
| `CTU` | `cu`, `reset` | `out`; `cv`: count | `preset` |
| `CTD` | `cd`, `reset` | `out`; `cv`: count | `preset` |
| `CTUD` | `cu`, `cd` | `out`; `qd`: on at zero; `cv`: count | `preset` |

<a id="arithmetic"></a>

## Arithmetic and comparison

| Type | Inputs | Result |
| --- | --- | --- |
| `ADD`, `SUB`, `MUL`, `DIV`, `MIN`, `MAX` | `a`, `b` | A floating-point number |
| `ADD_I`, `SUB_I`, `MUL_I`, `DIV_I` | `a`, `b` | An integer. Dividing by 0 gives 0. |
| `ABS`, `NEG`, `SQRT`, `EXP`, `LOG`, `LOG10` | `in` | `LOG` is the natural logarithm |
| `SIN`, `COS`, `TAN`, `ASIN`, `ACOS`, `ATAN` | `in` | Angles in radians |
| `ATAN2` | `a` or `y`, `b` or `x` | The angle of the point (x, y), in radians |
| `POW` | `a` or `x`: base, `b` or `y`: exponent | |
| `FMA`, `FMS` | `a`, `b`, `c` | `c + a * b`, and `c - a * b` |
| `CLAMP` | `in`, `min`, `max` | The input, kept between both limits |
| `CMP_GT`, `CMP_GE`, `CMP_LT`, `CMP_LE`, `CMP_EQ`, `CMP_NE` | `a`, `b` | One bit, such as `a > b` for `CMP_GT` |

<a id="filters"></a>

## Filters and control

All of these take one signal at `in`, unless the table says otherwise.

| Type | What it does | Properties |
| --- | --- | --- |
| `LPF` | Low-pass filter | `alpha`, also a port |
| `WASHOUT` | High-pass filter | `alpha` |
| `DERIVATIVE` | Rate of change | `alpha`, also a port; `gain` |
| `BIQUAD` | Filter of second order | `b0`, `b1`, `b2`, `a1`, `a2` |
| `MOVING_AVG` | Average | `window_size`, up to 32 |
| `RMS` | Effective value | `window_size`, up to 32 |
| `MEDIAN` | Middle value, against spikes | `window_size`, up to 9 |
| `RATE_LIMITER` | Limits the slope | `rising_rate`, `falling_rate` |
| `DEADBAND` | Ignores small changes | `threshold`, `center` |
| `PEAK_DETECTOR` | Follows peaks | `decay_rate` |
| `MIN_MAX_HOLD` | Keeps the extreme. Has the port `reset`. | `mode` |
| `TOTALIZER` | Adds up a rate. Has the port `reset`. | `time_base_sec`, `scale_factor`, `max_limit` |
| `ZERO_CROSSING` | Frequency from the changes of sign | `hysteresis` |
| `LUT_1D` | A curve given by points | `x`, `y`: lists, up to 16 points |
| `PID` | Controller. `sp`: setpoint, `pv`: measured value. | `kp`, `ki`, `kd`, `out_min`, `out_max` |

## Phasors

| Type | Inputs | Outputs |
| --- | --- | --- |
| `PHASOR_1P` | `sample`; `sync`: reference phasor; `freq_hz`: optional | `phasor` |
| `PHASOR_3P` | `sample_a`, `sample_b`, `sample_c`, `sync`, `freq_hz` | `phasor_a`, `phasor_b`, `phasor_c`. The port `out` is phase C. |
| `FREQ_EST` | `sample` | `freq_hz`; `valid` |
| `SYM_COMP` | `a`, `b`, `c`: the phasors of the three phases | `seq_0`: zero, `seq_1`: positive, and `seq_2`: negative sequence, as phasors. The port `out` is the positive sequence. |
| `RECT2COMPLEX` | `a`: real, `b`: imaginary | A phasor |
| `POLAR2COMPLEX` | `a`: size, `b`: angle | A phasor |
| `COMPLEX2RECT` | `in` | `real`, `imag` |
| `COMPLEX2POLAR` | `in` | `mag`, `angle` |
| `RECT2POLAR` | `a`: real, `b`: imaginary | `mag`, `angle` |
| `POLAR2RECT` | `a`: size, `b`: angle | `real`, `imag` |
| `PHASOR_SHIFT` | `a`: real, `b`: imaginary, `delta_rad` | `real`, `imag` |
| `CADD`, `CSUB`, `CMUL`, `CDIV` | `a`, `b` | A phasor |

`PHASOR_1P` and `PHASOR_3P` have the properties `samples_per_cycle`, 16 by default, `self_sync`, and `harmonic`, which is 2 for the second harmonic, and 1 by default. `FREQ_EST` has `nominal_freq_hz`, `min_freq_hz`, `max_freq_hz`, `hysteresis`, and `filter_alpha`. All angles are in radians.

## Protection

The output of a relay is the trip. Angles in the properties are in degrees. [Chapter 12](12-protection.md) explains how they decide.

| Type | Inputs | Properties |
| --- | --- | --- |
| `OVERCURRENT_51` | `a`: current, `enable`: on if not connected | `pickup`, `time_dial`, `curve_type`, or your own curve with `curve_a`, and optionally `curve_b` and `curve_p` |
| `DIRECTIONAL_67` | `v`, `i`, `enable`: on if not connected, `restraint`: optional | `method`, `angle`, `z_forward`, `z_reverse`, `min_current`, and [more](../ELEMENTS.md#directional_67) |
| `RECLOSE_79` | `start`, `closed`, and optional ones: `enable`, `block`, `pause`, `permit`, `advance`, `reset`, `dead_time` | `shots`, `open_time_1` to `open_time_8`, `reset_time`, and [more](../ELEMENTS.md#reclose_79) |
| `BREAKER_FAILURE_50BF` | `start`, `a`, `b`, `c`: currents, `closed`: contact, `enable`: on if not connected, `reset` | `trip_time`, `retrip_time`, `pickup`, `check`, `seal_in`, and [more](../ELEMENTS.md#breaker_failure_50bf) |
| `DIFF_87` | `input_0`, `input_1`, and so on, up to 30, and optional ones: `second`, `fourth`, `fifth`, `enable`, `block` | `input_count`, `o87p`, `slp1`, `irs1`, `slp2`, `u87p`, and [more](../ELEMENTS.md#diff--diff_87-variable-arity-block-dynamic-n-input-dual-slope) |
| `PHASE_COMP` | `a`, `b`, `c`. The outputs have the same names. | `compensation`: 1 to 12 |
| `DISTANCE_21` | `va`, `vb`, `vc`, `ia`, `ib`, `ic`, and optional ones: `enable`, `block`, `phase_permit`, `ground_permit` | `reach_phase`, `reach_ground`, `line_angle`, `k0`, `k0_angle`, `shape_phase`, `shape_ground`, `direction`, and [more](../ELEMENTS.md#distance_21) |
| `FAULT_TYPE` | `ia`, `ib`, `ic`, `enable`: on if not connected | `min_current`, `a0`, `a2`, `three_phase_current` |
| `DIST_21` | `v`, `i`, `offset_on` | `reach`, `line_angle`, `offset`, `offset_angle`, `prefault_v_threshold`, `prefault_v_duration` |

`curve_type` can be `IEC_NORMAL`, `IEC_VERY`, `IEC_EXTREME`, `IEC_LONG`, `IEC_SHORT`, `US_MODERATELY`, `US_INVERSE`, `US_VERY`, `US_EXTREME`, `US_SHORT`, `IEEE_MODERATELY`, `IEEE_VERY`, `IEEE_EXTREME`, `IEEE_SHORT`, `IEEE_LONG`, or `DEFINITE_TIME`. With the last one, `time_dial` is the time in seconds.

`DIRECTIONAL_67` has the outputs `forward`, which is also `out`, `reverse`, and `measured`. `RECLOSE_79` has `close`, which is also `out`, `ready`, `cycle`, `lockout`, `success`, `shot`, `state`, `reason`, and `time_left`. `BREAKER_FAILURE_50BF` has `trip`, `retrip`, `timing`, `flowing`, and `time_left`. `DISTANCE_21` has `trip`, `phase`, `ground`, one output for each loop (`ag`, `bg`, `cg`, `ab`, `bc`, `ca`), and `polarized`. `FAULT_TYPE` has `type`, a number from 0 to 10, which is also `out`, the phases `a`, `b`, and `c`, `ground`, `single`, and one output for each loop that may trip. `OVERCURRENT_51` has `trip` and `pickup`. `DIFF_87` has `trip`, `restrained`, `unrestrained`, `blocked`, `operate`, and `restraint`.

<a id="code"></a>

## Code and hardware

| Type | What it does | Where to read more |
| --- | --- | --- |
| `HDL_BLOCK` | Logic as code | [Chapter 5](05-hdl-blocks.md) |
| A `type_id` of your profile | Your own function in C | [Chapter 16](16-custom-nodes.md) |
| `I2C`, `SPI` | Exchanges data with a chip on a bus. `data_dest_addr` names the register that gets the answer. | [Elements in detail](../ELEMENTS.md#i2c--spi) |
