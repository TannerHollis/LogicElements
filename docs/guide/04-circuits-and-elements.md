# Circuits and elements

The circuit file is the only thing that you write to change what a board does. This chapter explains its parts, how signals get their addresses, and which mistakes the compiler catches. Some mistakes it doesn't catch, so
the last section is worth reading twice.

> **In this chapter:** You learn the following:
>
> - What elements, nets, variables, and aliases are.
> - How to name pins and registers.
> - Which errors stop the compiler, and which ones slip through.

## The file at a glance

A circuit is one JSON object. The following table lists its main members.

| Member | Required | What it holds |
| --- | --- | --- |
| `elements` | Yes | The boxes of the circuit |
| `nets` | Yes | The wires |
| `name` | No | A name for you |
| `scan_rate_hz` | No | How many times per second the circuit runs. Without it, the firmware decides. |
| `variables` | No | Named numbers and formulas for use in properties |
| `aliases` | No | Names that the board can look up, such as `TRIP` for `%OUT0` |

Set `scan_rate_hz` in every circuit that has timers, filters, or protection elements. With it, the compiler can [check the time budget](10-timing.md).

## Elements

Each element has a unique `name`, a `type`, and the properties of its type. The following table shows the groups. [Elements](A-elements.md) lists them all with their ports.

| Group | Examples |
| --- | --- |
| Pins and registers | `DIGITALINPUT`, `ANALOGOUTPUT`, `FLOATREGISTER`, `CONSTANT` |
| Logic and memory | `AND`, `OR`, `NOT`, `MUX`, `RS`, `SR`, `RTRIG` |
| Timers and counters | `TON`, `TOF`, `TP`, `CTU` |
| Arithmetic and comparison | `ADD`, `MUL`, `CLAMP`, `CMP_GT` |
| Filters and control | `LPF`, `RMS`, `TOTALIZER`, `PID` |
| Phasors and protection | `PHASOR_1P`, `OVERCURRENT_51`, `DIFF_87`, `DIST_21` |
| Blocks of code | `HDL_BLOCK`, which has [its own chapter](05-hdl-blocks.md) |

