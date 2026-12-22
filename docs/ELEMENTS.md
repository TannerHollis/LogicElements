# Elements Reference

Every element LogicElements can compile: what it does, how to use it (ports /
properties in the circuit JSON), and an example disassembly of the instruction
it lowers to at `-O0`.

Notation used in example disassembly:

- `T_B[n]` / `T_F[n]` / `T_N[n]` — transient (compiler-allocated) temp registers.
- `%B[n]` / `%F[n]` / `%N[n]` — user registers.
- `%DIN[n]` / `%DOUT[n]` — digital input/output pins.
- `%AIN[n]` / `%AOUT[n]` — analog input/output pins.
- `%C[n]` / `T_C[n]` — complex phasor registers.
- `BLK[i] fn:0x.. -> in->out [args | outs]` — a variable-arity block call.
- `-` — unconnected/unused operand (defaults to a literal).

A circuit net connects an element port to a consumer port:

```json
{ "output": { "name": "IN0", "port": "out" },
  "inputs": [ { "name": "AND1", "port": "a" } ] }
```

---

## Table of contents

- [How element properties reach the runtime](#how-element-properties-reach-the-runtime)
- [I/O and storage](#io-and-storage)
  - [`DIGITALINPUT`](#digitalinput)
  - [`DIGITALOUTPUT`](#digitaloutput)
  - [`BOOLREGISTER`](#boolregister)
  - [`FLOATREGISTER`](#floatregister)
  - [`INTREGISTER`](#intregister)
  - [`ANALOGINPUT`](#analoginput)
  - [`ANALOGOUTPUT`](#analogoutput)
  - [`CONSTANT`](#constant)
- [Logic gates](#logic-gates)
  - [`AND`](#and)
  - [`OR`](#or)
  - [`NOT`](#not)
  - [`XOR`](#xor)
  - [`NAND` / `NOR`](#nand--nor)
  - [`MUX` (variable-arity block)](#mux-variable-arity-block)
- [Edge detection and latches](#edge-detection-and-latches)
  - [`RTRIG` / `FTRIG`](#rtrig--ftrig)
  - [`SR` / `RS` / `LATCH`](#sr--rs--latch)
- [Timers](#timers)
  - [`TON`](#ton)
  - [`TOF`](#tof)
  - [`TP`](#tp)
- [Counters](#counters)
  - [`CTU`](#ctu)
  - [`CTD`](#ctd)
  - [`CTUD`](#ctud)
- [Float arithmetic](#float-arithmetic)
  - [`CLAMP` (variable-arity block)](#clamp-variable-arity-block)
  - [Complex arithmetic (`%C`)](#complex-arithmetic-c)
  - [Conversions (complex register and rect/polar floats)](#conversions-complex-register-and-rectpolar-floats)
- [Comparisons](#comparisons)
- [Control, protection & phasor conversions](#control-protection--phasor-conversions)
  - [`PID`](#pid)
  - [`OVERCURRENT` / `OVERCURRENT_51`](#overcurrent--overcurrent_51)
  - [`DIRECTIONAL_67`](#directional_67)
  - [`RECLOSE_79`](#reclose_79)
  - [`BREAKER_FAILURE_50BF`](#breaker_failure_50bf)
  - [`PHASOR_1P` (variable-arity block)](#phasor_1p-variable-arity-block)
  - [`PHASOR_3P` (variable-arity block)](#phasor_3p-variable-arity-block)
  - [`FREQ_EST` (variable-arity block, ANSI 81)](#freq_est-variable-arity-block-ansi-81)
  - [`RECT2POLAR` (variable-arity block)](#rect2polar-variable-arity-block)
  - [`POLAR2RECT` (variable-arity block)](#polar2rect-variable-arity-block)
  - [`PHASOR_SHIFT` (variable-arity block)](#phasor_shift-variable-arity-block)
  - [`SYM_COMP`](#sym_comp)
  - [`DIFF` / `DIFF_87` (variable-arity block, dynamic N-input, dual-slope)](#diff--diff_87-variable-arity-block-dynamic-n-input-dual-slope)
  - [`PHASE_COMP` (variable-arity block, 3-in/3-out, ANSI 87T)](#phase_comp-variable-arity-block-3-in3-out-ansi-87t)
  - [`DISTANCE_21`](#distance_21)
  - [`FAULT_TYPE`](#fault_type)
  - [`DIST_21` - Mho distance relay with prefault-voltage memory](#dist_21---mho-distance-relay-with-prefault-voltage-memory)
- [Serial bus](#serial-bus)
  - [`I2C` / `SPI`](#i2c--spi)
- [DSP & filters](#dsp--filters)
- [Tags & board extensibility](#tags--board-extensibility)
  - [`TAG`](#tag)
  - [`CUSTOM` (variable-arity block)](#custom-variable-arity-block)
  - [`HDL_BLOCK` (compile-time synthesized HDL algorithm)](#hdl_block-compile-time-synthesized-hdl-algorithm)

---

## How element properties reach the runtime

A "complex" element has **tuning properties** (e.g. `PID` `kp`/`ki`/`kd`,
`LPF` `alpha`, `TON` `preset_ms`) plus wire operands. **Every** tuning property
is set by the circuit designer in the circuit JSON and **baked into the `.lebin`**
as concrete bytes of a **preconfigured state image** — no host/BSP code and no
runtime config pass is needed. The compiled circuit *is* the configuration.

At compile time the compiler materializes each stateful block's state struct
(`le_pid_state_t`, `le_lpf_state_t`, `le_timer_state_t`, …): it starts from
factory defaults (e.g. scaler `0..4095 → 0..100`, LPF `alpha=0.1`) and overwrites
fields with the circuit's properties, then appends the raw bytes to the image.

| Element | Properties baked into the state struct |
| :--- | :--- |
| `ANALOGINPUT` (scaled) / `SCALE_F` | `raw_min`,`raw_max`,`scale_min`,`scale_max`,`clamp` |
| `TON` / `TOF` / `TP` | `preset_ms` |
| `CTU` / `CTD` / `CTUD` | `preset` |
| `LPF` | `alpha` |
| `RATE_LIMITER` | `rising_rate`,`falling_rate` |
| `BIQUAD` | `b0`,`b1`,`b2`,`a1`,`a2` |
| `MOVING_AVG` / `RMS` / `MEDIAN` | `window_size` |
| `PEAK_DETECTOR` | `decay_rate` |
| `DEADBAND` | `threshold`,`center` |
| `WASHOUT` | `alpha` |
| `DERIVATIVE` | `alpha`,`gain` |
| `ZERO_CROSSING` | `hysteresis` |
| `LUT_1D` | `x[]`, `y[]`, `num_points` |
| `TOTALIZER` | `time_base_sec`,`scale_factor`,`max_limit` |
| `MIN_MAX_HOLD` | `mode` |
| `OVERCURRENT_51` | `pickup`,`time_dial`,`curve_type` |
| `DIRECTIONAL_67` | `method`, `angle`, `z_forward`, `z_reverse`, `margin`, `sector`, `min_current`, `min_current_reverse`, `min_voltage`, `restraint_ratio`, `memory_time`, `without_voltage` |
| `RECLOSE_79` | `shots`, `open_time_1` to `open_time_8`, `reset_time`, `lockout_reset_time`, `close_time`, `permit_timeout`, `trip_timeout`, `close_mode`, `open_time_from`, `opened_without_start`, `power_up` |
| `BREAKER_FAILURE_50BF` | `pickup`, `ground_pickup`, `trip_time`, `retrip_time`, `hold_time`, `check`, `seal_in`, `reset_mode` |
| `PID` | `kp`,`ki`,`kd`,`out_min`,`out_max` |
| `DISTANCE_21` | `reach_phase`, `reach_ground`, `resistance_phase`, `resistance_ground`, `line_angle`, `k0`, `k0_angle`, `shape_phase`, `shape_ground`, `direction`, `tilt`, `quad_polarizing`, `min_current_phase`, `min_current_ground`, `min_voltage`, `memory_time` |
| `FAULT_TYPE` | `min_current`, `a0`, `a2`, `three_phase_current` |
| `DIST_21` | `reach`,`line_angle`,`offset`,`offset_angle`,`prefault_v_threshold`,`prefault_v_duration` |
| `PHASOR_1P` | `samples_per_cycle`, `self_sync`, `harmonic` |
| `PHASOR_3P` | `samples_per_cycle`, `self_sync`, `harmonic` |
| `FREQ_EST` | `nominal_freq_hz`, `hysteresis`, `min_freq_hz`, `max_freq_hz`, `filter_alpha` |
| `DIFF_87` | `input_count` (N complex phasors), `o87p`,`slp1`,`irs1`,`slp2`, `u87p`, `second_ratio`, `fourth_ratio`, `fifth_ratio`, `harmonics`, `restraint_mode`, `slope_from` |
| `PHASE_COMP` | `compensation` (1-12, SEL matrix index) |

At load, `le_loader_load` **memcpy's the state image** into the platform's RAM
state workspace and records each kind group's byte offset; handlers resolve their
block by `workspace + kind_base[kind] + idx * sizeof`. Capacity is checked once
against the workspace size, not per-type element caps.

> The **wire operands** (`in_a`/`in_b`/block `args`) are separate from properties:
> they are the live signals wired in the circuit net, evaluated every scan.
> Properties are static tuning baked at compile time; operands are data.

The only things a host/BSP must still do at runtime are not block-tuning:
serial-bus (I2C/SPI) peripheral payload buffers, and supplying raw ADC values —
the block parameters themselves come from the circuit.

---

## I/O and storage

### `DIGITALINPUT`
A physical digital input pin. Produces **no instruction** — it only defines an
address that consumer elements reference.

- Properties: `address` (`%DIN0`, `%DIN1`, ...).
- Output port: `out`.

```json
{ "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" }
```
```
(no instruction emitted)
```

### `DIGITALOUTPUT`
A physical digital output pin. Lowers to a `MOVE` from its source.

- Properties: `address` (`%DOUT0`, `%DOUT1`, ...), and optionally `safe_state` (0 or 1): the value that the output takes when the program stops or a scan fails. Without it, the output keeps its last value.
- Input port: `in`.

```json
{ "name": "OUT0", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
```
```
[0000]  MOVE           %DIN[0]       -            -> %DOUT[0]
```

### `BOOLREGISTER`
A named boolean register (`%B`). Lowers to a `MOVE`.

- Properties: `value`, `alias`, `retentive`. The compiler chooses the place.
- Input port: `in`. Output port: `out`.

```json
{ "name": "B0", "type": "BOOLREGISTER" }
```
```
[0000]  MOVE           %DIN[0]       -            -> %B[0]
```

### `FLOATREGISTER`
A named float register (`%F`). Lowers to a `MOVE_F`.

- Properties: `value`, `alias`, `retentive`. The compiler chooses the place.
- Input port: `in`. Output port: `out`.

```json
{ "name": "R0", "type": "FLOATREGISTER" }
```
```
[0000]  MOVE_F         1.0f         -            -> %F[0]
```

### `INTREGISTER`
A named integer register (`%N`). Lowers to a `MOVE`.

- Properties: `value`, `alias`, `retentive`. The compiler chooses the place.
- Input port: `in`. Output port: `out`.

```json
{ "name": "N0", "type": "INTREGISTER" }
```
```
[0000]  MOVE           %DIN[0]       -            -> %N[0]
```

### `ANALOGINPUT`
An analog input channel (`AIN`). In **raw** mode produces no instruction. In
**float / scaled** mode it emits a `SCALE_F` that linear-maps the value of the pin.

- Properties: `channel`, `mode` (`raw` | `float` | `scaled`), `raw_min`,
  `raw_max`, `scale_min`, `scale_max`, `units`, `clamp`.
- The scaling parameters (`raw_min`, `raw_max`, `scale_min`, `scale_max`,
  `clamp`) are **baked into the `.lebin`** as bytes of the scaler state
  struct (the state image) (see
  [How element properties reach the runtime](#how-element-properties-reach-the-runtime)).
- `raw_min` and `raw_max` are in the unit that the firmware of the board supplies. If it supplies
  volts, use for example 0 and 3.3. The default, 0 to 4095, is for a board that supplies the
  counts of a 12-bit ADC.

```json
{ "name": "AI0", "type": "ANALOGINPUT", "channel": 0, "mode": "float",
  "raw_min": 0, "raw_max": 4095, "scale_min": 0.0, "scale_max": 100.0 }
```
```
[0000]  SCALE_F        %AIN[0]      SCL[0]       -> T_F[0]
```

### `ANALOGOUTPUT`
An analog output channel (`%AOUT`). Directs an internal float signal to a physical DAC output channel.

- Properties: `channel` (DAC channel index, e.g. `0`), and optionally `safe_value`: the value that the output takes when the program stops or a scan fails. Without it, the output keeps its last value.
- Input: `in` (float signal).
- Lowers to a `MOVE_F` instruction (or is coalesced by the optimizer) writing directly to `%AOUT[channel]`.

```json
{ "name": "AO0", "type": "ANALOGOUTPUT", "channel": 0 }
```
```
[0000]  MOVE_F         %F[0]        -            -> %AOUT[0]
```

### `CONSTANT`
A literal that feeds consumers. It folds away (`LE_CONST_FALSE` / `TRUE` /
`ZERO_F` / `ONE_F`) and produces **no instruction**.

- Properties: `dataType`/`data_type` (`Boolean` | `Float` | `Int`), `value`.

```json
{ "name": "C1", "type": "CONSTANT", "dataType": "Boolean", "value": true }
```
```
(no instruction emitted)
```

---

## Logic gates

Boolean combinational logic. Each lowers to exactly one instruction writing a
temp boolean.

### `AND`
- Inputs: `a`, `b`. Output: `out` = `a AND b`.
```
[0000]  AND            FALSE        -            -> T_B[0]
```

### `OR`
- Inputs: `a`, `b`. Output = `a OR b`.
```
[0000]  OR             FALSE        -            -> T_B[0]
```

### `NOT`
- Input: `in`. Output = `NOT in`.
```
[0000]  NOT            FALSE        -            -> T_B[0]
```

### `XOR`
- Inputs: `a`, `b`. Output = `a XOR b`.
```
[0000]  XOR            FALSE        -            -> T_B[0]
```

### `NAND` / `NOR`
- Inputs: `a`, `b`. Output = `NOT (a AND b)` / `NOT (a OR b)`.
```
[0000]  NAND           FALSE        -            -> T_B[0]
[0000]  NOR            FALSE        -            -> T_B[0]
```

### `MUX` (variable-arity block)
Selects between two inputs by a selector. Emitted as a **3-in / 1-out block**.

- Inputs: `sel`, `in0`, `in1`. Output = `sel ? in1 : in0`.
```
[0000]  MUX            BLK[0]       fn:0x01      -> 3->1 [%DIN[2] %DIN[0] %DIN[1] | %DOUT[0]]
```
---

## Edge detection and latches

### `RTRIG` / `FTRIG`
Rising- / falling-edge detectors (single output pulse).

- Input: `in` (signal). Output: `out` (one-cycle pulse).

```json
{ "name": "R1", "type": "RTRIG" }
```
```
[0000]  RTRIG          FALSE        -            -> T_B[0]
[0000]  FTRIG          FALSE        -            -> T_B[0]
```

### `SR` / `RS` / `LATCH`
Set/Reset latches. `SR` is set-dominant, `RS` is reset-dominant; `LATCH` maps
to `SR` (`dominant: "Set Dominant"`) or `RS` (`dominant: "Reset Dominant"`).
Output `q` is persistent memory held at the destination.

- Inputs: `s`/`set`, `r`/`reset`. Output: `out` = `q`.

```json
{ "name": "L1", "type": "RS" }
```
```
[0000]  SR             FALSE        -            -> T_B[0]
[0000]  RS             FALSE        -            -> T_B[0]
```

---

## Timers

Stateful `le_timer_state_t` instances baked into the preconfigured state image.
Each emits one instruction.

> **`preset_ms` is baked into the `.lebin`** as bytes of the timer state
> struct (the state image) (see
> [How element properties reach the runtime](#how-element-properties-reach-the-runtime)),
> so the circuit fully configures the timer — no host/BSP code needed.

### `TON`
On-delay timer. `in` rising arms it; `q = 1` once `now - start >= preset_ms`.

- Properties: `preset_ms` (baked). Input: `in`. Output: `out` (`q`).

```json
{ "name": "T1", "type": "TON", "preset_ms": 1000 }
```
```
[0000]  TON            FALSE        -            -> T_B[0]
```

### `TOF`
Off-delay timer. Input: `in`. Output: `out` (`q`).

```json
{ "name": "T1", "type": "TOF", "preset_ms": 1000 }
```
```
[0000]  TOF            FALSE        -            -> T_B[0]
```

### `TP`
Pulse timer. Input: `in`. Output: `out` (`q`).

```json
{ "name": "T1", "type": "TP", "preset_ms": 1000 }
```
```
[0000]  TP             FALSE        -            -> T_B[0]
```

---

## Counters

Stateful `le_counter_state_t` instances baked into the preconfigured state image. Each
counts on rising edges of its trigger.

> **`preset` is baked into the `.lebin`** as bytes of the counter state
> struct (the state image) (see
> [How element properties reach the runtime](#how-element-properties-reach-the-runtime)),
> so the circuit fully configures the counter — no host/BSP code needed.

### `CTU`
Count-up. Input: `cu` (in `in`). Optional reset: `r`. Done when `count >= preset`.

```json
{ "name": "C1", "type": "CTU", "preset": 10 }
```
```
[0000]  CTU            FALSE        -            -> T_B[0]
```

### `CTD`
Count-down. Input: `cd`. Done when `count <= 0`.

```
[0000]  CTD            FALSE        -            -> T_B[0]
```

### `CTUD`
Count up/down (`cu` in `in_a`, `cd` in `in_b`). Done when `count >= preset`.

```
[0000]  CTUD           FALSE        -            -> T_B[0]
```

---

## Float arithmetic

Each float op reads two float operands and writes a temp float.

| Element | Opcode | Formula |
| :--- | :--- | :--- |
| `ADD` | `ADD_F` | `a + b` |
| `SUB` / `SUBTRACT` | `SUB_F` | `a - b` |
| `MUL` / `MULTIPLY` | `MUL_F` | `a * b` |
| `DIV` / `DIVIDE` | `DIV_F` | `a / b` (0-safe) |
| `ABS` | `ABS_F` | `|a|` |
| `NEG` | `NEG_F` | `-a` |
| `MIN` | `MIN_F` | `min(a,b)` |
| `MAX` | `MAX_F` | `max(a,b)` |

Example disassembly (all single-operand/2-operand floats write a temp):

```
[0000]  ADD_F          0.0f         0.0f         -> T_F[0]
[0000]  ABS_F          0.0f         0.0f         -> T_F[0]
```

### `CLAMP` (variable-arity block)

Clamps a float to **independent** `min`/`max` bounds (asymmetric; not `-b, +b`).
Emitted as a **3-in / 1-out block**: `[value, min, max] -> [out]`. Both bounds are
wireable inputs (registers, constants, or computed values), swapped-guarded so
`min > max` still clamps correctly.

```json
{ "name": "CL1", "type": "CLAMP" }
```
```
[0000]  CLAMP_F        BLK[0]       fn:0x0D      -> 3->1 [T_F[0] T_F[1] T_F[2] | T_F[3]]
```

### Complex arithmetic (`%C`)

Complex values use a dedicated register region (`%C`, `LE_REGION_CMPLX`). Each
complex register holds a real+imaginary pair as one `CMPLX[n]` address.

| Element | Opcode | Meaning |
| :--- | :--- | :--- |
| `CADD` | `CADD_F` | `c = a + b` |
| `CSUB` | `CSUB_F` | `c = a - b` |
| `CMUL` | `CMUL_F` | `c = a * b` |
| `CDIV` | `CDIV_F` | `c = a / b` |
| `COMPLEXREGISTER` | `MOVE_C` | named `%C` register (in→out) |

```json
{ "name": "SUM", "type": "CADD" }
```
```
[0000]  CADD_F         %C[0]     %C[1]     -> %C[0]
```

### Conversions (complex register and rect/polar floats)

All conversions are variable-arity blocks. The six form a complete round-trip set:

| Element (in -> out) | Block func | Signature |
| :--- | :--- | :--- |
| `RECT2POLAR` | `RECT2POLAR` | `[real, imag] -> [mag, angle]` |
| `POLAR2RECT` | `POLAR2RECT` | `[mag, angle] -> [real, imag]` |
| `COMPLEX2POLAR` | `COMPLEX2POLAR` | `[CMPLX] -> [mag, angle]` |
| `COMPLEX2RECT` | `COMPLEX2RECT` | `[CMPLX] -> [real, imag]` |
| `RECT2COMPLEX` | `RECT2COMPLEX` | `[real, imag] -> [CMPLX]` |
| `POLAR2COMPLEX` | `POLAR2COMPLEX` | `[mag, angle] -> [CMPLX]` |

```json
{ "name": "POL", "type": "COMPLEX2POLAR" }
```
```
[0000]  COMPLEX2POLAR  BLK[0]       fn:0x06      -> 1->2 [%C[0] | T_F[0] T_F[1]]
```

```json
{ "name": "C", "type": "RECT2COMPLEX" }
```
```
[0000]  RECT2COMPLEX   BLK[0]       fn:0x0B      -> 2->1 [T_F[0] T_F[1] | %C[0]]
```

> `COMPLEX2RECT` decomposes a complex register into **real and imaginary** floats
> (it does *not* reconstruct a complex from polar floats — use `POLAR2COMPLEX` for
> that). `COMPLEX2POLAR` decomposes into magnitude and angle.
> ---

## Comparisons

Float inputs compared to a boolean output (`a OP b`).

| Element | Opcode |
| :--- | :--- |
| `CMP_GT` | `CMP_GT` |
| `CMP_LT` | `CMP_LT` |
| `CMP_GE` | `CMP_GE` |
| `CMP_LE` | `CMP_LE` |
| `CMP_EQ` | `CMP_EQ` (epsilon-tolerant) |
| `CMP_NE` | `CMP_NE` |

```
[0000]  CMP_EQ         0.0f         -            -> T_B[0]
```
---

## Control, protection & phasor conversions

### `PID`
Closed-loop PID controller. State is an `le_pid_state_t` baked into the state image.

- Inputs: `sp` (setpoint), `pv` (process value). Output: control output.
- Properties: `kp`, `ki`, `kd`, `out_min`, `out_max` — **baked into the `.lebin`**
  as bytes of the PID state struct (the state image) (see
  [How element properties reach the runtime](#how-element-properties-reach-the-runtime)).

```
[0000]  PID            0.0f         0.0f         -> T_F[0]
```

### `OVERCURRENT` / `OVERCURRENT_51`
IEC/IEEE inverse-time overcurrent (**ANSI 51**). `OVERCURRENT_51` is the preferred
ANSI-convention name; `OVERCURRENT` is accepted as an alias. Emitted as a
**variable-arity block builtin** (`LE_FUNC_OVERCURRENT_51`): one **complex phasor**
`a` + a boolean **`enable`** input -> bool trip.

- `a` / `current` / `i_c` / `in`: complex phasor input; its **magnitude** drives the
  inverse-time curve (`M = |i_c| / pickup` in per-unit). Unconnected = `LE_CONST_ZERO_C`.
- `enable` / `en` / `on` / `b`: **boolean enable** input. It is **AND'd with the
  pickup evaluation BEFORE the timing accumulator** — only an ENABLED element with
  `M > 1` accrues operate time; otherwise it cools along the reset curve and can
  never trip. Unconnected = `LE_CONST_TRUE` (always enabled). Wire a directionality
  boolean here for a **ground directional overcurrent** element, or any designer
  boolean to just enable/disable it.
- `trip`, also `out`: trip boolean.
- `pickup`, also `picked_up`: on while the element is enabled and `M > 1`, so before the trip. A
  program that uses this output needs firmware that knows the function `0x1A`.

**Inverse-time model** (IEEE C37.112 / IEC 60255):

```
t_operate = time_dial * (A / (M^p - 1) + B),   M = |i_c| / pickup  (for M > 1)
t_reset   = time_dial * (4.6  / (1 - M^2))                           (for M < 1)
```

The runtime integrates `dt / t_operate` into an accumulator each scan and **trips
when it reaches 1.0** (= the full operate time has elapsed); it cools symmetrically
along `t_reset` below pickup. Divisions are clamped near `M = 1` (the operate/reset
times blow up there, so the accumulator simply holds — no divide-by-zero, no
denominator sign flip for a disabled element sitting above pickup).

- `curve_type` selects a standard curve (default **IEC Very Inverse**):
  - IEC `NORMAL` (A=0.14, p=0.02), `VERY` (A=13.5, p=1), `EXTREME` (A=80, p=2)
  - IEEE `MODERATELY` (A=0.0515, B=0.114, p=0.02), `VERY` (A=19.61, B=0.491, p=2),
    `EXTREME` (A=28.2, B=0.1217, p=2), `SHORT-TIME` (A=0.00342, B=0.00262, p=0.02),
    `LONG-TIME` (A=26.13, B=0.349, p=2)
  - IEC `LONG` (A=120, p=1), `SHORT` (A=0.05, p=0.04)
  - U.S. `US_MODERATELY` (A=0.0104, B=0.0226, p=0.02), `US_INVERSE` (A=5.95, B=0.18, p=2),
    `US_VERY` (A=3.88, B=0.0963, p=2), `US_EXTREME` (A=5.67, B=0.0352, p=2),
    `US_SHORT` (A=0.00342, B=0.00262, p=0.02)
  - The short names `U1` to `U5` stand for the U.S. curves in this order, and `C1` to `C5` for
    IEC normal, very, extreme, long, and short.
- **Definite time**: `curve_type` = `DEFINITE_TIME`, or 9. The element trips `time_dial`
  **seconds** after the current went above the pickup, however large the current is, and
  resets at once below it. A time of 0 trips in the first scan. The runtime counts scans, so
  long times stay exact.
- **Custom curve**: provide `curve_a` / `curve_b` / `curve_p` (or `a_coeff`/`b_coeff`/
  `p_coeff`). `curve_a` is required; `curve_b` defaults to 0 and `curve_p` to 1.
  The element is marked `LE_CURVE_CUSTOM` and the coefficients are
  baked verbatim.
- Properties: `pickup`, `time_dial`, `curve_type`, `curve_a/curve_b/curve_p` —
  **baked into the `.lebin`** and resolved to coefficients the target runtime uses
  directly (see [How element properties reach the runtime](#how-element-properties-reach-the-runtime)).

```
{ "type": "OVERCURRENT_51", "pickup": 600.0, "time_dial": 1.0, "curve_type": "IEC_VERY" }
{ "type": "OVERCURRENT_51", "pickup": 600.0, "time_dial": 1.0, "curve_a": 30.0, "curve_p": 2.0 }
{ "type": "OVERCURRENT_51", "pickup": 600.0, "time_dial": 0.25, "curve_type": "DEFINITE_TIME" }
```

```
[0000]  OVERCURRENT_51 BLK[0]       -> 2->1 [%C[0] | T_B[0] | T_B[1]]
```

### `DIRECTIONAL_67`
Direction of a fault (**ANSI 67**, and 32), from a voltage and a current. Connect the output to
the `enable` input of an `OVERCURRENT_51` to make that one directional.

- **Inputs**: `v` (complex; aliases `voltage`, `polarizing`), `i` (complex; alias `current`),
  `enable` (bool, on if not connected), `restraint` (complex, optional).
- **Outputs**: `forward` (bool, also `out`), `reverse` (bool), `measured` (float): the impedance,
  or the angle in degrees.

| Property | Default | Meaning |
| --- | --- | --- |
| `method` | `Impedance` | `Impedance`, for negative and zero sequence, or `Angle`, for phases and positive sequence |
| `angle` | 60 | Impedance: angle of the line. Angle: how far the current lags the voltage in the most sensitive direction. In degrees |
| `z_forward`, `z_reverse` | 0, the same as `z_forward` | Impedance: forward below the first, and reverse above the second |
| `margin` | 0.25 | Impedance: moves the two limits apart, by this part of the limit and of \|V\| / \|I\|. 0 turns it off |
| `sector` | 90 | Angle: largest angle to either side of `angle`, in degrees, up to 90 |
| `min_current`, `min_current_reverse` | 0.1, the same as `min_current` | Least current for forward, and for reverse |
| `restraint_ratio` | 0 | Least current as a part of the current at `restraint`. 0 turns it off |
| `min_voltage` | 1 | Angle: below this voltage, the memory is used |
| `memory_time` | 0.1 | Angle: how long the memory is used, in seconds |
| `without_voltage` | `Neither` | Angle: the answer if there was no voltage since the current began: `Neither`, or `Forward` |

**Impedance**: `z = Re[V * conj(I * 1<angle)] / |I|^2`. With the source behind the relay, a fault in
front shows the negative impedance of that source, and a fault behind it the positive impedance of
the line and the source at the other end. So half of the impedance of the line is a good limit for both.
With the `margin` m, the limits become as follows, where a limit below 0 changes the sign of the first m:

```
forward if z < (1 + m) * z_forward - m * |V| / |I|
reverse if z > (1 - m) * z_reverse + m * |V| / |I|
```

**Angle**: forward if the angle between V and I is within `sector` of `angle`, and reverse if it's
within `sector` of the opposite. If the voltage collapses, the element uses the voltage from before,
and after `memory_time`, the last answer stays until the current is gone. The memory turns along with
the voltage, so phasors that aren't aligned to a reference work too. To use this method with a
negative or zero sequence, add 180 to `angle`.

```json
{ "name": "32Q", "type": "DIRECTIONAL_67", "angle": 64, "z_forward": "Z1 / 2", "z_reverse": "Z1 / 2 + 0.1", "min_current": 0.5, "min_current_reverse": 0.25, "restraint_ratio": 0.1 }
{ "name": "32P", "type": "DIRECTIONAL_67", "method": "Angle", "angle": 64, "min_current": 1, "min_voltage": 7 }
```
```
[0000]  DIRECTIONAL_67 fn:0x16   BLK[0]       -            -> 4->3 [%C[0] %C[1] TRUE 0+0j | T_B[0] T_B[1] T_F[0]]
```

### `RECLOSE_79`
Reclosing of a breaker (**ANSI 79**), with up to eight shots. Only `start` and `closed` have to be
connected. All times are in seconds.

| Input | If not connected | Meaning |
| --- | --- | --- |
| `start` | off | A trip that wants a reclosing. It never closes while this is on |
| `closed` | off | The breaker is closed |
| `enable` | on | Off: no function, and all outputs are off |
| `block` | off | Goes to lockout, and stays there |
| `pause` | off | Holds the open time and the closing. The times until the shots start over begin again, so connect a pickup to prevent that during a fault |
| `permit` | on | Allows the closing when the open time is over, such as after a synchronism check |
| `advance` | off | Counts one shot for each rising edge. While the breaker is closed, this follows another recloser. While it's open, it skips a shot |
| `reset` | off | A rising edge ends a lockout, or the wait after a reclosing, if the breaker is closed |
| `dead_time` | 0 | Above 0: the open time in seconds, instead of the one from the list |

| Output | Meaning |
| --- | --- |
| `close`, also `out` | Close the breaker |
| `ready` | Closed, with all shots left |
| `cycle` | From the start until the shots start over, or until lockout |
| `lockout` | It doesn't close any more |
| `success` | On for one scan when the breaker stayed closed for the reset time |
| `shot` | Shots that were used, as an integer. In lockout, it's the number of all shots |
| `state` | 0 off, 1 ready, 2 waits for the breaker to open, 3 open time, 4 waits for `permit`, 5 closing, 6 closed again, 7 lockout |
| `reason` | Why it's in lockout: 1 last shot, 2 `block`, 3 opened without a start, 4 didn't open, 5 didn't close, 6 no `permit` in time, 7 just switched on |
| `time_left` | Seconds until the time of this state is over |

| Property | Default | Meaning |
| --- | --- | --- |
| `shots` | 2 | Number of shots, 0 to 8 |
| `open_time_1` to `open_time_8` | 0.5, then 10 | Open time before each shot. Without one of its own, a shot uses the time before it. 10 is the default for the second one only if you set neither |
| `open_time_from` | `Breaker open` | Where the open time starts: `Breaker open`, or `Start` |
| `reset_time` | 30 | Closed time after which the shots start over |
| `lockout_reset_time` | 10 | The same after a lockout. 0: only the input `reset` ends it |
| `close_mode`, `close_time` | `Until closed`, 1 | The close signal ends when the breaker is closed, or after this time at the latest. With `Pulse`, it always lasts this long |
| `permit_timeout` | 10 | Longest wait for `permit`, then lockout. 0: no limit |
| `trip_timeout` | 1 | Longest time for the breaker to open, then lockout. 0: no limit |
| `opened_without_start` | `Lockout` | If the breaker opens without a start: `Lockout`, `Ignore`, or `Reclose` |
| `power_up` | `Lockout` | At the start, with a closed breaker: `Lockout`, or `Ready`. An open breaker always means lockout |

A start during the last shot's reset time leads to lockout right away, so that `lockout` is already on
during the last trip. If somebody else closes the breaker during the open time, this counts as a shot.

```json
{ "name": "79", "type": "RECLOSE_79", "shots": 3, "open_time_1": 0.5, "open_time_2": 15, "reset_time": 30 }
```
```
[0000]  RECLOSE_79     fn:0x17   BLK[0]       -            -> 9->9 [%B[0] %B[1] TRUE FALSE FALSE TRUE FALSE FALSE 0.0f | T_B[0] ... T_N[0] T_N[1] T_N[2] T_F[0]]
```

### `BREAKER_FAILURE_50BF`
Breaker failure (**ANSI 50BF**). If a breaker got a trip and is still closed after a time, the element
trips the breakers around it. All times are in seconds. Only `start` and what `check` needs have to be
connected.

| Input | If not connected | Meaning |
| --- | --- | --- |
| `start` | off | The breaker got a trip |
| `a`, `b`, `c` | 0 | Currents through the breaker, as phasors. One is enough |
| `closed` | off | A contact of the breaker. Only used if `check` is `Contact` or `Either` |
| `enable` | on | Off: ends the time and the trip at once |
| `reset` | off | Ends the trip, if `reset_mode` is `Reset input` |

| Output | Meaning |
| --- | --- |
| `trip`, also `out` | Trip the breakers around |
| `retrip` | Trip the same breaker again, from `retrip_time` on until it opens |
| `timing` | Started, and the breaker is still closed |
| `flowing` | A current is above its pickup |
| `time_left` | Seconds until the trip |

| Property | Default | Meaning |
| --- | --- | --- |
| `trip_time` | 0.2 | Time from the start to `trip`. Longer than the breaker needs to open, plus a margin |
| `retrip_time` | 0 | Time from the start to `retrip`. 0: at once |
| `pickup` | 0.5 | A phase current above this flows |
| `ground_pickup` | 0 | The same for the sum of the three phases. 0: not used |
| `check` | `Current` | What shows that the breaker is still closed: `Current`, `Contact`, `Either` of them, or `None`, so that only the start and the time count |
| `seal_in` | false | True: a short start is enough. It then lasts until the breaker is open. Without a check, it lasts until the trip |
| `hold_time` | 0.1 | Shortest length of `trip` |
| `reset_mode` | `Breaker open` | `trip` ends when the breaker is open or the start is gone. With `Reset input`, it also waits for the input `reset` |

The time starts over whenever the breaker looks open or the start ends. The current comes from a phasor,
which needs up to one period to reach 0 after the breaker opened. Add this to `trip_time`.

```json
{ "name": "50BF", "type": "BREAKER_FAILURE_50BF", "pickup": 0.5, "trip_time": 0.2, "seal_in": true }
```
```
[0000]  BREAKER_50BF   fn:0x1C   BLK[0]       -            -> 7->5 [%B[0] %C[0] %C[1] %C[2] FALSE TRUE FALSE | T_B[0] T_B[1] T_B[2] T_B[3] T_F[0]]
```

> The obsolete scalar `LE_OP_OVERCURRENT` opcode was **removed** (replaced by a
> reserved placeholder at `0x71`); the element always compiles to the block form.

### `PHASOR_1P` (variable-arity block)
Dynamic frequency phasor extractor with self-sync support. Emitted as a **3-in / 1-out block** producing a
**complex phasor** (`%C`), synchronized to a reference phasor so the result
stays stable relative to it instead of rotating with the system frequency.

- **Inputs**: `sample` (float), `sync` (complex phasor), `freq_hz` (float). Output: `phasor` (`%C`)

- **Properties**:
  - `samples_per_cycle` (default 16): Number of samples per power cycle for the DFT window
  - `self_sync` (default false): When true, output angle is 0-degree referenced; when false, referenced to sync phasor
  - `harmonic` (default 1): Which multiple of `freq_hz` to measure, such as 2 for the second harmonic. The window stays
    one period of `freq_hz`, so the fundamental and all other harmonics cancel out. The reference turns that many times as
    fast, so the phasor stands still too. It takes more than two samples for each cycle of the harmonic. With fewer, the
    output is 0, and the compiler warns about it. The fifth harmonic at 60 Hz needs at least 660 scans per second. A
    program with a harmonic above 1 needs firmware that knows the function `0x18`, or `0x19` for `PHASOR_3P`

- **Cadence**: The scan rate is **not** an element property. It is strictly derived
  from the enforced VM scan period (`le_rt_scan_dt()`); the per-element
  `scan_rate_hz` / `sample_rate_hz` override is removed.

- **Behavior**:
  - The `freq_hz` input determines which subset of high-rate samples to use for the DFT
  - Higher frequency = fewer samples per cycle; lower frequency = more samples per cycle
  - The window is a whole number of samples: scan rate / `freq_hz`, rounded, from 4 to 64
  - When `self_sync` = false (default): Output angle is referenced to the sync phasor (sync angle = 0). The size of the sync phasor doesn't change the output. With no sync phasor, or with one of size 0, the output is the raw phasor
  - When `self_sync` = true: Output angle is 0-degree referenced (self-synchronized)

```json
{ "name": "P1", "type": "PHASOR_1P", "samples_per_cycle": 16, "self_sync": false }
```
```
[0000]  PHASOR_1P      BLK[0]       fn:0x05      -> 2->1 [%AIN[0] %C[0] | %C[0]]
```

### `PHASOR_3P` (variable-arity block)
Three-phase dynamic frequency phasor extractor. Banks **three independent
single-phase phasor extractors** (a, b, c) against a single bus reference phasor
and a single system frequency, so all three output phasors stay phase-correct
relative to one another. Each phase runs the same `PHASOR_1P` DFT and
self-sync logic, sharing all element properties.

- **Inputs**: `sample_a`, `sample_b`, `sample_c` (float), `sync` (complex phasor), `freq_hz` (float).
  Outputs: `phasor_a`, `phasor_b`, `phasor_c` (each `%C`; also aliased as `a`/`b`/`c` and `out`).

- **Properties** (applied identically to all three phases):
  - `samples_per_cycle` (default 16): Number of samples per power cycle for the DFT window
  - `self_sync` (default false): When true, each output angle is 0-degree referenced; when false, referenced to the shared sync phasor
  - `harmonic` (default 1): Which multiple of `freq_hz` to measure, as in `PHASOR_1P`

- **Cadence**: Sample rate derives from the enforced VM scan period
  (`le_rt_scan_dt()`); no per-element `scan_rate_hz` override.

- **Behavior**: Identical to `PHASOR_1P`, but the `sample_a/b/c` inputs each feed
  their own DFT accumulator. The `freq_hz` input picks the (shared) DFT window and
  the `sync` phasor is the common reference at which all three phase angles are
  expressed. With a balanced `cos(2πft + φ)` set you recover three phasors with
  magnitudes ≈ amplitude and angles ≈ φ_a/φ_b/φ_c.

```json
{ "name": "P3", "type": "PHASOR_3P", "samples_per_cycle": 16, "self_sync": false }
```
```
[0000]  PHASOR_3P      BLK[0]       fn:0x10      -> 5->3 [%AIN[0] %AIN[1] %AIN[2] %C[0] %AIN[3] | %C[0] %C[1] %C[2]]
```

### `FREQ_EST` (variable-arity block, ANSI 81)
Dynamic fundamental frequency estimator for under/over-frequency protection
(81U/81O) and dynamic phasor tracking. Emitted as a **1-in / 2-out** block: a float
sample in; a float `freq_hz` and a bool `valid` out. The sampling rate is strictly
derived from the enforced VM scan cadence (`le_rt_scan_dt()`); **no sample-rate
property is stored** — the circuit owns the scan rate, not the element.

- **Inputs**: `sample` (float; aliases `in`, `x`, `a`, `pv`).
  Outputs: `freq_hz` (float; aliases `freq`, `out`), `valid` (bool; aliases `lock`, `tracking`).

- **Properties**:
  - `nominal_freq_hz` (default 60): Fallback center frequency (50 or 60 Hz)
  - `hysteresis` (default 0.05): Noise deadband threshold around zero
  - `min_freq_hz` (default 45), `max_freq_hz` (default 65): Validity bounds
  - `filter_alpha` (default 0.0): Optional EWMA output smoothing (0 = unfiltered)

- **Behavior** (hysteresis noise rejection → sub-sample zero-crossing interpolation
  → period/frequency → bounds gating):
  - Healthy in-bounds measurement → `freq_hz` = measured, `valid` = true
  - **Out-of-bounds but measured** → `freq_hz` = measured, `valid` = false
    (the true under/over-frequency is still reported so 81U/81O can trip)
  - **Loss of potential / stall** (no crossing within 1.25× the `min_freq_hz`
    period) → `freq_hz` = `nominal_freq_hz`, `valid` = false

```json
{ "name": "F1", "type": "FREQ_EST", "nominal_freq_hz": 60.0, "hysteresis": 0.05, "min_freq_hz": 45.0, "max_freq_hz": 65.0 }
```
```
[0000]  FREQ_EST       BLK[0]       fn:0x11      -> 1->2 [%AIN[0] | T_F[0] T_B[0]]
```

### `RECT2POLAR` (variable-arity block)
Rectangular → polar. **2-in / 2-out** block: `[real, imag] -> [mag, angle]`.

```json
{ "name": "P1", "type": "RECT2POLAR" }
```
```
[0000]  RECT2POLAR     BLK[0]       fn:0x02      -> 2->2 [T_F[0] T_F[1] | T_F[1] T_F[0]]
```

### `POLAR2RECT` (variable-arity block)
Polar → rectangular. **2-in / 2-out** block: `[mag, angle] -> [real, imag]`.

```
[0000]  POLAR2RECT     BLK[0]       fn:0x03      -> 2->2 [...]
```

### `PHASOR_SHIFT` (variable-arity block)
Rotates a phasor CCW by a wired angle. **3-in / 2-out** block:
`[real, imag, delta_rad] -> [real', imag']`.

```
[0000]  PHASOR_SHIFT   BLK[0]       fn:0x04      -> 3->2 [...]
```

### `SYM_COMP`
Three-phase symmetrical (Fortescue) components. Takes the three phase phasors on
`a`, `b`, and `c`, and writes three complex phasors: `seq_0` (zero), `seq_1`
(positive, also the default output `out`), and `seq_2` (negative sequence).
Each is scaled by 1/3, so a balanced set of 10 gives `seq_1` = 10.

```
[0002]  SYM_COMP       fn:0x15   BLK[2]       -            -> 3->3 [%C[0] %C[1] %C[2] | %C[3] %C[4] %C[5]]
```

### `DIFF` / `DIFF_87` (variable-arity block, dynamic N-input, dual-slope)
Dual-slope differential protection (**ANSI 87**) over **N user-defined complex
phasor inputs** (`DIFF_87` is the preferred ANSI-convention name; `DIFF` is an
alias). The designer sets `input_count` (2..**30**; large-bus differential uses
many phasor terminals); the compiler emits one block call with N complex inputs.

The **operate** current is the magnitude of the phasor vector sum; the
**restraint** current is the **sum** of the phasor magnitudes (no averaging —
large-bus convention). The relay trips when operate exceeds a **dual-slope**
characteristic (SEL-style `O87P`/`SLP1`/`IRS1`/`SLP2`):

```
threshold = o87p + slp1 * I_rt                 for I_rt <= irs1
threshold = o87p + slp1*irs1 + slp2*(I_rt-irs1) for I_rt >  irs1
```

- Properties: `input_count` (complex inputs, 2..30), plus the dual-slope curve:
  `o87p` (pickup, default 0.3), `slp1` (first slope, default 0.25),
  `irs1` (restraint knee, default 1.5, alias `ips1`), `slp2` (second slope,
  default 0.60) — all **baked into the `.lebin`** state image.

**Transformers, and measured values.** The element has more inputs, outputs, and settings. All of them are
optional. If a circuit uses one of them, or sets `o87p`, `slp1`, or `slp2` to 0, the compiler emits the function `0x1B`
instead of `0x0C`, and the program needs firmware that knows it.

| Input | If not connected | Meaning |
| --- | --- | --- |
| `second`, `fourth`, `fifth` | 0 | Harmonics of the operate current, as phasors. Add the harmonics of all currents with `CADD`, or measure the sum of the samples with one `PHASOR_1P` for each |
| `enable` | on | Off: no trip. It still measures |
| `block` | off | Holds back the restrained trip, but not the unrestrained one |

| Output | Meaning |
| --- | --- |
| `trip`, also `out` | `restrained` or `unrestrained` |
| `restrained` | Operate current above the slopes, and not blocked |
| `unrestrained` | Operate current above `u87p`, whatever the harmonics are |
| `blocked` | A harmonic is blocking now |
| `operate`, `restraint` | The two currents, as numbers |

| Property | Default | Meaning |
| --- | --- | --- |
| `u87p` | 0 | Pickup of the unrestrained trip. 0: off |
| `second_ratio`, `fourth_ratio` | 0.15 | Part of the operate current from which this harmonic counts as inrush. 0: not used |
| `fifth_ratio` | 0.35 | The same for overexcitation. The fifth harmonic always blocks |
| `harmonics` | `Block` | What the second and fourth do. `Block`: one above its ratio blocks the trip. `Restrain`: both raise the threshold, by their size divided by their ratio |
| `restraint_mode` | `Sum` | Restraint current: `Sum` of the sizes, `Half sum`, `Average`, or the `Largest` one |
| `slope_from` | `Pickup` | `Pickup`: the slope starts at `o87p`, as in the formula above. `Zero`: it starts at 0, and `o87p` is a floor, as in many transformer relays |

Give the harmonics the same compensation as the currents, and use one element for each phase. A phase
without inrush can still trip if its harmonics are small, so connect `blocked` of the others to `block`
if you want them to hold each other back.

```json
{ "name": "D1", "type": "DIFF_87", "input_count": 3, "o87p": 0.3, "slp1": 0.25, "irs1": 1.5, "slp2": 0.6 }
```
```
[0000]  DIFF_87        BLK[0]       fn:0x09      -> 3->1 [%C[0] %C[1] %C[2] | T_B[0]]
```

### `PHASE_COMP` (variable-arity block, 3-in/3-out, ANSI 87T)
Transformer differential **phase compensation** (aliases `TRANSFORM_33`, `TCOMP`).
This is *not* a diff element — it is a transform that aligns the winding currents
before they are summed by a downstream `DIFF_87`. It takes **three complex phasors**
(one per phase/terminal) and applies the **SEL delta/wye compensation matrix
`M(k)`** (k = 1..12) to produce three compensated phasors:

```
I'_x = s * sum_j M(k)[x][j] * I_j      s = 1/sqrt(3) for odd k, 1/3 for even k
```

The matrices are the standard wye/delta transformer winding compensation table
(e.g. k=1: `[1,-1,0; 0,1,-1; -1,0,1]`), so with a balanced through-load the
compensated phasors cancel to ~0 (operate = 0). `comp` selects the SEL
compensation matrix index k.

- Inputs: `a`, `b`, `c` (phase phasors). Outputs: `a'`, `b'`, `c'`.
- Property: `compensation` (1-12, default 6). Baked into the `.lebin` state
  image as `le_comp33_state_t`.

```json
{ "name": "T1", "type": "PHASE_COMP", "compensation": 6 }
```
```
[0000]  PHASE_COMP     BLK[0]       fn:0x0E      -> 3->3 [%C[0] %C[1] %C[2] | %C[0] %C[1] %C[2]]
```

### `DISTANCE_21`
One distance zone for a line with three phases (**ANSI 21**). It measures all six fault loops at once:
three phases to ground (`ag`, `bg`, `cg`) and three between phases (`ab`, `bc`, `ca`). Each loop can use
a mho circle, a quadrilateral, or both. Use one element for each zone. Impedances are in ohms on the
secondary side, as the relay sees them.

| Input | If not connected | Meaning |
| --- | --- | --- |
| `va`, `vb`, `vc` | 0 | Phase voltages, as phasors |
| `ia`, `ib`, `ic` | 0 | Phase currents, as phasors. Positive into the line |
| `enable` | on | Off: no loop trips |
| `block` | off | On: no loop trips. For example from loss of potential or a power swing |
| `phase_permit` | on | Off: the three loops between phases don't trip |
| `ground_permit` | on | Off: the three loops to ground don't trip. For example from fault-type selection |

| Output | Meaning |
| --- | --- |
| `trip`, also `out` | Any loop is inside the zone |
| `phase` | A loop between phases is inside |
| `ground` | A loop to ground is inside |
| `ag`, `bg`, `cg`, `ab`, `bc`, `ca` | That loop is inside |
| `polarized` | The voltage memory is ready. Without it no loop trips |

| Property | Default | Meaning |
| --- | --- | --- |
| `reach_phase`, `reach_ground` | 6.24 | Reach along the line angle, in ohms |
| `line_angle` | 84 | Angle of the line's positive-sequence impedance, 5 to 90 degrees |
| `k0`, `k0_angle` | 0.726, -3.69 | Zero-sequence compensation, (Z0 - Z1) / (3 Z1), for the loops to ground |
| `shape_phase`, `shape_ground` | `Mho` | `Mho`, `Quadrilateral`, `Both` (either trips), or `Off` |
| `resistance_phase`, `resistance_ground` | 6.24, 12.48 | Half-width of the quadrilateral, in ohms of resistance |
| `direction` | `Forward` | `Reverse` turns the zone around, so that it looks behind the relay |
| `tilt` | -3 | Turns the top of the quadrilateral, -45 to 45 degrees. Negative tilts it down, so that the zone doesn't overreach when load flows out |
| `quad_polarizing` | `Negative sequence` | Current that sets the top of a ground quadrilateral: `Negative sequence` or `Zero sequence` |
| `min_current_phase`, `min_current_ground` | 0.5 | A loop needs at least this much current. A ground loop needs it in its phase and in the residual current |
| `min_voltage` | 1 | Below this, the positive-sequence voltage is too small to use, and the memory fades |
| `memory_time` | 0.25 | Time constant of the voltage memory, in seconds |

**Polarizing.** Every loop compares its voltage with a voltage from memory: the positive-sequence voltage
from before the fault. So a fault right at the relay, which leaves no voltage, still trips if it is in front
and doesn't if it is behind. The memory learns how far the phasors turn each scan, so phasors that turn
(because they are not synchronized to a reference) work too. Don't synchronize the phasors to a voltage that
disappears in a fault.

**Mho.** A loop trips if its impedance is inside a circle through the origin whose diameter is the reach,
polarized by the memory. The circle grows backwards with the source impedance, so faults with some
resistance still trip, and it never trips for faults behind.

**Quadrilateral.** The top is a line at the reach, tilted by the angle of the polarizing current and `tilt`.
The sides are lines parallel to the line angle, `resistance` ohms to the left and the right. The bottom is
the directional line through the origin, from the memory.

```json
{ "name": "Z1", "type": "DISTANCE_21", "reach_phase": 1.56, "reach_ground": 1.56, "line_angle": 84,
  "k0": 0.73, "k0_angle": -3.7, "shape_ground": "Both" }
```
```
[0000]  DISTANCE_21    fn:0x1D   BLK[0]       -            -> 10->10 [%C[0] %C[1] %C[2] %C[3] %C[4] %C[5] TRUE FALSE TRUE TRUE | %B[1] %B[2] %B[3] %B[4] %B[5] %B[6] %B[7] %B[8] %B[9] %B[10]]
```

The outputs trip at once: add the zone's time with a `TON`, and the scheme logic (POTT, DCB) with gates.

### `FAULT_TYPE`
Fault-type selection. From the three currents of a line, it tells which phases a fault involves, and so
which loops of a distance element may trip, and whether a single-pole trip is right. Load is balanced,
so the negative-sequence current I2 and the zero-sequence current I0 come only from the fault.

| Input | If not connected | Meaning |
| --- | --- | --- |
| `ia`, `ib`, `ic` | 0 | Phase currents, as phasors |
| `enable` | on | Off: no type, and every loop may trip |

| Output | Meaning |
| --- | --- |
| `type`, also `out` | 0 none, 1 AG, 2 BG, 3 CG, 4 AB, 5 BC, 6 CA, 7 ABG, 8 BCG, 9 CAG, 10 ABC |
| `a`, `b`, `c` | The phase is in the fault |
| `ground` | The fault involves the ground |
| `single` | One phase to ground: a single-pole trip is right |
| `ag`, `bg`, `cg`, `ab`, `bc`, `ca` | This loop of a distance element may trip. Connect them to the loops of `DISTANCE_21` with `AND` gates |

| Property | Default | Meaning |
| --- | --- | --- |
| `min_current` | 0.5 | `3 I0` and `3 I2` must reach this |
| `a0` | 0.1 | `I0` must be at least this part of `I1` for a fault to ground |
| `a2` | 0.1 | `I2` must be at least this part of `I1` for an unbalanced fault |
| `three_phase_current` | 0 | Balanced currents, and one above this: `type` 10, a fault on all three. 0: not reported |

**How it decides.**
- *With ground and unbalance:* the angle of I2 (of phase A) against I0 is near 0° for A, -120° for B,
  and +120° for C, each in a sector of 120°. A fault of one phase to ground and a fault of the two other
  phases to ground share a sector. If the phase of the sector has the largest current, it is one phase to
  ground (`AG`). Otherwise, it is the two others to ground (`BCG`), and only their loop between phases may
  trip.
- *Unbalance without ground:* the pair of phases with the largest loop current.
- *Balanced:* only the loops between phases may trip.

Through a large fault resistance, little current returns by the ground, so a fault of two phases to
ground can be reported as a fault between them. The same loop may trip.

```json
{ "name": "FT", "type": "FAULT_TYPE", "min_current": 0.5, "three_phase_current": 20 }
```
```
[0000]  FAULT_TYPE     fn:0x1E   BLK[0]       -            -> 4->12 [%C[0] %C[1] %C[2] TRUE | %N[1] %B[0] %B[1] %B[2] %B[3] %B[4] %B[5] %B[6] %B[7] %B[8] %B[9] %B[10]]
```

### `DIST_21` - Mho distance relay with prefault-voltage memory
Mho-circle distance relay (ANSI 21). Takes two **complex phasor** inputs
(voltage `v`, current `i`) plus a boolean `offset_on`, and trips when the
measured apparent impedance `Z = V / I` lies inside the mho circle (center at
`reach/2` on the line angle, radius `reach/2`; an *offset-mho* circle is used
when `offset_on` is true, shifting the center by the offset phasor).

- Inputs: `v` (complex phasor), `i` (complex phasor), `offset_on` (boolean,
  applies the mho-offset circle shift). Output: single boolean trip.
- Properties:
  - `reach` — zone reach (ohms)
  - `line_angle` — line/impedance angle (degrees)
  - `offset` — offset magnitude (ohms); `offset_angle` — offset phasor angle (degrees)
  - `prefault_v_threshold` — if live `|V|` falls below this, treat as a fault
  - `prefault_v_duration` — how long (ms) to keep using the remembered
    pre-fault voltage phasor after the measured voltage is depressed

When the live voltage collapses below `prefault_v_threshold`, the relay
substitutes the last known-good `V` phasor for `prefault_v_duration` ms, so the
apparent impedance stays accurate during a fault (SEL-style voltage memory).

```json
{ "name": "D21", "type": "DIST_21", "reach": 10, "line_angle": 75,
  "offset": 0, "offset_angle": 75,
  "prefault_v_threshold": 0.5, "prefault_v_duration": 80 }
```
```
[0000]  DIST_21        BLK[0]       fn:0x0A      -> 3->1 [%C[0] %C[1] %B[2] | T_B[0]]
```

---

## Serial bus

### `I2C` / `SPI`
Poll/transact with I2C/SPI peripherals. State is an `le_i2c/spi_device_state_t`.
Each element is one device. A rising edge at `in`, or the period `poll_rate_ms`, starts a
transfer, and `out` is on if the last one worked.

- Properties of `I2C`: `addr` (0 to 127), `poll_rate_ms`, `poll_tx_len`, `poll_rx_len`, `data_dest_addr`.
- Properties of `SPI`: `cs_pin`, `poll_rate_ms`, `poll_len`, `data_dest_addr`.
- `data_dest_addr` is the name of a `FLOATREGISTER` or `BOOLREGISTER` that gets the
  received data. Without it, the data isn't stored. The register can't have a net at its input.
- If the board profile has `i2c_devices` or `spi_devices` under `features`, a circuit can't
  have more of these elements. With 0, the board has no such bus.

```json
{ "name": "TEMP", "type": "FLOATREGISTER" },
{ "name": "SENSOR", "type": "I2C", "addr": 72, "poll_rate_ms": 100, "poll_rx_len": 2, "data_dest_addr": "TEMP" }
```

```
[0000]  I2C            FALSE        -            -> T_B[0]
[0000]  SPI            FALSE        -            -> T_B[0]
```

---

## DSP & filters

Every DSP filter is a stateful block (state baked into the state image) emitting one
instruction; `modifier` carries the per-kind instance index.

> **Baked-in tuning.** Every DSP filter's properties below are written into the
> `.lebin` state image (see (see
> [How element properties reach the runtime](#how-element-properties-reach-the-runtime)).
> Unspecified properties use factory defaults — no host/BSP code needed.

| Element | Opcode | Key properties |
| :--- | :--- | :--- |
| `LPF` | `LPF_1P` | `alpha` |
| `BIQUAD` | `BIQUAD_IIR` | `b0 b1 b2 a1 a2` |
| `MOVING_AVG` | `MOVING_AVG` | `window_size` |
| `RATE_LIMITER` | `RATE_LIMITER` | `rising_rate`, `falling_rate` |
| `DEADBAND` | `DEADBAND` | `threshold`, `center` |
| `WASHOUT` | `WASHOUT` | `alpha` |
| `PEAK_DETECTOR` | `PEAK_DETECTOR` | `decay_rate` |
| `RMS` | `RMS` | `window_size` |
| `MEDIAN` | `MEDIAN` | `window_size` |
| `DERIVATIVE` | `DERIVATIVE` | `alpha`, `gain` |
| `ZERO_CROSSING` | `ZERO_CROSSING` | `hysteresis` |
| `LUT_1D` | `LUT_1D` | `x`[], `y`[] breakpoints |
| `TOTALIZER` | `TOTALIZER` | `time_base_sec`, `scale_factor`, `max_limit` |
| `MIN_MAX_HOLD` | `MIN_MAX_HOLD` | `mode` |

Example disassembly:

```
[0000]  LPF_1P         0.0f         0.0f         -> T_F[0]
[0000]  BIQUAD_IIR     0.0f         0.0f         -> T_F[0]
[0000]  WASHOUT        0.0f         0.0f         -> T_F[0]
[0000]  MEDIAN         0.0f         0.0f         -> T_F[0]
[0000]  ZERO_CROSSING  0.0f         -            -> T_F[0]
[0000]  LUT_1D         0.0f         0.0f         -> T_F[0]
[0000]  TOTALIZER      0.0f         -            -> T_F[0]
```

---

## Tags & board extensibility

### `TAG`
A named send/receive pair. Both have the type `TAG` and share a `tag_name`,
and `direction` is `send` or `receive`; the
compiler resolves the receiver to the sender's source address at compile time,
so a full tag flow lowers to a single `MOVE`.

```json
{ "name": "TS1", "type": "TAG", "direction": "send", "tag_name": "T1" },
{ "name": "TR1", "type": "TAG", "direction": "receive", "tag_name": "T1" }
```
```
[0000]  MOVE           %DIN[0]       -            -> %DOUT[0]
```

### `CUSTOM` (variable-arity block)
A board-defined custom node. Emitted as a **block** that the runtime dispatches to the
HAL `ext_call`.

- Properties: `function_id` (required, counts from 0), `output_type` (`bool` | `float` | `int`).

```json
{ "name": "X1", "type": "CUSTOM", "function_id": 1, "output_type": "bool" }
```
```
[0000]  BLOCK          BLK[0]       custom 1     -> 0->1 [- | T_B[0]]
```

### `HDL_BLOCK` (compile-time synthesized HDL algorithm)
A high-level algorithmic block written in LogicElements HDL (Hardware Description Language). The compiler lowers `HDL_BLOCK` elements at compile time into cycle-bounded primitive hardware elements (`MUX`, `CLAMP`, logic gates, arithmetic units, and state registers) and synthesized nets. It incurs **zero VM opcode overhead** and maintains strict time predictability.

Signals inside an HDL block follow hardware description semantics:
- Combinational nets: declared with `wire` (or inferred if undeclared/no modifier). Evaluated combinatorially ($t=0$).
- Clocked registers: declared with `reg <type> <name> = <init>;`. Synthesizes clocked flip-flops with unit delay ($z^{-1}$) and non-blocking assignment semantics, enabling single-cycle edge detectors and multi-stage shift registers without race conditions or rippling.
- Initial register values: populated at boot time directly into runtime memory via the `'RIMG'` container chunk.

- **Inputs**: Heterogeneous named input ports declared in the element JSON.
- **Outputs**: Heterogeneous named output ports declared in the element JSON.
- **Properties**:
  - `code` (string): Textual algorithm in HDL syntax.

#### JSON schema example

```json
{
  "name": "HDL1",
  "type": "HDL_BLOCK",
  "code": "if (in_val > 10.0) { out_val = in_val * 0.5; } else { out_val = 0.0; }",
  "inputs": [
    { "name": "in_val", "type": "float" }
  ],
  "outputs": [
    { "name": "out_val", "type": "float" }
  ]
}
```

For the complete formal grammar (EBNF), type system, `reg` vs `wire` semantics, shift register/edge detector synthesis patterns, and lowering rules, see the dedicated [HDL Block Guide](HDL_BLOCK_GUIDE.md) and [Compiler Guide](COMPILER_GUIDE.md#structured-hdl-blocks-hdl_block-synthesis-pass).
