# LogicElements HDL Block Guide

This guide describes the **Hardware Description Language (HDL) Block** frontend in LogicElements. An HDL Block (`"HDL_BLOCK"`) allows developers to write algorithmic and sequential control logic using high-level hardware description syntax.

The compiler lowers HDL blocks at compile time into cycle-bounded primitive hardware elements (multiplexers, arithmetic units, logic gates, and registers) and synthesized nets. An HDL block executes with **zero runtime virtual machine interpreter overhead** and strictly bounded, cycle-accurate timing.

---

## Table of Contents

- [Architectural Philosophy](#architectural-philosophy)
- [JSON Element Specification](#json-element-specification)
- [The Dual-Class Variable System: `wire` vs. `reg`](#the-dual-class-variable-system-wire-vs-reg)
  - [`wire` (Combinational Nets, Default)](#wire-combinational-nets-default)
  - [`reg` (Synchronous Clocked Flip-Flops)](#reg-synchronous-clocked-flip-flops)
  - [Non-Blocking Assignment and Unit Delay ($z^{-1}$)](#non-blocking-assignment-and-unit-delay-z-1)
  - [Boot Image Integration (`RIMG`)](#boot-image-integration-rimg)
- [Data Types and Operations](#data-types-and-operations)
  - [Core Types](#core-types)
  - [Operators](#operators)
  - [Built-In Mathematical Functions](#built-in-mathematical-functions)
- [Hardware Control Flow](#hardware-control-flow)
  - [Conditionals and Multiplexer Synthesis](#conditionals-and-multiplexer-synthesis)
  - [Inferred Latch Diagnostics](#inferred-latch-diagnostics)
  - [Compile-Time Static Loop Unrolling](#compile-time-static-loop-unrolling)
  - [User-Defined Inlined Functions](#user-defined-inlined-functions)
- [Formal Language Grammar (EBNF)](#formal-language-grammar-ebnf)
- [Extensive Design Patterns and Examples](#extensive-design-patterns-and-examples)
  - [1. Single-Scan Rising and Falling Edge Detectors](#1-single-scan-rising-and-falling-edge-detectors)
  - [2. Multi-Stage Shift Register (FIFO Delay Line)](#2-multi-stage-shift-register-fifo-delay-line)
  - [3. Stateful Accumulator and Integrator with Boot Value](#3-stateful-accumulator-and-integrator-with-boot-value)
  - [4. Four-Tap Finite Impulse Response (FIR) Filter](#4-four-tap-finite-impulse-response-fir-filter)
  - [5. Hysteresis Controller (Schmitt Trigger)](#5-hysteresis-controller-schmitt-trigger)
  - [6. Modulo Counter and Frequency Divider with Reset](#6-modulo-counter-and-frequency-divider-with-reset)
  - [7. Complex Phasor Rotation and Power Calculation](#7-complex-phasor-rotation-and-power-calculation)
  - [8. Slew Rate Limiter (Rate of Change Clamp)](#8-slew-rate-limiter-rate-of-change-clamp)
- [Disassembly and Bytecode Compilation](#disassembly-and-bytecode-compilation)

---

## Architectural Philosophy

In real-time industrial automation, power system protection, and embedded control, execution occurs within a deterministic cyclic executive (typically $10\,\text{ms} - 50\,\text{ms}$ per scan). Traditional procedural scripting interpreters (such as Python or embedded Lua) introduce unbounded execution loops, memory heap allocations, pointer indirection, and unpredictable garbage collection pauses.

LogicElements treats text algorithms as **synthesizable hardware schematics**:

```mermaid
flowchart TD
    JSON["Circuit JSON (HDL_BLOCK element)"] --> Lexer["Lexer (Tokenizer)"]
    Lexer --> Parser["Recursive-Descent Parser"]
    Parser --> AST["Abstract Syntax Tree (AST)"]
    AST --> Lowering["LoweringContext (Type Checker & Synthesizer)"]
    Lowering --> Synthesized["Primitive Elements (MUX, Gates, Registers) & Nets"]
    Synthesized --> Optimizer["Compiler Optimizer (DCE, CSE, Const Folding, Inversion)"]
    Optimizer --> CodeGen["Bytecode CodeGen (.lebin)"]
```

1. **Pure Synthesis**: The compiler parses the textual HDL description and emits equivalent primitive elements (`ADD_F`, `SUB_F`, `MUL_F`, `DIV_F`, `AND`, `OR`, `XOR`, `MUX_F`, `FLOATREGISTER`, `INTREGISTER`, `BOOLREGISTER`, etc.).
2. **Zero Runtime Overhead**: No interpreter loops or bytecode dispatch routines exist for the HDL block itself. Once lowered, the synthesized elements are optimized, scheduled, and executed as native virtual machine instructions.
3. **Bounded Scan Time**: Loops must have statically determinable constant bounds and are completely unrolled at compile time. Dynamic jumps and recursion are disallowed.

---

## JSON Element Specification

An HDL block is declared in a circuit's `"elements"` array using the `"type": "HDL_BLOCK"`. Its interface specifies named input and output ports:

```json
{
  "name": "FILTER1",
  "type": "HDL_BLOCK",
  "inputs": [
    { "name": "sample_in", "type": "float" },
    { "name": "reset", "type": "bool" }
  ],
  "outputs": [
    { "name": "filtered_out", "type": "float" },
    { "name": "ready", "type": "bool" }
  ],
  "code": "reg float prev = 0.0f;\nfiltered_out = 0.8f * sample_in + 0.2f * prev;\nprev = filtered_out;\nready = true;"
}
```

### Properties
- `name` (string, required): Unique identifier for the element within the circuit.
- `type` (string, required): `"HDL_BLOCK"`.
- `inputs` (array of objects, optional): Input port descriptors with `"name"` and `"type"` (`"bool"`, `"int"`, `"float"`, `"complex"`, or array types like `"float[4]"`).
- `outputs` (array of objects, optional): Output port descriptors with `"name"` and `"type"`.
- `code` (string, required): Hardware description logic.

---

## The Dual-Class Variable System: `wire` vs. `reg`

LogicElements HDL follows a dual-class signal model directly analogous to Verilog:

| Characteristic | `wire` (Combinational Net) | `reg` (Synchronous Register) |
| :--- | :--- | :--- |
| **Declaration Keyword** | `wire` (or omitted, default) | `reg` |
| **Temporal Delay** | Zero delay ($t=0$) | Unit scan delay ($z^{-1}$) |
| **Hardware Element** | Intermediate net / math gate | Clocked D flip-flop (`REGISTER`) |
| **Memory Persistence** | Combinational (ephemeral) | Stored in Process Image RAM |
| **Read Value ($Q$)** | Immediate combinational result | Value sampled at clock tick (start of scan) |
| **Write Value ($D$)** | Instantaneous propagation | Next state, committed after all readers of $Q$ finish |
| **Initial Boot Value** | Default zero | Initialized at boot via `'RIMG'` container chunk |

### `wire` (Combinational Nets, Default)

Any variable not declared `reg` is a combinational wire. Explicit declaration with `wire` is supported for clarity:

```c
// Both declarations are equivalent pure combinational wires:
wire float delta = sensor_a - sensor_b;
float magnitude = abs(delta);
```

Combinational wires propagate instantaneously. The compiler's topological sort arranges execution along dataflow dependencies regardless of the order in which statements appear in the source text.

### `reg` (Synchronous Clocked Flip-Flops)

Variables declared with the `reg` keyword represent clocked storage elements sampled at the scan cadence:

```c
reg float total = 0.0f;
reg bool prev_state = false;
reg int count = 0;
```

When an identifier is declared `reg`:
1. The compiler synthesizes a physical register element (`BOOLREGISTER`, `INTREGISTER`, `FLOATREGISTER`, or `COMPLEXREGISTER`).
2. Its storage is allocated in the process image register region (`%B`, `%N`, `%F`, `%C`).
3. It retains its value across successive scan cycles.

Put `retain` before `reg` to keep the value through a power cycle as well:

```c
retain reg bool lockout = false;
```

The register the compiler makes is then retentive (`"retentive": true`), as if you had ticked Retentive on
a register element: the board saves it and restores it at start-up. `retain` without `reg` is an error.

### Non-Blocking Assignment and Unit Delay ($z^{-1}$)

In real digital hardware, a register has two distinct pins:
- **Port $Q$ (Read)**: The stable value held by the flip-flop at the start of the current clock cycle.
- **Port $D$ (Write)**: The incoming next-state value computed by combinational logic during the cycle.

```
       +--------------------+
 D --->| Next State (Input) |
       |    D Flip-Flop     |---> Q (Current State, read at t=0)
CLK -->|  (Scan Cadence)    |
       +--------------------+
```

LogicElements implements **non-blocking assignment semantics** for all `reg` variables:
1. **Reads Observe $Q$**: Every expression inside the block that references a `reg` variable reads port $Q$ (the value held in RAM at the beginning of the scan).
2. **Assignments Drive $D$**: Assignments (`reg_var = expr;`) stage into port $D$.
3. **Hazard-Free Topological Ordering**: The compiler's topological sort enforces that the register update ($D \to \text{RAM}$) executes strictly **after** all downstream consumers reading $Q$ in the current scan have finished executing.

This eliminates write-after-read (WAR) hazards and makes pipeline ordering completely deterministic and order-independent:

```c
// Forward-written shift register works without single-cycle rippling:
reg float s0 = 0.0;
reg float s1 = 0.0;
reg float s2 = 0.0;

s0 = din;
s1 = s0; // s1 reads Q0 (old s0 from previous scan), NOT the new din!
s2 = s1; // s2 reads Q1 (old s1 from previous scan)!
dout = s2;
```

#### Emitted Disassembly for Non-Blocking Assignment

The topological scheduler detects that `%F[0]`, `%F[1]`, and `%F[2]` have both consumers (readers of $Q$) and producers (writers to $D$). It automatically schedules readers first and writes last, reversing the physical execution order:

```text
============================================================
 LOGICELEMENTS CONTAINER DISASSEMBLY (.lebin v13 Chunked)
============================================================
Instruction Count: 4
I/O Allocation:    AIN:1  AOUT:1  FLOAT:3 (%F[0]=s0, %F[1]=s1, %F[2]=s2)
-----------------------------------------------------------------------
INDEX   OPCODE         MOD       IN_A         IN_B         OUT         
-----------------------------------------------------------------------
[0000]  MOVE_F         0x00      %F[2]        -            -> %AOUT[0]    ; dout = s2 (Q2 read at t=0)
[0001]  MOVE_F         0x00      %F[1]        -            -> %F[2]       ; s2 <= s1 (Q1 committed to D2)
[0002]  MOVE_F         0x00      %F[0]        -            -> %F[1]       ; s1 <= s0 (Q0 committed to D1)
[0003]  MOVE_F         0x00      %AIN[0]      -            -> %F[0]       ; s0 <= din (din committed to D0)
============================================================
```

Notice that:
1. `dout` is loaded from `%F[2]` **before** `%F[2]` is overwritten.
2. `%F[2]` is loaded from `%F[1]` **before** `%F[1]` is overwritten.
3. `%F[1]` is loaded from `%F[0]` **before** `%F[0]` is overwritten.
4. `%F[0]` is finally updated from `%AIN[0]` at the very end of the scan.

The circuit delays the signal by exactly 3 scan periods with **zero auxiliary variables** and **zero runtime buffer copies**.

### Boot Image Integration (`RIMG`)

When a `reg` variable specifies an initial value (e.g. `reg float setpoint = 100.0f;`), the compiler does not emit runtime `LOAD_F` instructions into the scan loop. Instead, the initial value is compiled into an initial register image chunk (`LE_CHUNK_TAG_RIMG`, `'RIMG'`).

During container loading (`le_loader_load`), the runtime loader pre-populates the process image memory directly from the `'RIMG'` chunk before scan 0 executes. This provides:
- **Zero cycle overhead**: No instruction execution time spent initializing registers on each loop.
- **State retention**: Values accumulate and mutate naturally across subsequent scans without being reset.

---

## Data Types and Operations

### Core Types

| Type | Bit Width | Range / Format | Literal Examples |
| :--- | :--- | :--- | :--- |
| `bool` | 1 bit | `true` (`1`) or `false` (`0`) | `true`, `false` |
| `int` | 32 bits | $-2,147,483,648 \dots 2,147,483,647$ (Two's complement signed) | `0`, `42`, `-100`, `0x1F` |
| `float` | 32 bits | IEEE 754 single-precision floating point | `0.0`, `3.14159`, `-1.5f` |
| `complex` | 64 bits | Cartesian phasor pair (`.real`, `.imag` as 32-bit floats) | `rect2polar(...)`, `.real`, `.imag` |

### Operators

#### Arithmetic
- `+` (Addition, lowers to `ADD_F`, `ADD_I`, or `CADD_F`)
- `-` (Subtraction, lowers to `SUB_F`, `SUB_I`, or `CSUB_F`)
- `*` (Multiplication, lowers to `MUL_F`, `MUL_I`, or `CMUL_F`)
- `/` (Division, lowers to `DIV_F`, `DIV_I`, or `CDIV_F`). Two integers divide without a remainder, so `7 / 2` is 3. Constants with a variable of the circuit divide exactly: with 60 in `CAP` and 240 in `LINE`, `CAP / LINE` is 0.25. Declare an `int` first if you want whole numbers: `int n = CAP;`.
- `%` (Modulo, lowers to integer modulo or float remainder)

#### Bitwise (Integer and Boolean)
- `&` (Bitwise AND)
- `|` (Bitwise OR)
- `^` (Bitwise XOR)
- `~` (Bitwise NOT / inversion)
- `<<` (Arithmetic shift left)
- `>>` (Arithmetic shift right)

#### Logical
- `&&` (Logical AND, lowers to `AND`)
- `||` (Logical OR, lowers to `OR`)
- `!` (Logical NOT, lowers to `NOT`)

#### Relational and Comparison
- `==` (Equal, lowers to `CMP_EQ`)
- `!=` (Not equal, lowers to `CMP_NE`)
- `<` (Less than, lowers to `CMP_LT`)
- `<=` (Less than or equal, lowers to `CMP_LE`)
- `>` (Greater than, lowers to `CMP_GT`)
- `>=` (Greater than or equal, lowers to `CMP_GE`)

### Built-In Mathematical Functions

The compiler recognizes standard mathematical functions and lowers them directly into hardware blocks:

```c
float a = abs(diff);           // Absolute value (ABS_F)
float lo = min(v1, v2);        // Minimum (MIN_F)
float hi = max(v1, v2);        // Maximum (MAX_F)
float bounded = clamp(x, 0.0, 100.0); // Saturation clamp (CLAMP_F)
float r = sqrt(power);         // Square root (SQRT_F)
float s = sin(theta);          // Sine (SIN_F)
float c = cos(theta);          // Cosine (COS_F)
float t = tan(theta);          // Tangent (TAN_F)
float ang = atan2(y, x);       // Four-quadrant arc tangent (ATAN2_F)
```

Phasor and complex number construction and decompositions:
```c
// Construct complex phasors
complex v_phasor = complex(120.0, 0.0);                 // Cartesian: real, imag (RECT2COMPLEX)
complex i_phasor = polar2complex(10.0, 0.785398);       // Polar: magnitude, angle_rad (POLAR2COMPLEX)

// Cartesian component decomposition (lowers to COMPLEX2RECT)
float v_real = v_phasor.real;
float v_imag = v_phasor.imag;

// Polar component decomposition (lowers to COMPLEX2POLAR)
float i_mag = i_phasor.mag;                             // or abs(i_phasor)
float i_ang = i_phasor.angle;

// A number next to a complex value becomes a complex value without an imaginary part
complex i_ground = 3.0 * i0_phasor;
```

`+`, `-`, `*`, `/`, `==`, and `!=` work with complex values, and so does `abs`, which gives the size. The compiler refuses the other functions, `<`, `>`, `&&`, `||`, and a `bool` in place of a complex value.

---

## Hardware Control Flow

### Conditionals and Multiplexer Synthesis

Real-time embedded control prohibits non-deterministic instruction branch jumps or dynamic program counter skipping. In LogicElements HDL, branching constructs (`if/else` and ternary `? :`) synthesize **hardware multiplexers (`MUX` / `MUX_F`)**:

```c
if (en) {
    target = high_speed;
} else {
    target = low_speed;
}
```

Lowers to:
```
MUX_F(cond: en, in_true: high_speed, in_false: low_speed) -> target
```

Both branches are evaluated combinationally, and the condition signal routes the selected output.

### Inferred Latch Diagnostics

If a variable is assigned inside an `if` branch but omitted in the corresponding `else` branch (or lacks a prior assignment in the current scan), the prior cycle value must be retained. The synthesizer detects this as an **inferred latch condition**:

```c
if (sample_valid) {
    held_sample = raw_sample;
}
```

The compiler emits a diagnostic warning:
```
Warning: inferred latch for variable 'held_sample' (retains prior cycle value). Add explicit else branch or declare as 'reg' to suppress.
```

If state retention is intentional, declare the variable with `reg`:
```c
reg float held_sample = 0.0f;
if (sample_valid) {
    held_sample = raw_sample;
}
```

Declaring `reg` documents the architectural intent and suppresses the compiler diagnostic.

### Compile-Time Static Loop Unrolling

Loops must have compile-time determinable static bounds. The compiler completely unrolls `for` loops into parallel cascaded hardware stages:

```c
float sum = 0.0f;
for (int i = 0; i < 4; i++) {
    sum += taps[i];
}
```

Is unrolled during expansion into:
```
sum_0 = 0.0f + taps[0]
sum_1 = sum_0 + taps[1]
sum_2 = sum_1 + taps[2]
sum   = sum_2 + taps[3]
```

Dynamic loop exit conditions (`while`, `do-while`, non-constant loop bounds) are disallowed to preserve strict worst-case execution time (WCET) bounds.

### User-Defined Inlined Functions

Functions defined within an HDL block are inlined and expanded into subgraphs:

```c
float deadband(float val, float thresh) {
    if (abs(val) < thresh) return 0.0f;
    return val;
}

out_signal = deadband(in_raw, 0.05f);
```

---

## Formal Language Grammar (EBNF)

```ebnf
HDLBlock        ::= { FunctionDef | Statement }

FunctionDef     ::= Type Identifier '(' [ ParamList ] ')' Block
ParamList       ::= Param { ',' Param }
Param           ::= Type Identifier

Statement       ::= VarDecl
                  | Assignment
                  | IfStatement
                  | ForStatement
                  | ReturnStatement
                  | Block

VarDecl         ::= [ 'wire' | 'reg' ] [ Type ] Identifier [ '[' Integer ']' ] [ '=' Expression ] ';'
Assignment      ::= LValue AssignOp Expression ';'
AssignOp        ::= '=' | '+=' | '-=' | '*=' | '/=' | '&=' | '|=' | '^=' | '<<=' | '>>='
LValue          ::= Identifier [ '[' Expression ']' ] [ '.' Identifier ]

IfStatement     ::= 'if' '(' Expression ')' Statement [ 'else' Statement ]
ForStatement    ::= 'for' '(' ( VarDecl | Assignment ) Expression ';' Assignment ')' Statement
ReturnStatement ::= 'return' [ Expression ] ';'
Block           ::= '{' { Statement } '}'

Expression      ::= TernaryExpr
TernaryExpr     ::= LogicalOrExpr [ '?' Expression ':' Expression ]
LogicalOrExpr   ::= LogicalAndExpr { '||' LogicalAndExpr }
LogicalAndExpr  ::= BitwiseOrExpr { '&&' BitwiseOrExpr }
BitwiseOrExpr   ::= BitwiseXorExpr { '|' BitwiseXorExpr }
BitwiseXorExpr  ::= BitwiseAndExpr { '^' BitwiseAndExpr }
BitwiseAndExpr  ::= EqualityExpr { '&' EqualityExpr }
EqualityExpr    ::= RelationalExpr { ( '==' | '!=' ) RelationalExpr }
RelationalExpr  ::= ShiftExpr { ( '<' | '<=' | '>' | '>=' ) ShiftExpr }
ShiftExpr       ::= AdditiveExpr { ( '<<' | '>>' ) AdditiveExpr }
AdditiveExpr    ::= MultiplicativeExpr { ( '+' | '-' ) MultiplicativeExpr }
MultiplicativeExpr ::= UnaryExpr { ( '*' | '/' | '%' ) UnaryExpr }
UnaryExpr       ::= ( '+' | '-' | '!' | '~' ) UnaryExpr | PrimaryExpr

PrimaryExpr     ::= Identifier [ '(' [ ArgList ] ')' ]
                  | Identifier [ '[' Expression ']' ] [ '.' Identifier ]
                  | Literal
                  | '(' Expression ')'

ArgList         ::= Expression { ',' Expression }
Type            ::= 'bool' | 'int' | 'float' | 'complex'
Literal         ::= Integer | Float | 'true' | 'false'
```

---

## Extensive Design Patterns and Examples

### 1. Single-Scan Rising and Falling Edge Detectors

Generates a single scan-period pulse when a digital input transitions.

```c
reg bool prev_in = false;

// Rising edge: current input is true, prior input was false
pulse_rising = in_sig && !prev_in;

// Falling edge: current input is false, prior input was true
pulse_falling = !in_sig && prev_in;

// Update state for next scan
prev_in = in_sig;
```

Because `prev_in` is a `reg`, reading `!prev_in` evaluates using the state held at the start of the scan. Updating `prev_in = in_sig;` executes after the pulse logic, guaranteeing a clean 1-scan pulse.

#### Emitted Disassembly

When targeting a hardware rising edge detector connected to `%DIN[0]` and `%DOUT[0]`:

```text
============================================================
 LOGICELEMENTS CONTAINER DISASSEMBLY (.lebin v13 Chunked)
============================================================
Instruction Count:   2
I/O Allocation:      DIN:1  DOUT:1  BOOL:1 (%B[0] = prev_in)
-----------------------------------------------------------------------
INDEX   OPCODE         MOD       IN_A         IN_B         OUT         
-----------------------------------------------------------------------
[0000]  AND            ~B        %DIN[0]       %B[0]        -> %DOUT[0]     ; pulse = in_sig & ~prev_in
[0001]  MOVE           0x00      %DIN[0]       -            -> %B[0]       ; prev_in <= in_sig
============================================================
```

Notice that:
- The boolean NOT (`!prev_in`) is **folded directly into the `AND` gate** using the hardware input inverter modifier `~B`, consuming 0 instructions and 0 temporary registers.
- Direct destination coalescing links the result of the `AND` gate straight to the physical digital output `%DOUT[0]`.
- The register latch `MOVE` instruction updates `%B[0]` strictly after `%B[0]` was read by instruction `[0000]`.

---

### 2. Multi-Stage Shift Register (FIFO Delay Line)

Implements a 3-stage bucket-brigade delay line for integer samples.

```c
reg int s0 = 0;
reg int s1 = 0;
reg int s2 = 0;

// Non-blocking semantics allow natural forward writing
s0 = din;
s1 = s0;
s2 = s1;

dout = s2;
```

**Cycle-by-Cycle Execution Table:**

| Scan Cycle | `din` Input | `s0` (RAM) | `s1` (RAM) | `s2` (RAM) | `dout` Output |
| :---: | :---: | :---: | :---: | :---: | :---: |
| **Boot ($t=0$)** | - | 0 | 0 | 0 | 0 |
| **Cycle 1** | 10 | 10 | 0 | 0 | 0 |
| **Cycle 2** | 20 | 20 | 10 | 0 | 0 |
| **Cycle 3** | 30 | 30 | 20 | 10 | 0 |
| **Cycle 4** | 40 | 40 | 30 | 20 | **10** (delay 3) |
| **Cycle 5** | 50 | 50 | 40 | 30 | **20** |

---

### 3. Stateful Accumulator and Integrator with Boot Value

Maintains a running sum with a pre-configured initial value pre-loaded via `'RIMG'`.

```c
reg float accumulator = 100.0f;

wire float next_sum = accumulator + delta_in;
if (reset) {
    accumulator = 0.0f;
    accum_out = 0.0f;
} else {
    accumulator = next_sum;
    accum_out = next_sum;
}
```

On boot, `accumulator` is populated with `100.0f` before cycle 0. On every cycle where `reset` is low, `delta_in` accumulates into `accumulator`.

#### Emitted Disassembly

When compiling this accumulator with `reset` tied to digital input `%DIN[0]`, `delta_in` connected to analog input `%AIN[0]`, and `accum_out` driving analog output `%AOUT[0]`:

```text
============================================================
 LOGICELEMENTS CONTAINER DISASSEMBLY (.lebin v13 Chunked)
============================================================
Chunk Count:         5 (HEAD, INST, BLCK, TIME, RIMG)
Instruction Count:   4
I/O Allocation:      DIN:1  AIN:1  AOUT:1  FLOAT:2 (%F[0] = accumulator, T_F[0] = next_sum)
Process Reg Image:   24 bytes (pre-populates %F[0] = 100.0f at boot via 'RIMG')
-----------------------------------------------------------------------
INDEX   OPCODE         MOD       IN_A         IN_B         OUT         
-----------------------------------------------------------------------
[0000]  MOVE_F         0x00      %F[0]        -            -> %AOUT[0]    ; accum_out = accumulator ($t=0$ read)
[0001]  ADD_F          0x00      %F[0]        %AIN[0]      -> T_F[0]      ; next_sum = accumulator + delta_in
[0002]  MUX_F          fn:0x12   BLK[0]       -            -> 3->1 [%DIN[0] T_F[0] 0.0f | T_F[0]] ; reset ? 0.0 : next_sum
[0003]  MOVE_F         0x00      T_F[0]       -            -> %F[0]       ; accumulator <= MUX output (commit D)
============================================================
```

Key observations:
1. **Zero Runtime Setup Overhead**: `accumulator`'s initial value of `100.0f` is stored directly in the `'RIMG'` container chunk. The runtime VM blits this image into RAM at boot time without spending any scan execution cycles on `LOAD_F`.
2. **Synchronous Sampling**: `%AOUT[0]` samples the state of `%F[0]` held at the start of the scan (instruction `[0000]`).
3. **Hazard-Free State Update**: Instruction `[0003]` writes back to `%F[0]` only after all arithmetic operations reading `%F[0]` have completed.

---

### 4. Four-Tap Finite Impulse Response (FIR) Filter

Performs digital low-pass filtering using compile-time unrolled loops and array shift registers:

```c
reg float[4] hist;
float[4] coeffs;
coeffs[0] = 0.1f;
coeffs[1] = 0.2f;
coeffs[2] = 0.3f;
coeffs[3] = 0.4f;

// Shift history pipeline
for (int i = 3; i > 0; i--) {
    hist[i] = hist[i - 1];
}
hist[0] = sample_in;

// Compute convolution sum
float acc = 0.0f;
for (int j = 0; j < 4; j++) {
    acc += hist[j] * coeffs[j];
}

filtered_out = acc;
```

The compiler unrolls both `for` loops into 7 hardware math units (`SUB_F`, `ADD_F`, `MUL_F`), executing in parallel with zero branching.

---

### 5. Hysteresis Controller (Schmitt Trigger)

Prevents chattering around switching thresholds:

```c
reg bool state = false;

if (analog_in > high_threshold) {
    state = true;
} else if (analog_in < low_threshold) {
    state = false;
}

relay_cmd = state;
```

---

### 6. Modulo Counter and Frequency Divider with Reset

Divides a high-rate clock or event pulse train:

```c
reg int count = 0;
wire int next_count = count + 1;

if (clear || next_count >= period) {
    count = 0;
    strobe = true;
} else if (tick) {
    count = next_count;
    strobe = false;
} else {
    strobe = false;
}
```

---

### 7. Complex Phasor Rotation and Power Calculation

Computes active power ($P$), reactive power ($Q$), and apparent power ($S$) from voltage and current phasors:

```c
// Voltage and current are passed as Cartesian complex phasors
wire float p_active = (v_phasor.real * i_phasor.real) + (v_phasor.imag * i_phasor.imag);
wire float q_reactive = (v_phasor.imag * i_phasor.real) - (v_phasor.real * i_phasor.imag);
wire float s_apparent = sqrt((p_active * p_active) + (q_reactive * q_reactive));

active_power = p_active;
reactive_power = q_reactive;
apparent_power = s_apparent;
```

---

### 8. Slew Rate Limiter (Rate of Change Clamp)

Restricts the rate of change of an actuator command to prevent mechanical stress:

```c
reg float output_pos = 0.0f;

wire float delta = target_pos - output_pos;
wire float max_step = max_rate * dt;

if (delta > max_step) {
    output_pos += max_step;
} else if (delta < -max_step) {
    output_pos -= max_step;
} else {
    output_pos = target_pos;
}

clamped_pos = output_pos;
```

---

## Disassembly and Bytecode Compilation

When compiled, an HDL block is synthesized into primitive instructions. Below is an example disassembly of a synthesized HDL block containing a single-scan edge detector and accumulator:

```
============================================================
 LOGICELEMENTS CONTAINER DISASSEMBLY (.lebin v13 Chunked)
============================================================
Magic:               0x4C454232 ('LEB2')
Version:             13
Flags:               0x0001 (Autostart: True)
Chunk Count:         4
Instruction Count:   4
I/O Allocation:      DIN:0  DOUT:0  BOOL:2 (User:2, Temp:0)  FLOAT:4 (User:3, Temp:1)
RegImage:            20 bytes (RIMG boot image)
-----------------------------------------------------------------------
INDEX   OPCODE         MOD       IN_A         IN_B         OUT         
-----------------------------------------------------------------------
[0000]  AND            0x02      %B[0]        %B[1]        -> %B[2]       // pulse = sig && !prev (inversion folded)
[0001]  MOVE           0x00      %B[0]        -            -> %B[1]       // prev = sig (Q update)
[0002]  ADD_F          0x00      %F[0]        %F[1]        -> %F[2]       // total = total + delta
[0003]  MOVE_F         0x00      %F[2]        -            -> %F[0]       // commit next total
============================================================
```

Notice:
1. `AND` uses hardware operand inversion (`0x02`, inverting `IN_B`), eliminating the separate `NOT` gate via inversion folding.
2. The `MOVE` updating `prev` (`%B[1]`) is scheduled strictly **after** `AND` reads `%B[1]`.
3. Register initial values are loaded via `RegImage: 20 bytes`, requiring no per-scan setup overhead.