A signal is a Boolean value, a 32-bit floating-point number, a 32-bit integer, or a complex number, which carries a [phasor](12-protection.md#phasors).

## Nets

A net connects one output to one or more inputs. Both ends name an element and a port. Most elements have one output, `out`, and inputs called `in`, or `a` and `b`.

Most inputs have several names. For example, the first input of a comparison can be `a`, `in`, or `x`.

> **Important:** Use the names `a`, `b`, `c`, and `in` where an element offers them. The compiler accepts the other names, but its optimizer doesn't know all of them, and can then
> [merge two different elements](07-optimizer.md#wrong-merges).

## Addresses

Every signal has a 16-bit address in the process image. The upper four bits name a region, and the rest is a number within it. The following table lists the regions.

| Region | Written as | First address | Holds |
| --- | --- | --- | --- |
| Digital inputs | `%IN0` | `0x0000` | One bit per pin |
| Digital outputs | `%OUT0` | `0x1000` | One bit per pin |
| Analog inputs | `%AIN0` | `0x2000` | A reading |
| Analog outputs | `%AOUT0` | `0x3000` | A floating-point number |
| Boolean registers | `%B0` | `0x4000` | One bit |
| Integer registers | `%N0` | `0x6000` | A 32-bit integer |
| Floating-point registers | `%F0` | `0x8000` | A 32-bit number |
| Complex registers | `%C0` | `0xA000` | Two 32-bit numbers |
| Constants | `TRUE`, `0.0f` | `0xC000` | Fixed values, such as 0, 1, and 60 |

You choose the address of a pin. The compiler chooses the addresses of all registers, in the order in which they appear in the file. If you give a register an `address`, the compiler ignores it.

> **Caution:** In the `address` of a pin, write `%I3` for an input and `%Q3` for an output. These are the names from ladder logic. If you write `%IN3`, the compiler
> doesn't complain. It ignores the number, and gives the element the next free pin. The same goes for `%OUT3`.

The script `ch04_variables.py` shows the trap with one input element:

```output
The address field of a pin
  %I3 reads pin 3
  %IN3 reads pin 0
```

Everywhere else, in the disassembler, the bench, and aliases, the names are `%IN3` and `%OUT3`.

## Variables

A variable gives a number a name, so that you can change it in one place. The following excerpt has two, and the second one uses the first:

```json
"variables": { "TRIP_DELAY_S": 2.0, "TRIP_DELAY_MS": "%TRIP_DELAY_S% * 1000" }
```

Put the name between percent signs to use it in a property. A property can also hold a formula with numbers, parentheses, and functions such as `sqrt`:

```json
{ "name": "OVERLOAD", "type": "TON", "preset": "%TRIP_DELAY_S% * 1000" }
```

The compiler works all of this out. The board only sees the result.

### Worked example: a delay from a variable

With `TRIP_DELAY_S` at 0.5, the timer gets $0.5 \cdot 1000 = 500$ ms. The script presses START and raises the current in the same scan, and starts its own clock after that scan. The circuit runs every 10 ms, so the pump has to
stop $500/10 = 50$ scans later, after 0.50 s.

The script `ch04_variables.py` changes the variable and measures:

```output
TRIP_DELAY_S = 0.5: the pump stops after 0.50 s
TRIP_DELAY_S = 2.0: the pump stops after 2.00 s
```

### Where variables don't work

Two fields look as if they take a formula, and don't:

- **The `value` of a `CONSTANT`.** A formula there becomes 0, without a message. Write a number.
- **The `preset_ms` of a timer.** A formula there becomes 0 ms, without a message. Use `preset`, which takes both numbers and formulas in milliseconds.

`variables` has to be an object, as in the example. The compiler ignores a list without a message.

## Aliases

Names of elements stay on your computer. If the board or a connected program needs to find a signal by name, list it under `aliases`, as the feeder relay does:

```json
"aliases": { "TRIP": "%OUT0", "AMPS": "%F0", "RESET": "%IN0" }
```

An alias can have up to seven characters, and a program can have up to 32. The target can also be the name of an element. That is how you find a register whose address the compiler chose. For the pump, the script makes the aliases `PUMP` and `AMPS` this way, and the
board finds them here:

```output
PUMP is at 0x1000, AMPS is at 0x2000
```

> **Note:** `AMPS` leads to `%AIN0`, the raw reading, and not to the scaled value, which has no fixed place. To give a calculated value an alias, send it to a `FLOATREGISTER` first.

<a id="checks"></a>

## What the compiler checks, and what it doesn't

The following table shows what the compiler did with seven broken circuits. The first three stop it. The last four compile, and give you a program that does something else.

| Mistake | What happens |
| --- | --- |
| Two variables that need each other | Error: `circular variable reference: A` |
| A variable that uses an unknown name | Error: `undefined variable reference: BASE` |
| Two elements that drive `%Q0` | Error: `Multiple output blocks drive the same output channel %Q0` |
| A property that uses an unknown variable | **Compiles.** The setting is wrong. |
| A net to an element that doesn't exist | **Compiles.** The input reads 0 or false. |
| A net to a port that doesn't exist | **Compiles.** The input reads 0 or false. |
| An unknown element type | **Compiles.** The element is left out, and whatever it fed reads 0 or false. |

> **Important:** After you compile, count the instructions, and look for `FALSE` and `0.0f` in the disassembly. An input that reads a constant where you drew a wire is a misspelled name.

For example, if you misspell the type of `HIGH` as `CMP_GREATER`, the program has seven instructions instead of eight. The timer then reads `FALSE`, so the overload protection is gone:

```output
[0001]  TON            #0        FALSE        -            -> %B[2]
```

## What to remember

- Elements are boxes, nets are wires, and both refer to each other by name.
- Write `%I` and `%Q` in the `address` of a pin, and `%IN` and `%OUT` everywhere else.
- Use a variable for each number that you expect to change, but not in the `value` of a constant.
- Read the disassembly. Misspelled names, ports, and types don't cause errors.

Next, [HDL blocks](05-hdl-blocks.md) shows how to write a part of a circuit as code.
