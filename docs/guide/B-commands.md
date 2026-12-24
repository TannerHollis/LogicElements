# Commands

This appendix lists the subcommands of `le`, and the commands of the terminal on the board. The program is in `build/Release/le.exe` after a normal build, and in `build/guide/tools/le.exe` after you build the bench for the examples.

## Overview

| Command | What it does | Needs a board |
| --- | --- | --- |
| `le compile` | Turns a circuit into a program | No |
| `le disasm` | Shows what is in a program | No |
| `le sim` | Runs a program on your computer | No |
| `le board` | Reads, checks, or creates a board profile | For some options |
| `le upload` | Sends a program to a slot | Yes |
| `le control` | Starts, stops, and changes signals | Yes |
| `le monitor` | Shows inputs and outputs as they change | Yes |
| `le term` | Opens the terminal of the board | Yes |

Add `--help` to a command to see its options. `le sim` has no help, and its options are in the section about it.

<a id="compile"></a>

## le compile

The form is `le compile <circuit.json> [options]`.

| Option | Meaning |
| --- | --- |
| `-o <file>` | Where to write the program |
| `-b <profile>` | Check against this board. [Chapter 6](06-compiler.md#profile) explains why you want this. |
| `-c <file>` | Also write the program as a C array, to build into firmware |
| `-d <file>` | Also write the listing |
| `-O0`, `-O1`, `-O2`, `-Os` | [Level of optimization](07-optimizer.md). `-O2` is the default. |
| `--no-cse` | Don't merge [duplicates](07-optimizer.md#duplicates) |
| `--no-dce`, `--no-fold`, `--no-inversion`, `--no-direct-dest` | Turn off one other pass |
| `-m`, `--med-div <n>`, `--slow-div <n>` | [Multi-rate execution](10-timing.md#multi-rate), with the divisors 48 and 480 by default |
| `--sign <file.sk>` | Sign the program |
| `--keygen <name>` | Make a pair of keys, `<name>.pk` and `<name>.sk` |
| `--stats` | Show what the optimizer did |
| `-t <version>` | Version of the file format. 13 is the current one. |

<a id="disasm"></a>

## le disasm

The form is `le disasm <program.lebin> [options]`. With `-o <file>`, the listing goes to a file, and with `-b <profile>`, custom nodes appear with their names.

<a id="sim"></a>

## le sim

There are two forms:

- `le sim <program.lebin> [scans]` runs a number of scans with some changes of the inputs, and prints the outputs. The simulated clock follows the scan rate of the program. If a scan fails, the command stops with an error.
- `le sim -i` opens the [terminal](#terminal) of a simulated board.

The simulated board has 256 KB of memory for a program, so a program can run here and still be too large for your board. The compiler checks that when you give it the [profile](06-compiler.md) of the board.

For your own tests, the [bench in Python](17-build-test-extend.md#python) is more useful, because you decide what the inputs do.

<a id="board"></a>

## le board

| Option | Meaning |
| --- | --- |
| `--scan` | List the serial ports of the computer |
| `-p <port>` | Ask a connected board for its limits |
| `-o <file>` | Save the answer as a profile |
| `--info <file>` | Show the limits in a profile |
| `--template` | Create a profile to start from |

<a id="connected"></a>

## Commands for a connected board

All of these need `-p <port>`, such as `-p COM3`, and take `-b <baud>`, with 115200 as the default.

| Command | Meaning |
| --- | --- |
| `le upload <file> -s <slot> -r` | Upload to a slot that isn't active. With `-r`, the program starts afterward. |
| `le upload … -c <bytes>` | Size of the packets, 64 by default and 120 at most |
| `le control start`, `le control stop` | Start or stop the virtual machine |
| `le control select <slot>` | Load the program in this slot from its start |
| `le control set <address> <0 or 1>` | [Set a signal once](08-scan-cycle.md#set) |
| `le control pulse <address> <ms>` | [Turn a signal on for a time](08-scan-cycle.md#pulse). An output stays on even against the program. |
| `le control reset` | [Start the program over](15-communicate.md#reset) |
| `le monitor -i <ms> -n <count>` | Time between two lines, and how many to show |

<a id="terminal"></a>

## The terminal

Open it with `le term -p COM3`, or with `le sim -i` without a board. To leave it, press Ctrl+C. The following table lists its commands.

| Command | What it does |
| --- | --- |
| `help` | Lists the commands |
| `info` | Shows the board, the memory, and the scan time, both estimated and observed |
| `status` | Shows whether the program runs, and how many scans it has done |
| `caps` | Shows the limits of the board |
| `nodes` | Lists custom nodes |
| `props` | Lists board properties |
| `slots` | Lists the programs in storage |
| `select <slot>` | Loads a program from its start |
| `swap <slot>` | [Replaces the program](14-storage-and-swaps.md#swap) between two scans, and keeps the state |
| `run`, `stop` | Starts or stops the virtual machine |
| `io` | Shows inputs and outputs |
| `set <address> <value>` | [Sets a signal once](08-scan-cycle.md#set), such as `set %DIN0 1` |
| `pulse <alias> <seconds>` | [Turns a signal on for a time](08-scan-cycle.md#pulse), 1 s by default. An output stays on even against the program. |
| `upload <slot>` | Receives a program, with XMODEM or as hexadecimal text |
| `reset` | [Starts the program over](15-communicate.md#reset) |
