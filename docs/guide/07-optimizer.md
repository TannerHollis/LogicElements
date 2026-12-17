# The optimizer

People draw circuits to be understood, and that costs instructions. The optimizer removes what the result doesn't need. This chapter shows what it does on a circuit that was drawn wastefully, and two cases in which it goes too far.

> **In this chapter:** You learn the following:
>
> - Which changes the optimizer makes.
> - How to choose a level.
> - When it merges elements that are different, and how to prevent that.

<a id="example"></a>

## An example with everything in it

The following figure shows a part of the circuit in `ch07_optimizer.py`, and what is left of it.

![Four gates and an inverter compute the same thing twice. After optimization, one AND gate that inverts its second input is left.](figures/07-graph.svg "The same output with one instruction")

The circuit also has an `XOR` whose output leads nowhere, and a multiplication followed by an addition. The four levels give the following results:

| Level | Instructions | Estimated cycles | Bytes |
| --- | ---: | ---: | ---: |
| `-O0` | 10 | 10 | 202 |
| `-O1` | 7 | 7 | 178 |
| `-O2`, the default | 3 | 3 | 146 |
| `-Os` | 3 | 3 | 146 |

At `-O2`, the whole program is as follows:

```output
[0000]  AND            ~B        %IN[0]       %IN[1]       -> %OUT[0]
[0001]  MOVE_F         0x00      %AIN[0]      -            -> %AOUT[0]
[0002]  FMA_F          0x00      %AIN[0]      %AIN[1]      -> %AOUT[0]
```

<a id="passes"></a>

## The passes

The optimizer goes over the circuit repeatedly until nothing changes, at most five times. The following table lists what it does, and the option of `le compile` that turns a pass off.

| Pass | What it does | In the example | Turn off with |
| --- | --- | --- | --- |
| Remove dead code | Drops elements that no output, register, or timer depends on | `UNUSED` | `--no-dce` |
| Fold constants | Works out what is already known | `x AND true` becomes `x` | `--no-fold` |
| Merge duplicates | Keeps one of two elements that do the same | `G1` and `G2` | `--no-cse` |
| Fold inversions | Lets a gate invert its own input | `NOT_B` | `--no-inversion` |
| Write directly | Lets an element write to its pin, without a `MOVE` | `G4` to `O0` | `--no-direct-dest` |
| Fuse | Turns a multiplication and an addition into one instruction, `FMA_F` | `PRODUCT` and `SUM` | |

`-O1` uses only the first and the fifth one. `-O2` and `-Os` use all of them, and currently do the same.

> **Note:** `FMA_F` rounds once, and a separate multiplication and addition round twice. So a result can differ in its last digit between `-O0` and `-O2`.

Elements with a memory, such as timers, latches, and filters, are never merged and never removed.

<a id="wrong-merges"></a>

## When it merges too much

To find duplicates, the optimizer writes down a description of each element: its type, and what its inputs are connected to. Two elements with the same description count as the same.

The description only covers inputs with certain names: `a`, `b`, `c`, `in`, `sel`, and a few more. If you connect an input under another name, it's missing from the description. Then two elements with *different* inputs look the same, and one of them disappears.

The script `ch07_merging.py` compiles six circuits with two elements each, and compares the outputs at three levels:

```output
two outputs                            -O0     -O1     -O2
sqrt(4) and sqrt(9), port x            2  3    2  3    2  2
sqrt(4) and sqrt(9), port in           2  3    2  3    2  3
30 limited to 10 and to 20             10  20    10  20    10  10
zones of 8 and 12 ohms, at 10 ohms     0  1    0  1    0  1
51 pickups of 20 and 2 A, at 10 A      0  1    0  1    0  1
87 pickups of 50 and 0.3, at 10 A      0  1    0  1    0  1
```

Two of them go wrong at `-O2`. In the first line, the second square root gives 2 instead of 3, because its input is connected as `x`. In the third line, two `CLAMP` elements limit the same signal to 10 and to 20, and both end up with 10. For `CLAMP` there is no good name: the limits are only known as `min` and `max`.

> **Important:** The compiler gives no sign of this. Until it's fixed, do one of the following:
>
> - Compile with `--no-cse`. This turns off the pass that merges, and keeps the others.
> - Connect inputs only as `a`, `b`, `c`, and `in`, and use at most one `CLAMP` per signal.

The last three lines are good news. Protection elements have a memory, so two zones or two pickups on the same phasors stay separate.

The following elements are at risk if you use the names in the table:

| Element | Names that the merge doesn't see | Use instead |
| --- | --- | --- |
| `SQRT`, `SIN`, and other functions | `x` | `in` |
| `RECT2COMPLEX` | `real`, `imag` | `a`, `b` |
| `ATAN2`, `POW` | `x`, `y` | `a`, `b` |
| `CLAMP` | `value`, `min`, `max` | `in`, and `--no-cse` |

For `RECT2COMPLEX`, the effect is serious. Two phasors made from four inputs under the names `real` and `imag` become one, and a differential relay behind them then compares a current with itself.

> **Try it:** `ATAN2` has a second problem. With inputs named `y` and `x`, it uses `x` as its first input and 0 as its second, at every level. Connect them as `a` for y and `b` for x, and compare the disassembly.

## Choose a level

The levels differ little in size and speed, unless your circuit has many constants or inverters. The following advice covers most cases:

- **To check a circuit**, compile with `-O0`. There is one instruction for each element, so you can compare the listing with your drawing.
- **For use**, compile with `-O2 --no-cse`, and test the program that you ship and not the one from `-O0`.

## What to remember

- The optimizer removes dead code, folds constants and inversions, merges duplicates, and writes directly to pins.
- It recognizes duplicates by certain names of inputs. Other names can make two different elements look the same.
- Use `a`, `b`, `c`, and `in`, and compile with `--no-cse` if you have more than one `CLAMP`.

Next, [The scan cycle](08-scan-cycle.md) moves to the microcontroller, and runs the instructions.
