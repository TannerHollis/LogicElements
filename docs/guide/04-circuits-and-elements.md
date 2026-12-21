# Circuits and elements

The circuit file is the only thing that you write to change what a board does. This chapter explains its parts, and shows which mistakes the compiler finds.

> **In this chapter:** You learn the following:
>
> - What elements, nets, variables, and aliases are.
> - How to connect a circuit to the pins of a board.
> - Which mistakes the compiler finds, and which ones are left to you.

## The file at a glance

A circuit is one JSON object. The following table lists its main members.

| Member | Required | What it holds |
| --- | --- | --- |
| `elements` | Yes | The boxes of the circuit |
| `nets` | Yes | The wires |
| `name` | No | A name for you |
| `scan_rate_hz` | No | How many times per second the circuit runs. Without it, the firmware decides. |
| `variables` | No | Named numbers and formulas for use in properties |
| `aliases` | No | Names that the board can look up, such as `TRIP` for `%DOUT0` |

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
| Phasors and protection | `PHASOR_1P`, `OVERCURRENT_51`, `DIRECTIONAL_67`, `RECLOSE_79`, `BREAKER_FAILURE_50BF`, `DIFF_87`, `DIST_21` |
| Blocks of code | `HDL_BLOCK`, which has [its own chapter](05-hdl-blocks.md) |

