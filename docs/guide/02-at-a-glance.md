# LogicElements at a glance

A factory changes its logic more often than its electronics. A programmable logic controller separates the two: the firmware stays, and the logic is data that you replace.
LogicElements brings that split to small microcontrollers. This chapter shows the parts, and the choices behind them.

> **In this chapter:** You learn the following:
>
> - What happens between a circuit and a pin.
> - Which parts the runtime has, and which part you write.
> - Why the design looks the way it does.

## From a circuit to a pin

The following figure shows the way of a circuit, from your computer to the hardware.

![A circuit in JSON goes through the compiler to a program file, which is uploaded to the virtual machine on the microcontroller. The virtual machine exchanges values with the process image, and the port connects that to the pins.](figures/02-flow.svg "From a circuit to a pin")

The steps are as follows:

1. You write a **circuit**, a JSON file with *elements*, such as gates and timers, and *nets*, the wires between them.
2. The **compiler** checks the circuit, removes work that isn't needed, and writes a **program**: a `.lebin` file with instructions and starting values.
3. You **upload** the program over a serial port. The firmware on the microcontroller doesn't change.
4. The **virtual machine** runs all instructions once per *scan*, at a fixed rate. It reads and writes the *process image*, a table with the value of every signal.
5. The **port**, a few functions for your board, copies pins into the process image before each scan, and out of it after.

> **Key idea:** The firmware knows how to run any circuit. The circuit is data. To change the logic, you replace a file of a few hundred bytes and leave the firmware alone.

<a id="parts"></a>

## The parts of the runtime

The runtime is C99 without dynamic memory. The following figure shows its parts.

![The main loop at the top uses the loader, the virtual machine, storage, and communication, which share static memory and reach the hardware through one layer.](figures/02-layers.svg "The parts of the runtime")

You write the top and the bottom layer: a main loop of a few lines, and the functions that touch your hardware. Everything between them is the same on every board.

The following table says where each part lives, and which chapter explains it.

| Part | Folder or file | Chapter |
| --- | --- | --- |
| Compiler | `src/compiler` | [6](06-compiler.md), [7](07-optimizer.md) |
| Virtual machine and instructions | `src/runtime/src/le_vm.c`, `le_opcodes.c` | [8](08-scan-cycle.md) |
| Loader | `src/runtime/src/le_loader.c` | [9](09-program-file.md) |
| Storage and retained values | `le_storage.c`, `le_nvram.c` | [14](14-storage-and-swaps.md) |
| Packets and terminal | `le_comms.c`, `le_cli.c` | [15](15-communicate.md) |
| Ports for boards | `ports` | [13](13-port-a-board.md) |
| Command-line tool `le` | `src/cli` | [Commands](B-commands.md) |
| Python interface | `tools/compiler` | [17](17-build-test-extend.md) |

<a id="why"></a>

## Why it is built this way

The following choices shape everything else:

- **No dynamic memory.** The runtime never calls `malloc`. A program either fits into a workspace of fixed size or is refused when it loads, so it can't run out of memory later.
- **No branches in the bytecode.** Every scan runs the same instructions in the same order. The time that a scan needs hardly depends on the signals, so you can estimate it before you upload.
- **Settings travel with the program.** The compiler writes the starting state of each timer and filter into the file, byte for byte as the C code expects it. Loading is a copy, and the board needs no parser.
- **Checks come early.** The compiler compares a circuit with a profile of the board. The loader checks every chunk of a file again before it runs anything.

These choices have a price. There are no loops that depend on data, a circuit has to fit into fixed limits, and the compiler has to know the memory layout of the runtime exactly.

## What to remember

- A circuit goes through the compiler into a `.lebin` file, and the virtual machine runs it scan by scan.
- The process image holds every signal, and the port connects it to the pins.
- You write a main loop and a port. The rest is the same on every board.

Next, [Guided tour](03-guided-tour.md) follows one circuit all the way.
