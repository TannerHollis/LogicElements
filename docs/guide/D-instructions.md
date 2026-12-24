# Instructions and status codes

This appendix lists the instructions of the virtual machine, the block functions, and the status codes. [Chapter 6](06-compiler.md#instruction) shows how the eight bytes of an instruction are built.

<a id="modifier"></a>

## The modifier

The second byte of an instruction depends on its kind:

- For logic, bit 0 inverts the first input, and bit 1 the second one. The disassembler shows `~A` and `~B`.
- For timers, filters, and other elements with a state, it's the number of the element within its kind. The disassembler shows `#0`.
- For a block call, it's the number of the function. The disassembler shows `fn:0x01`.

## Instructions

The tables call the two inputs `a` and `b`, and the output `out`. Codes that aren't listed are reserved, and stop the scan with status -7.

### Logic

| Code | Name | What it does |
| --- | --- | --- |
| `0x00` | `NOP` | Nothing |
| `0x01` | `MOVE` | Copies a bit |
| `0x02` | `NOT` | The opposite |
| `0x03` | `AND` | Both |
| `0x04` | `OR` | At least one |
| `0x05` | `XOR` | Exactly one |
| `0x06` | `NAND` | Not both |
| `0x07` | `NOR` | None |
| `0x08` | `MUX` | Selects one of two. The compiler uses the block function instead. |
| `0x09` | `WORD_AND` | AND of 32 bits |
| `0x0A` | `WORD_OR` | OR of 32 bits |
| `0x0B` | `WORD_XOR` | XOR of 32 bits |
| `0x0C` | `WORD_NOT` | Opposite of 32 bits |

### Integers

| Code | Name | What it does |
| --- | --- | --- |
| `0x18` | `MOVE_I` | Copies an integer |
| `0x19` | `ADD_I` | a + b |
| `0x1A` | `SUB_I` | a - b |
| `0x1B` | `MUL_I` | a * b |
| `0x1C` | `DIV_I` | a / b, or 0 if b is 0 |
| `0x1D` | `NEG_I` | -a |
| `0x1E` | `LOAD_I` | Loads a number from the instruction |

### Edges and latches

| Code | Name | What it does |
| --- | --- | --- |
| `0x20` | `RTRIG` | Pulse when the input turns on |
| `0x21` | `FTRIG` | Pulse when the input turns off |
| `0x22` | `SR` | Latch, set wins |
| `0x23` | `RS` | Latch, reset wins |

### Timers and counters

| Code | Name | What it does |
| --- | --- | --- |
| `0x30` | `TON` | On-delay timer |
| `0x31` | `TOF` | Off-delay timer |
| `0x32` | `TP` | Pulse timer |
| `0x33` | `CTU` | Counts up |
| `0x34` | `CTD` | Counts down |
| `0x35` | `CTUD` | Counts in both directions |
| `0x36` | `COUNTER_CV` | Reads the count |
| `0x37` | `COUNTER_QD` | Reads whether a counter is down to 0 |
| `0x38` | `TIMER_ET` | Reads the elapsed time |

### Floating-point and complex numbers

| Code | Name | What it does |
| --- | --- | --- |
| `0x40` | `MOVE_F` | Copies a number |
| `0x41` | `ADD_F` | a + b |
| `0x42` | `SUB_F` | a - b |
| `0x43` | `MUL_F` | a * b |
| `0x44` | `DIV_F` | a / b |
| `0x45` | `NEG_F` | -a |
| `0x46` | `ABS_F` | Size of a |
| `0x47` | `MIN_F` | The smaller one |
| `0x48` | `MAX_F` | The larger one |
| `0x49` | `CLAMP_F` | Keeps a within limits. The compiler uses the block function instead. |
| `0x4A` | `SCALE_F` | Maps one range to another |
| `0x4B` | `CADD_F` | a + b, complex |
| `0x4C` | `CSUB_F` | a - b, complex |
| `0x4D` | `CMUL_F` | a * b, complex |
| `0x4E` | `CDIV_F` | a / b, complex |
| `0x4F` | `MOVE_C` | Copies a complex number |
| `0x50` | `FMA_F` | out + a * b |
| `0x51` | `FMS_F` | out - a * b |
| `0x52` | `LOAD_F` | Loads a number from the instruction |
| `0x53` | `SQRT_F` | Square root |
| `0x54` | `SIN_F` | Sine |
| `0x55` | `COS_F` | Cosine |
| `0x56` | `TAN_F` | Tangent |
| `0x57` | `ASIN_F` | Inverse sine |
| `0x58` | `ACOS_F` | Inverse cosine |
| `0x59` | `ATAN_F` | Inverse tangent |
| `0x5A` | `ATAN2_F` | Angle of the point with y = a and x = b |
| `0x5B` | `EXP_F` | Exponential function |
| `0x5C` | `LOG_F` | Natural logarithm |
| `0x5D` | `LOG10_F` | Logarithm to base 10 |
| `0x5E` | `POW_F` | a to the power of b |

### Comparison

| Code | Name | What it does |
| --- | --- | --- |
| `0x60` | `CMP_GT` | a > b |
| `0x61` | `CMP_LT` | a < b |
| `0x62` | `CMP_GE` | a >= b |
| `0x63` | `CMP_LE` | a <= b |
| `0x64` | `CMP_EQ` | a = b, with a small tolerance |
| `0x65` | `CMP_NE` | a and b differ |

### Control, buses, and calls

| Code | Name | What it does |
| --- | --- | --- |
| `0x70` | `PID` | Controller |
| `0x72` | `SYM_COMP` | Size of the positive sequence of three `PHASOR_1P` in a row. The compiler uses the block function `0x15`. |
| `0x73` | `DIST_21` | Not used. The relay is a block function. |
| `0x74` | `I2C` | Transfer on an I2C bus |
| `0x75` | `SPI` | Transfer on an SPI bus |
| `0x80` | `EXT_CALL` | Calls a function of the port |

### Filters

| Code | Name | What it does |
| --- | --- | --- |
| `0x90` | `LPF_1P` | Low-pass filter |
| `0x91` | `BIQUAD_IIR` | Filter of second order |
| `0x92` | `MOVING_AVG` | Average |
| `0x93` | `RATE_LIMITER` | Limits the slope |
| `0x94` | `DEADBAND` | Ignores small changes |
| `0x95` | `WASHOUT` | High-pass filter |
| `0x96` | `PEAK_DETECTOR` | Follows peaks |
| `0x97` | `RMS` | Effective value |
| `0x98` | `MEDIAN` | Middle value |
| `0x99` | `DERIVATIVE` | Rate of change |
| `0x9A` | `ZERO_CROSSING` | Frequency from changes of sign |
| `0x9B` | `LUT_1D` | Curve given by points |
| `0x9C` | `TOTALIZER` | Adds up a rate |
| `0x9D` | `MIN_MAX_HOLD` | Keeps the extreme |

### Blocks

| Code | Name | What it does |
| --- | --- | --- |
| `0xA0` | `BLOCK` | Calls a block function |
| `0xFF` | `END` | Marks the end |

<a id="functions"></a>

## Block functions

A block call can have many inputs and outputs. The following functions are built in. Your own functions are the [custom nodes](16-custom-nodes.md). In the program, `0x80` is added to their numbers, so that they never meet the built-in ones.

| Number | Function | Inputs | Outputs |
| --- | --- | --- | --- |
| `0x01` | `MUX`, bits | Select, in0, in1 | Bit |
| `0x02` | `RECT2POLAR` | Real, imaginary | Size, angle |
| `0x03` | `POLAR2RECT` | Size, angle | Real, imaginary |
| `0x04` | `PHASOR_SHIFT` | Real, imaginary, angle | Real, imaginary |
| `0x05` | `COMPLEX2POLAR` | Complex | Size, angle |
| `0x06` | `COMPLEX2RECT` | Complex | Real, imaginary |
| `0x07` | `RECT2COMPLEX` | Real, imaginary | Complex |
| `0x08` | `POLAR2COMPLEX` | Size, angle | Complex |
| `0x09` | Complex product | Two complex | Complex |
| `0x0A` | `CLAMP` | Value, minimum, maximum | Number |
| `0x0B` | `PHASOR_1P` | Sample, reference, frequency | Complex |
| `0x0C` | `DIFF_87` | 2 to 30 complex | Bit |
| `0x0D` | `DIST_21` | Voltage, current, offset on | Bit |
| `0x0E` | `PHASE_COMP` | Three complex | Three complex |
| `0x0F` | `OVERCURRENT_51` | Current, enable | Bit |
| `0x10` | `PHASOR_3P` | Three samples, reference, frequency | Three complex |
| `0x11` | `FREQ_EST` | Sample | Frequency, valid |
| `0x12`, `0x13`, `0x14` | `MUX` for numbers, integers, and complex numbers | Select, in0, in1 | The selected one |
| `0x15` | `SYM_COMP` | Three complex | Zero, positive, and negative sequence, complex |
| `0x16` | `DIRECTIONAL_67` | Voltage, current, enable, restraint | Forward, reverse, measured |
| `0x17` | `RECLOSE_79` | Start, closed, enable, block, pause, permit, advance, reset, open time | Close, ready, cycle, lockout, success, shot, state, reason, time left |
| `0x18`, `0x19` | `PHASOR_1P` and `PHASOR_3P` for a harmonic | As `0x0B` and `0x10` | As `0x0B` and `0x10` |
| `0x1A` | `OVERCURRENT_51` with its pickup | Current, enable | Trip, pickup |
| `0x1B` | `DIFF_87` with harmonics | 2 to 30 complex, second, fourth, fifth, enable, block | Trip, restrained, unrestrained, blocked, operate, restraint |
| `0x1C` | `BREAKER_FAILURE_50BF` | Start, three currents, closed, enable, reset | Trip, retrip, timing, flowing, time left |
| `0x1D` | `DISTANCE_21` | Three voltages, three currents, enable, block, phase permit, ground permit | Trip, phase, ground, the six loops, polarized |
| `0x1E` | `FAULT_TYPE` | Three currents, enable | Type, the three phases, ground, single, the six loops |

<a id="status"></a>

## Status codes

Most functions of the runtime return one of the following codes. The names are in `le_types.h`.

| Status | Name | What it means, and what to do |
| ---: | --- | --- |
| 0 | `LE_OK` | All is well |
| -1 | `LE_ERR_NULL_PTR` | A function got no pointer. Check your firmware. |
| -2 | `LE_ERR_INVALID_MAGIC` | Not a program file, or an empty slot |
| -3 | `LE_ERR_INVALID_VERSION` | The compiler and the firmware have different versions |
| -4 | `LE_ERR_CRC_MISMATCH` | The file is damaged. Upload it again. |
| -5 | `LE_ERR_CAPACITY` | The program is too large for this board. Compile with its profile. |
| -6 | `LE_ERR_OUT_OF_BOUNDS` | An address doesn't exist. |
| -7 | `LE_ERR_UNKNOWN_OPCODE` | The firmware was built without this instruction, for example without protection |
| -8 | `LE_ERR_NOT_FOUND` | No such alias |
| -9 | `LE_ERR_SCAN_JITTER` | A scan came at the [wrong time](10-timing.md#late) |
| -10 | `LE_ERR_TIMING_BUDGET` | The scan is estimated to take [longer than the period](10-timing.md#budget) |
| -11 | `LE_ERR_SCAN_OVERFLOW` | A scan was measured to take longer than the period |
| -12 | `LE_ERR_ACTIVE_SLOT` | The slot is in use. Upload to another one. |
| -13 | `LE_ERR_STORAGE` | Flash memory failed. Check the port. |
| -14 | `LE_ERR_INVALID_HEADER` | The file lacks a required part |
| -15 | `LE_ERR_SIGNATURE_MISSING` | The firmware has a key, and the program isn't [signed](09-program-file.md#sign) |
| -16 | `LE_ERR_SIGNATURE_INVALID` | The program was signed with another key, or changed |
| -17 | `LE_ERR_NOT_RUNNING` | An output can't be [pulsed](08-scan-cycle.md#pulse) while the program is stopped |