A signal is a Boolean value, a 32-bit floating-point number, a 32-bit integer, or a complex number, which carries a [phasor](12-protection.md#phasors).

<a id="pins"></a>

### Connect to the pins

Most elements only talk to other elements. Four types connect the circuit to the board, and each of them has to say which pin it stands for. The following table shows how.

| Type | Pin 3 is written as |
| --- | --- |
| `DIGITALINPUT` | `"address": "%DIN3"` |
| `DIGITALOUTPUT` | `"address": "%DOUT3"` |
| `ANALOGINPUT` | `"channel": 3` or `"address": "%AIN3"` |
| `ANALOGOUTPUT` | `"channel": 3` or `"address": "%AOUT3"` |

The numbers start at 0, and the [port](13-port-a-board.md) of your board decides which physical pin each one is.

If the [profile of your board](06-compiler.md#profile) gives its pins names, you can write the name instead, such as `"address": "ESTOP"`. The circuit then still fits if the wire moves to another pin, because only the profile changes.

> **Tip:** Give every pin element an address or a channel. Without one, the element gets the next free pin. If you then add an element in the middle of the file, the pins after it move.

> **Note:** Each kind of pin and each type of element has one name. Earlier versions had several, such as `%I3`, `%IN3`, or `%Q3` for pins and `LE_AND` or `ADD_F` for types. If an older circuit contains one of them, the compiler stops, and the message shows
> the name to write instead.

Pins are the only signals that you place yourself. The compiler finds a place in memory for all others, and [chapter 8](08-scan-cycle.md#image) shows where they go.

<a id="safe"></a>

### Choose a safe value for an output

An output can also say which value it takes when the program isn't in control. Use `safe_state` for a digital output, and `safe_value` for an analog one:

```json
{ "name": "BRAKE", "type": "DIGITALOUTPUT", "address": "%DOUT1", "safe_state": 1 }
```

The brake engages when somebody stops the program, and after a scan that failed. The next good scan gives control back to the circuit. An output without a safe value keeps its last value.

> **Important:** A safe value needs a board that still works. If the board loses power, hangs, or restarts, only your hardware decides what the pin does. Read [Before you trust a program](19-limits.md#checklist).

## Nets

A net connects one output to one or more inputs. Both ends name an element and a port. Most elements have one output, `out`, and inputs called `in`, or `a` and `b`.

Most inputs have several names. For example, the first input of a comparison can be `a`, `in`, or `x`.

> **Tip:** Use the same name for a port throughout a circuit. The result is the same with every name, but the optimizer can miss a
> [duplicate](07-optimizer.md#duplicates) if two elements use different ones.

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

### What a formula can hold

You can write a formula wherever an element takes a number, including the `value` of a constant. The following rules apply:

- **Operators** are `+`, `-`, `*`, and `/`, with parentheses.
- **Functions** include `sqrt`, `exp`, `ln`, `sin`, `abs`, `min`, and `max`. The [compiler guide](../COMPILER_GUIDE.md#supported-expression-grammar) lists them all.
- **True and false** count as 1 and 0.

If a formula has no result, such as a division by zero or an unknown function, the compiler stops and names the element and the property.

## Aliases

Names of elements stay on your computer. If the board or a connected program needs to find a signal by name, list it under `aliases`, as the feeder relay does:

```json
"aliases": { "TRIP": "%DOUT0", "AMPS": "AMPS", "RESET": "%DIN0" }
```

An alias can have up to seven characters, and a program can have up to 32. The target is a pin, such as `%DOUT0`, or the name of an element, such as the register `AMPS`. You can't write the number of a register, such as `%F0`, because the compiler chooses it. In the pump, the script gives the aliases `PUMP` and `AMPS` to two pins, and the
board finds them here:

```output
PUMP is at 0x1000, AMPS is at 0x2000
```

For a single element, you can also write the alias where the element is. The following line does the same as the entry `"AMPS": "AMPS"`:

```json
{ "name": "AMPS", "type": "FLOATREGISTER", "alias": "AMPS" }
```

> **Note:** In the pump, `AMPS` leads to `%AIN0`, the raw reading. The scaled value has no fixed place, because results of gates and calculations [share their registers](06-compiler.md#sharing). To give such a value an alias, send it to a register first. If you forget this, the compiler tells you.

<a id="checks"></a>

## What the compiler checks

A circuit is tied together by names, and a typing error in one of them breaks a connection. So the compiler looks up every name before it does anything else, and checks that each setting has a value that the element can use. The script `ch04_variables.py` makes one mistake at a time in the pump circuit. The following table shows the answers, without the words `Circuit Error` in front.

| Mistake | Message |
| --- | --- |
| A net to an element that doesn't exist | `A net from 'AMPS' goes to the element 'HIHG', which doesn't exist; did you mean 'HIGH'?` |
| A port that doesn't exist | `Element 'HIGH' (CMP_GT) has no input 'q'; its inputs are: a, b.` |
| An unknown type | `Element 'HIGH': unknown type 'CMP_GREATER'. A custom node needs the board profile that describes it.` |
| A property that doesn't exist | `Element 'OVERLOAD' (TON) has no property 'presett'; did you mean 'preset'?` |
| A word that doesn't exist | `Element 'OVERLOAD', property 'rate': unknown word 'sllow'; use 'fast', 'medium', or 'slow'.` |
| A number out of range | `Element 'OVERLOAD', property 'preset': -5 isn't possible. Use a number from 0 to 4294967295.` |
| A place for a register | `Element 'LIMIT': a register has no 'address', because the compiler chooses its place. To find it from outside, give it an 'alias'.` |
| An unknown variable | `Element 'OVERLOAD', property 'preset': undefined variable reference: NOWHERE.` |
| Two nets into one input | `The input 'a' of the element 'HIGH' has two sources, 'AMPS' and 'STOP'.` |
| An output pin for an input | `Element 'START': '%DOUT0' isn't the address of a digital input. Write it like '%DIN0'.` |
| Two elements that drive `%DOUT0` | `Multiple output blocks drive the same output channel %DOUT0.` |
| Two variables that need each other | `circular variable reference: A` |

If there are several mistakes in names, you get them all in one run, up to 20.

### Leave yourself a remark

Because unknown properties are errors, a remark needs a name that the compiler knows. Use `description`, `comment`, or any name that starts with an underscore:

```json
{ "name": "HIGH", "type": "CMP_GT",
  "description": "Compares the current with the limit", "_todo": "ask about 120 A" }
```

Editors can also store a layout in `position`, `x`, `y`, `width`, `height`, and `color`.

### What it can't check

The compiler knows whether a circuit is complete in its names, but not whether it does what you want. The following mistakes are valid circuits:

- A net that goes to the wrong element, but one that exists.
- A limit of 1200 instead of 120.
- A net that you forgot. An input without a net reads 0 or false.

You can find the last one in the listing. Without the net from `HIGH` to `OVERLOAD`, the timer reads `FALSE` and never trips. The comparison is gone as well, because nothing uses its result:

```output
[0000]  TON            #0        FALSE        -            -> T_B[0]
```

> **Important:** After you compile, look for `FALSE` and `0.0f` in the listing. If an input reads a constant where you drew a wire, a net is missing.

## What to remember

- Elements are boxes, nets are wires, and both refer to each other by name.
- Give each pin element the address of its pin. The compiler places everything else.
- Use a variable for each number that you expect to change.
- The compiler finds misspelled names. Read the listing to find missing nets.

Next, [HDL blocks](05-hdl-blocks.md) shows how to write a part of a circuit as code.
