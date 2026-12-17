# The optimizer

People draw circuits to be understood, and that costs instructions. The optimizer removes what the result doesn't need. This chapter shows what it does on a circuit that was drawn wastefully, and how it tells duplicates from elements that only look alike.

> **In this chapter:** You learn the following:
>
> - Which changes the optimizer makes.
> - How to choose a level.
> - When two elements count as the same.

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

<a id="duplicates"></a>

## What counts as a duplicate

To find duplicates, the optimizer writes down a description of each element. Two elements with the same description give the same result, so one of them can go. The description has the following parts:

- The type of the element.
- Every connected input: the name of its port, what it's connected to, and whether it's inverted.
- Every property, such as `dataType`. Only names, comments, and positions in the drawing don't count.

The order of the inputs matters, except where it doesn't change the result. So `a + b` and `b + a` are duplicates, but `a - b` and `b - a` aren't.

A port can have several names. For gates and arithmetic, `a` and `in_a` count as the same port. For block calls, such as `CLAMP` and `RECT2COMPLEX`, the names have to match. If they don't, the optimizer keeps both elements. That costs an instruction, but the result stays right.

The script `ch07_merging.py` checks this with six circuits. Each one has two elements that look alike but differ in one input or setting. The script compares the outputs at three levels:

```output
two outputs                            -O0     -O1     -O2
sqrt(4) and sqrt(9), port x            2  3    2  3    2  3
sqrt(4) and sqrt(9), port in           2  3    2  3    2  3
30 limited to 10 and to 20             10  20    10  20    10  20
zones of 8 and 12 ohms, at 10 ohms     0  1    0  1    0  1
51 pickups of 20 and 2 A, at 10 A      0  1    0  1    0  1
87 pickups of 50 and 0.3, at 10 A      0  1    0  1    0  1
```

All levels agree in every line, so no pair was merged. The last three lines couldn't go wrong in any case: protection elements have a memory, so two zones or two pickups on the same phasors always stay separate.

> **Try it:** In the third circuit, connect `TEN` to the `max` of both `CLAMP` elements. Now they're duplicates. Compare the disassembly at `-O0` and `-O2`.

## Choose a level

The levels differ little in size and speed, unless your circuit has many constants or inverters. The following advice covers most cases:

- **To check a circuit**, compile with `-O0`. There is one instruction for each element, so you can compare the listing with your drawing.
- **For use**, compile with `-O2`, and test the program that you ship and not the one from `-O0`. A few circuits [give a wrong result at `-O2`](19-limits.md#compiler).

## What to remember

- The optimizer removes dead code, folds constants and inversions, merges duplicates, and writes directly to pins.
- Two elements are duplicates if their type, all their inputs, and all their properties match.
- Elements with a memory are never merged.

Next, [The scan cycle](08-scan-cycle.md) moves to the microcontroller, and runs the instructions.
