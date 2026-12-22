# Glossary

This appendix explains the terms and abbreviations of the guide. Each entry links to the chapter that uses it most.

## Device numbers

The numbers come from a standard list of protection functions. The following ones appear in the names of elements:

| Number | Function | Element |
| --- | --- | --- |
| 21 | Distance | `DISTANCE_21`, `DIST_21` |
| 50BF | Breaker failure | `BREAKER_FAILURE_50BF` |
| 51 | Overcurrent with delay | `OVERCURRENT_51` |
| 67 | Directional overcurrent | `DIRECTIONAL_67` with `OVERCURRENT_51` |
| 79 | Reclosing | `RECLOSE_79` |
| 81 | Frequency | `FREQ_EST` |
| 87 | Differential | `DIFF_87` |

## Terms

| Term | Meaning | Chapter |
| --- | --- | --- |
| Abstract cycle | Unit in which the compiler counts the work of an instruction | [10](10-timing.md#budget) |
| ADC, DAC | Converter from a voltage to a number, and back | [13](13-port-a-board.md#hal) |
| Alias | Name of up to seven characters that the board can look up | [4](04-circuits-and-elements.md#aliases) |
| Bench | The small library that runs the examples on a computer | [1](01-about-this-guide.md#run-the-examples) |
| Block call | Instruction with a list of inputs and outputs | [6](06-compiler.md#instruction) |
| Board profile | File with the limits of a board, for the compiler | [6](06-compiler.md#profile) |
| Chunk | Part of a program file with a name and a checksum | [9](09-program-file.md#chunks) |
| Circuit | The JSON file with elements and nets | [4](04-circuits-and-elements.md) |
| CRC | Cyclic redundancy check, a checksum that finds damage | [9](09-program-file.md#checks) |
| Custom node | Element whose work is done by your function in C | [16](16-custom-nodes.md) |
| Disassembler | Tool that shows the instructions in a program | [3](03-guided-tour.md) |
| Ed25519 | Method for signatures with a secret and a public key | [9](09-program-file.md#sign) |
| Element | One box of a circuit, such as a gate or a timer | [4](04-circuits-and-elements.md) |
| HAL | Hardware abstraction layer, the table of functions in a port | [13](13-port-a-board.md#hal) |
| HDL | Hardware description language, for blocks of code | [5](05-hdl-blocks.md) |
| Latch | Element that remembers a bit | [3](03-guided-tour.md) |
| Loader | Part of the runtime that checks a program and puts it into memory | [9](09-program-file.md#checks) |
| Mho | Zone in the shape of a circle through the origin | [12](12-protection.md#distance) |
| Multiple of pickup | Current divided by the setting `pickup` | [12](12-protection.md#overcurrent) |
| Multiplexer | Element that passes on one of two inputs | [5](05-hdl-blocks.md#conditions) |
| Multi-rate | Running some instructions less often | [10](10-timing.md#multi-rate) |
| Net | Wire from one output to one or more inputs | [4](04-circuits-and-elements.md) |
| NVRAM | Memory that keeps its content without power | [14](14-storage-and-swaps.md#retained) |
| Opcode | Number that says what an instruction does | [6](06-compiler.md#instruction) |
| Operate current | Size of the sum of all currents into a zone | [12](12-protection.md#differential) |
| Period | Time between the starts of two scans | [8](08-scan-cycle.md#scan) |
| Phasor | Size and angle of a sine wave, as one complex number | [12](12-protection.md#phasors) |
| Pickup | Current above which a relay begins to time | [12](12-protection.md#overcurrent) |
| PID | Controller with a proportional, an integral, and a derivative part | [11](11-timers-and-control.md#pid) |
| PLC | Programmable logic controller | [2](02-at-a-glance.md) |
| Port | The code for one board. Also one input or output of an element. | [13](13-port-a-board.md), [4](04-circuits-and-elements.md) |
| Pre-trigger | Samples in a record from before the trigger | [15](15-communicate.md#records) |
| Process image | Table with the values of all signals | [8](08-scan-cycle.md#image) |
| Program | The compiled circuit, a `.lebin` file | [9](09-program-file.md) |
| Record | Values of signals from many scans around a trigger | [15](15-communicate.md#records) |
| Register | Place for a value. In an HDL block, a variable that lasts over scans. | [8](08-scan-cycle.md#regions), [5](05-hdl-blocks.md#registers) |
| Restraint current | Sum of the sizes of all currents into a zone | [12](12-protection.md#differential) |
| Retained | Kept when the power goes off | [14](14-storage-and-swaps.md#retained) |
| RMS | Root mean square, the effective value of an alternating signal | [11](11-timers-and-control.md#filters) |
| Scan | One pass over all instructions | [8](08-scan-cycle.md#scan) |
| Select | Load the program in a slot from its start | [14](14-storage-and-swaps.md#swap) |
| Sequence of events (SER) | List of the changes of Boolean signals, each with its time | [15](15-communicate.md#changes) |
| Set | Give a signal a value once from outside | [8](08-scan-cycle.md#set) |
| Slot | Place for one program in storage | [14](14-storage-and-swaps.md#slots) |
| State image | Starting state of all timers, filters, and relays, with their settings | [6](06-compiler.md#settings) |
| Swap | Replace the program between two scans, and keep the state | [14](14-storage-and-swaps.md#swap) |
| Time dial | Factor for the trip time of an overcurrent element | [12](12-protection.md#overcurrent) |
| Virtual machine | Part of the runtime that runs the instructions | [8](08-scan-cycle.md) |
| Workspace | The fixed memory for signals and states | [8](08-scan-cycle.md#image) |
| XMODEM | Old and simple way to send a file through a terminal | [15](15-communicate.md#terminal) |
