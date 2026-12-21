# About this guide

LogicElements turns a microcontroller into a programmable logic controller. You describe a circuit of gates, timers, and relays, a compiler packs it into a small
file, and a runtime in C executes that file at a fixed rate. This guide explains how all of that works, from the circuit to the bytes, and how far you can trust it.

> **In this chapter:** You learn the following:
>
> - Who the guide is for, and what it assumes.
> - Which chapters to read for what you want to do.
> - How to run the examples next to the text.

## Who this guide is for

The guide is for an engineer who wants to understand LogicElements completely: to build circuits that behave as expected, to bring the runtime to a new board, or to
change the code.

You need to be able to read JSON and short pieces of C or Python. You don't need to know ladder logic or compilers. The chapter on protection uses phasors, and explains
the parts of them that it needs.

## How the guide is organized

The chapters build on each other, and the following table shows what each part covers.

| Part | Chapters | What you get from it |
| --- | --- | --- |
| I: Get oriented | 1 to 3 | What LogicElements consists of, and one circuit from start to end |
| II: Circuits | 4 and 5 | The circuit file, and blocks of code inside it |
| III: The compiler | 6 and 7 | How a circuit becomes instructions, and what the optimizer changes |
| IV: The runtime | 8 to 10 | The scan, the program file, and the time budget |
| V: Signals and protection | 11 and 12 | Timers, filters, control loops, and protective relays |
| VI: On hardware | 13 to 16 | Ports, storage, serial communication, and your own nodes in C |
| VII: Put it together | 17 to 19 | Building and testing, one complete project, and what LogicElements can't do |
| Appendixes | A to F | Elements, commands, source files, instructions, terms, and sources |

### Reading paths

If you have limited time, choose one of the following paths:

- **The whole idea in one sitting.** Read chapters [2](02-at-a-glance.md), [3](03-guided-tour.md), and [18](18-full-walkthrough.md). Then follow the links from chapter 18
  into whatever you want to understand better.
- **Write circuits.** Read chapters [4](04-circuits-and-elements.md), [5](05-hdl-blocks.md), and [11](11-timers-and-control.md), and keep the
  [element reference](A-elements.md) at hand.
- **Protection work.** Read chapters [8](08-scan-cycle.md), [10](10-timing.md), and [12](12-protection.md).
- **Bring up a board.** Read chapters [8](08-scan-cycle.md), [13](13-port-a-board.md), [14](14-storage-and-swaps.md), and [15](15-communicate.md).
- **Change the code.** Read chapters [6](06-compiler.md), [7](07-optimizer.md), [9](09-program-file.md), and [17](17-build-test-extend.md), and keep the
  [source map](C-source-map.md) at hand.

Whichever path you take, read [Limits and known problems](19-limits.md) before a circuit controls something real.

## Conventions

The guide uses the following styles:

| Style | Meaning | Example |
| --- | --- | --- |
| `Code` | Names of elements, ports, files, and functions | `TON`, `le_vm.c`, `%DOUT0` |
| *Italic* | A term where it's defined | One pass over all instructions is a *scan*. |
| `0x` | A hexadecimal number | `0x1000` |

Some paragraphs stand apart and begin with their role. The following ones appear most:

> **Key idea:** One thought that the rest of a chapter depends on.

> **Try it:** Something to run while you read.

> **Limitation:** Something that LogicElements doesn't do, or does differently from what you might expect.

Sections that are called *Worked example* have a calculation by hand, and the value that the runtime gives.

## Run the examples

Every number in this guide that comes from a program comes from a script in `docs/guide/examples`. The scripts don't imitate the runtime. They load the same C code that
runs on a microcontroller, through a small library called the *bench*, and they own its clock. So a run of several minutes takes a moment, and gives the same result each time.

You need CMake 3.15 or later, a C and C++ compiler, and Python 3.10 or later. To build the bench and run the first example, use the following commands from the top of the repository:

```powershell
cmake -S docs/guide/examples -B build/guide
cmake --build build/guide --config Release --target guide_bench
python docs/guide/examples/ch03_pump.py
```

A script uses the bench like this:

```python
from bench import Bench, compile_file

bench = Bench(compile_file("pump.json"))  # compile, and load into the virtual machine
bench["%DIN0"] = True                      # set an input
bench.run(0.1)                            # let 0.1 s pass, one scan at a time
print(bench["%DOUT0"])                     # read an output
```

The number in the name of a script is the chapter that it belongs to.

> **Note:** The examples were run on Windows. Where a number describes a microcontroller, it's an estimate, and the text says so.

## Two circuits that you meet again

Most examples use one of two circuits:

- **The pump**, in `pump.json`. It starts and stops a motor, and turns it off when the current stays too high. Chapters 3 to 10, 14, and 15 use it.
- **The feeder relay**, in `feeder.json`. It samples an alternating current 960 times per second, and trips a breaker on a fault. Chapters 10, 12, and 18 use it.

## What to remember

- Chapters 2 and 3 give the overview, and chapter 18 repeats everything on one project.
- The examples run the real C code, with time under your control.
- Nothing here was measured on a microcontroller.

Next, [LogicElements at a glance](02-at-a-glance.md) shows the parts and how they fit together.
