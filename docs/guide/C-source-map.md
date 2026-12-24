# Source map

This appendix says what each source file holds. Use it in two ways. To change something, start with the first table, which goes from a task to a file. To find out what a file is for, look it up by folder.

<a id="start-here"></a>

## If you want to change something, start here

The following table names the files to open for common changes, the most important one first, and the chapter that explains them.

| To change this | Open these files | Chapter |
| --- | --- | --- |
| What an instruction does | `src/runtime/src/le_opcodes.c` | [8](08-scan-cycle.md) |
| A filter or the `PID` | `src/runtime/src/le_eval_dsp.h`, then `le_elements.h` | [11](11-timers-and-control.md) |
| A phasor or a relay | `src/runtime/src/le_eval_relay.h`, then `le_elements.h` | [12](12-protection.md) |
| A new element | `le_opcode_defs.h`, then the other files in [chapter 17](17-build-test-extend.md#add-an-element) | [17](17-build-test-extend.md#add-an-element) |
| Which names of ports and properties an element knows | `src/compiler/src/le_circuit_check.cpp`, then `le_compiler_core.cpp` | [4](04-circuits-and-elements.md) |
| What counts as a duplicate | `expression_signature` in `src/compiler/src/le_optimizer.cpp` | [7](07-optimizer.md#duplicates) |
| The language of HDL blocks | `src/compiler/src/le_cb_parser.h`, then `le_code_block.cpp` | [5](05-hdl-blocks.md) |
| The estimated cost of an instruction | `cost_of_instruction` in `src/compiler/src/le_compiler_core.cpp` | [10](10-timing.md#budget) |
| The program file | `src/runtime/include/le_binary.h`, then `le_loader.c` and `le_compiler_core.cpp` | [9](09-program-file.md) |
| What a swap takes over | `src/runtime/src/le_storage.c`, then `le_loader.c` | [14](14-storage-and-swaps.md#takes-over) |
| How retained values are saved | `src/runtime/src/le_nvram.c` | [14](14-storage-and-swaps.md#retained) |
| A packet | `src/runtime/src/le_comms.c`, then `src/cli/comms/src/le_host_comms.c` | [15](15-communicate.md) |
| A command of the terminal | `src/runtime/src/le_cli.c` | [15](15-communicate.md#terminal) |
| A limit, or a feature to leave out | `src/runtime/include/le_config.h`, or your `le_board_config.h` | [13](13-port-a-board.md#agree) |
| A subcommand of `le` | `src/cli/commands`, one file for each | [B](B-commands.md) |

<a id="size"></a>

## How much code there is

The following table counts all lines, with comments and blank lines. Documents aren't counted.

| Folder | What it is | Files | Lines |
| --- | --- | ---: | ---: |
| `src/runtime` | The runtime, in C | 43 | 16,499 |
| `src/compiler` | The compiler, in C++ | 26 | 14,025 |
| `src/cli` | The command-line tool | 15 | 2,587 |
| `src/hal`, `tools/sim` | The simulated board, and a small simulator | 2 | 567 |
| `tools/compiler`, `tools/regen`, `tools/firmware` | The Python interface, and helpers | 6 | 1,153 |
| `ports` | Ports, and board profiles | 19 | 2,072 |
| `examples` | An example with custom nodes | 5 | 494 |
| `tests` | Tests and their circuits | 106 | 15,644 |
| **All** | | **222** | **53,041** |

<a id="runtime"></a>

## The runtime

The following headers are in `src/runtime/include`.

| File | Lines | What it holds |
| --- | ---: | --- |
| `le_addr.h` | 96 | Regions and addresses of signals |
| `le_binary.h` | 311 | Layout of the program file: headers, chunks, aliases |
| `le_blocks.def` | 47 | The list of all kinds of state, such as timers and filters |
| `le_board_prop.h` | 139 | Reads board properties from a program |
| `le_cli.h` | 84 | Interface of the terminal |
| `le_comms.h` | 247 | Codes and interface of the packet protocol |
| `le_complex.h` | 162 | Complex numbers |
| `le_config.h` | 394 | All settings with their defaults |
| `le_crypto.h` | 84 | Ed25519 signatures |
| `le_custom_node.h` | 248 | How firmware describes custom nodes |
| `le_elements.h` | 585 | The state structures of all elements |
| `le_endian.h` | 100 | Numbers with the low byte first, on any processor |
| `le_event_rec.h` | 238 | Interface of the event recorder |
| `le_hal.h` | 119 | The table of functions that a port fills in |
| `le_loader.h` | 260 | Interface of the loader |
| `le_math.h` | 277 | Fast sine and other mathematical helpers |
| `le_nvram.h` | 208 | Interface for kept values: retained registers, the list of changes, records |
| `le_opcode_defs.h` | 459 | Numbers of instructions and block functions |
| `le_opcodes.h` | 65 | Interface of the instructions |
| `le_process_image.h` | 671 | Access to signals |
| `le_ringbuf.h` | 169 | A ring buffer for received bytes |
| `le_rt.h` | 115 | The workspace, and the time between two scans |
| `le_ser.h` | 157 | Interface of the list of changes |
| `le_storage.h` | 260 | Interface of the program slots |
| `le_types.h` | 99 | Basic types, and the status codes |
| `le_vm.h` | 442 | The virtual machine and its functions |

The following files are in `src/runtime/src`.

| File | Lines | What it holds |
| --- | ---: | --- |
| `le_cli.c` | 716 | Commands of the terminal |
| `le_comms.c` | 607 | Receives packets, and answers them |
| `le_config.c` | 594 | Limits of the board as JSON, and the custom nodes of the simulator |
| `le_crypto.c` | 630 | Checks and makes signatures |
| `le_eval_block.h` | 207 | Runs block calls, such as multiplexers |
| `le_eval_dsp.h` | 406 | Runs filters |
| `le_eval_relay.h` | 1,159 | Runs phasors, relays, and bus transfers |
| `le_event_rec.c` | 393 | Records signals around a trigger |
| `le_loader.c` | 1,341 | Checks a program, and loads it |
| `le_nvram.c` | 1,155 | Kept values, in one log for RAM, FRAM and flash |
| `le_opcodes.c` | 1,399 | Runs the instructions of one scan |
| `le_process_image.c` | 648 | Cuts the workspace into regions |
| `le_ringbuf.c` | 157 | The ring buffer |
| `le_rt.c` | 110 | The shared workspace for states |
| `le_ser.c` | 185 | Lists the changes of signals |
| `le_storage.c` | 682 | Slots, uploads, selecting, and swapping |
| `le_vm.c` | 674 | Scans, rates, aliases, and pulses |

<a id="compiler"></a>

## The compiler

The following files are in `src/compiler/src`.

| File | Lines | What it holds |
| --- | ---: | --- |
| `le_cb_ast.h` | 253 | The syntax tree of an HDL block |
| `le_cb_lexer.h` | 284 | Splits the code of an HDL block into words |
| `le_cb_parser.h` | 625 | Reads the code of an HDL block |
| `le_circuit_check.cpp` | 717 | Looks up all names in a circuit, and reports the ones that don't exist |
| `le_code_block.cpp` | 1,716 | Turns an HDL block into elements |
| `le_code_block.h` | 121 | Interface of the HDL compiler |
| `le_compiler_c_api.cpp` | 228 | The C interface |
| `le_compiler_core.cpp` | 4,542 | Most steps: variables, order, places, instructions, states, checks, and chunks |
| `le_compiler_core.h` | 358 | Interface of the compiler core |
| `le_disasm_core.cpp` | 941 | Makes the listing |
| `le_disasm_core.h` | 89 | Interface of the disassembler |
| `le_element_registry.cpp` | 262 | The table of all element types |
| `le_element_registry.h` | 140 | What the table says about each type |
| `le_event_recorder.cpp` | 526 | Finds the signals to record, and writes the settings into the program |
| `le_event_recorder.h` | 121 | Interface of it |
| `le_formula.cpp` | 183 | Works out formulas |
| `le_formula.h` | 33 | Interface of the formulas |
| `le_json.h` | 656 | Reads and writes JSON |
| `le_optimizer.cpp` | 1,400 | The passes of the optimizer |
| `le_optimizer.h` | 193 | Interface of the optimizer |
| `le_register_allocator.h` | 246 | Shares places for intermediate results |

The following files are in `src/compiler/include`. The folder `src/compiler/tools` has the small program around them.

| File | Lines | What it holds |
| --- | ---: | --- |
| `le_compile_driver.h` | 317 | Options of `le compile` |
| `le_compiler.h` | 280 | The C interface of the compiler |
| `le_compiler_options.h` | 121 | Options for optimization and format |
| `le_compiler_types.h` | 120 | Results of a compilation |

<a id="cli"></a>

## The command-line tool

`src/cli/commands` has one file for each [subcommand](B-commands.md), such as `cmd_upload.cpp`. `src/cli/comms` has the other end of the serial port: `le_host_comms.c` builds and reads packets, and `le_serial_win.c` and `le_serial_posix.c` open the port.

<a id="rest"></a>

## Everything else

| Folder | What it holds |
| --- | --- |
| `src/hal` | `le_hal_sim.c`, the simulated board. The tests and `le sim` use it. |
| `ports/stm32`, `ports/rp2040` | A port and a profile for each family |
| `ports/template` | A port to start from, with the main loop |
| `tools/firmware` | Checks of the feature switches and the board profiles |
| `.github/workflows` | What GitHub does on each change: the tests, the firmware, and the website |
| `tools/compiler` | The Python interface to the compiler, the disassembler, and board profiles |
| `tools/sim` | The program `le_sim` |
| `examples/custom_nodes` | A board with its own nodes, and a circuit that uses them |
| `tests` | [The suites](17-build-test-extend.md#test) |
| `tests/element_fixtures` | One circuit for each element |
| `tests/pico_stub` | A simulated flash and USB port, to test the port for the Pico |
| `docs` | Documents for single topics |
| `docs/guide` | This guide |
