# Build, test, and extend

This chapter is for work on LogicElements itself. It shows how to build everything, what the tests cover, how to use the compiler from Python, and which files you touch to add something.

> **In this chapter:** You learn how to do the following:
>
> - Build the tools and the library.
> - Run the tests, and find the one that fails.
> - Add an element.

<a id="build"></a>

## Build everything

You need CMake 3.15 or later, and a compiler for C99 and C++17. There are no other dependencies. From the top of the repository, use the following commands:

```powershell
cmake -S . -B build
cmake --build build --config Release
```

With Visual Studio, the results are in `build/Release`. The following table lists the main targets.

| Target | What it is |
| --- | --- |
| `LogicElements` | The runtime with the simulated board, as a static library |
| `LogicElementsSim` | The same with 256 KB of memory for a program, 32 analog inputs, and no limit for the time of a scan, for the simulators |
| `le_runtime` | The runtime for [firmware](13-port-a-board.md#build), compiled as a part of your own target |
| `le_compiler` | The compiler, as a shared library with a C interface |
| `le` | The command-line tool with all its [subcommands](B-commands.md) |
| `le_compile` | The same compiler as a small separate tool |
| `le_sim` | A minimal simulator |
| `test_c_runtime`, `test_compiler`, `test_host_comms`, `test_event_recorder`, `test_ser`, `test_safe_outputs`, `test_element_assembly`, `test_storage_commit_single_cache`, `test_storage_commit_zero_ram`, `test_port_storage`, `test_pico_port` | The tests |

For firmware, link `le_runtime`, as [Build the firmware](13-port-a-board.md#build) shows. Without CMake, add the files in `src/runtime/src`, the folder `src/runtime/include`, and your [port](13-port-a-board.md) to the project of your board.

<a id="test"></a>

## Run the tests

After the build, run all tests with the following command:

```powershell
ctest --test-dir build -C Release --output-on-failure
```

The suites cover the following:

| Suite | Checks | What it covers |
| --- | ---: | --- |
| `CRuntimeTests` | 1103 | Every instruction, loading, storage, packets, and the virtual machine |
| `CompilerTests` | 143 | Compiling circuits, the optimizer, HDL blocks, and error messages |
| `HostCommsTests` | 5 | Packets on the side of the computer |
| `EventRecorderTests` | 2424 | Recording signals, from the circuit to the rows that the computer reads |
| `SequenceOfEventsTests` | 383 | Listing changes, from the circuit to the entries that the computer reads, also while scans run on another thread |
| `SafeOutputsTests` | 251 | The safe values of outputs, after a stop, a failed scan, a load, and a swap, and pulses of outputs |
| `ElementAssemblyTests` | 85 | One circuit for each element, and the instruction that it has to give |
| `SimulatorCompile`, `Simulator_le`, `Simulator_le_sim` | One program | Both simulators run a program that needs more than 2 KB of memory, at its own scan rate |
| `StorageCommit_SINGLE_CACHE`, `StorageCommit_ZERO_RAM`, `StorageCommit_RAM_UPLOAD` | 15 each | Broken uploads on boards that keep their slots in flash only: the slot keeps its program |
| `BigProgram` | 17 | A program of more than 64 KB, uploaded over the packet protocol to a board with one slot of 128 KB, the upload in RAM, and the slot run from flash. A restart, and a broken upload that the running program survives. |
| `KeptValues` | 108 | Retained values, the list of changes, and records through a restart, in RAM, FRAM, and flash. The power fails at each write and each erase, and the values come back old or new, never mixed. 3000 saves spread the wear over all sectors of flash. |
| `PortStorage` | One upload to each slot | The storage of `ports/template`. Not with the Microsoft compiler, where a port can't replace the tables of the runtime. |
| `PicoPort` | 1054 power failures | Uploads, swaps, and restarts with `ports/rp2040`, and a power failure at each write to the flash. The flash and the USB port are simulated. Not with the Microsoft compiler either. |

All of them passed on Windows and Linux when this chapter was written. [Test coverage](../TEST_COVERAGE.md) has more detail, with slightly older numbers. The tests run on a computer with a simulated board. None of them tests a real clock, real pins, or real flash memory.

> **Note:** The tests don't catch the problems in [Limits and known problems](19-limits.md). When you fix one of them, start with a test that fails.

<a id="automatic"></a>

### Checks on every change

GitHub runs the tests on Windows and Linux for each pull request, and compiles the firmware. The steps are in `.github/workflows/build.yml`. You can run two of them on your computer if you have `arm-none-eabi-gcc`:

```powershell
python tools/firmware/check_switches.py
python tools/firmware/check_profiles.py
```

The first one compiles the runtime with its features switched off, one at a time and in groups. The second one compares the `le_board_config.h` of each port with its board profile. The other steps build the template, the firmware for the Pico, and the STM32 port.

<a id="python"></a>

## Use the compiler from Python

The file `tools/compiler/le_compiler.py` loads the shared library and needs no other packages. Set `PYTHONPATH` to its folder, and compile a circuit as a dictionary:

```python
import json
from le_compiler import LeCompiler

compiler = LeCompiler(opt_level=2)
program = compiler.compile(json.load(open("pump.json")))

print(len(program), "bytes,", compiler.instruction_count, "instructions")
print(compiler.disassembly_text)
```

`compile` raises an error with the message of the compiler if the circuit is refused. The attribute `disassembly_text` has the listing, and `abstract_cycles` the number for the [time budget](10-timing.md#budget).

This is useful to generate circuits, such as 12 feeders with the same eight elements each.

To run a program as well, use the class `Bench` from `docs/guide/examples/bench.py`. It gives you control over the clock, so a test of a timer of one hour takes a moment.

## Add an element

Before you write C, check whether an [HDL block](05-hdl-blocks.md) or a [custom node](16-custom-nodes.md) is enough. Neither needs a change in the runtime.

If the element belongs into LogicElements itself, go through these steps:

1. **Give it a number.** In `src/runtime/include/le_opcode_defs.h`, replace one of the reserved entries. For an element with more than two inputs or one output, add a function number instead.
2. **Give it a state,** if it remembers something. Add a structure in `le_elements.h`, and a line in `le_blocks.def`.
3. **Run it.** Add a case in `le_opcodes.c`. Filters have their code in `le_eval_dsp.h`, and relays in `le_eval_relay.h`.
4. **Register it.** In `src/compiler/src/le_element_registry.cpp`, add a line with its name, instruction, type of output, and cost. In `le_circuit_check.cpp`, add its ports and properties. Without this line, the compiler refuses every net to the element.
5. **Set its properties.** In `le_compiler_core.cpp`, fill in the structure from the JSON.
6. **Show it.** Check that `le_disasm_core.cpp` prints it in a readable form.
7. **Test it.** Add a circuit in `tests/element_fixtures`, and a test of its behavior in `tests/test_c_runtime.c`.

> **Important:** The structure in step 2 is part of the file format. The compiler writes it, and the board copies it. If you change an existing one, old programs get wrong settings, so raise the version of the format as well.

## Change this guide

The guide is in `docs/guide`, with one Markdown file per chapter. The [README of the guide](README.md) describes how to write, draw the figures, and build the PDF and the website. If you change something that an example prints, run the script in `examples` again, and copy the new output into the chapter.

## What to remember

- CMake builds the runtime, the compiler, the tools, and the tests, without other dependencies.
- The tests run on a computer. They say nothing about a port.
- From Python, you can generate, compile, and run circuits.
- A new element touches seven places. Often an HDL block or a custom node is enough.

Next, [Full walkthrough](18-full-walkthrough.md) uses everything on one project.
