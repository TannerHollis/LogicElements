<div align="center">

# LogicElements

**Draw the logic. Compile it. Change what a microcontroller does without touching its firmware.**

A compiler and a small C runtime for control logic, from pump interlocks to protective relays.

[Guided tour](docs/guide/03-guided-tour.md) &nbsp;·&nbsp; [Get started](#get-started) &nbsp;·&nbsp; [Guide](docs/guide/README.md) &nbsp;·&nbsp; [Element reference](docs/guide/A-elements.md)

<br>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/circuit-dark.svg">
  <img src="docs/images/circuit-light.svg" alt="Function block diagram of a pump. The current is compared with a limit of 120 A. After a 2 s timer, it stops the pump and turns on the lamp. START and STOP are the buttons.">
</picture>

</div>

## The circuit is data

Describe gates, timers, and relays in a JSON file. The compiler turns them into a program of a few hundred bytes, and the runtime on the microcontroller runs it at a fixed rate. To change the logic, upload a new program. The firmware stays as it is.

The pump at the top takes eight instructions:

```text
SCALE_F   %AIN[0]  SCL[0]   ->  %F[1]
CMP_GT    %F[1]    %F[0]    ->  %B[2]
TON       %B[2]             ->  %B[2]
SR        %B[2]    %IN[0]   ->  %B[1]
OR        %IN[1]   %B[2]    ->  %B[2]
MOVE      %B[1]             ->  %OUT[1]
RS        %IN[0]   %B[2]    ->  %B[0]
MOVE      %B[0]             ->  %OUT[0]
```

## From interlocks to relays

<table>
  <tr>
    <td width="50%" valign="top">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="docs/images/curve-dark.svg">
        <img src="docs/images/curve-light.svg" alt="Trip times of the runtime on the curve of an inverse-time overcurrent relay.">
      </picture>
      <br><b>Time overcurrent</b><br>
      IEC and IEEE curves. The line is the formula, and each cross is a trip time of the real runtime.
    </td>
    <td width="50%" valign="top">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="docs/images/zone-dark.svg">
        <img src="docs/images/zone-light.svg" alt="Decisions of a distance element inside and outside its circular zone.">
      </picture>
      <br><b>Distance zones</b><br>
      A mho circle on the impedance plane, tested point by point.
    </td>
  </tr>
</table>

There are also filters, counters, PID control, phasors, and differential protection.

## Write logic as code

Some logic is clearer in text. This block turns heating on below 19 degrees and off above 21, and remembers its state in between:

```c
reg bool heat = false;
if (t < 19.0) { heat = true; }
if (t > 21.0) { heat = false; }
on = heat;
```

It compiles to six instructions, next to the elements that you draw. [HDL blocks](docs/guide/05-hdl-blocks.md) explains how.

## Built for small controllers

- **No dynamic memory.** A program fits into a workspace of fixed size, or the board refuses it.
- **A time budget for every scan.** The compiler estimates how long a scan takes on your board, and stops if that's longer than its period.
- **Checks before it runs.** Each part of a program has a checksum, and you can sign programs with Ed25519.

## Get started

You need CMake 3.15 or later, and a compiler for C99 and C++17. In the folder of the repository, run the following commands in PowerShell:

```powershell
cmake -S . -B build
cmake --build build --config Release
.\build\Release\le.exe compile docs/guide/examples/pump.json -o build/pump.lebin
.\build\Release\le.exe disasm build/pump.lebin
```

You now have the program from the picture at the top. To see it run, follow the [guided tour](docs/guide/03-guided-tour.md).

To bring the runtime to your own hardware, start with [Port a board](docs/guide/13-port-a-board.md).

## Learn more

| If you want to | Read |
| --- | --- |
| Understand how LogicElements works, from the circuit to the bytes | [The guide](docs/guide/README.md), or its [PDF](docs/guide/LogicElements-Guide.pdf) |
| Follow one complete project | [Full walkthrough](docs/guide/18-full-walkthrough.md) |
| Look up an element, a command, or a status code | [Elements](docs/guide/A-elements.md), [commands](docs/guide/B-commands.md), [status codes](docs/guide/D-instructions.md#status) |
| Build, test, or extend LogicElements | [Build, test, and extend](docs/guide/17-build-test-extend.md) |
| Go deeper into one topic | [Documents in this repository](docs/guide/F-sources.md#documents-in-this-repository) |
| Know what doesn't work | [Limits and known problems](docs/guide/19-limits.md) |

LogicElements is available under the MIT license.

> [!IMPORTANT]
> LogicElements isn't a certified safety controller or protective relay, and the numbers in the guide come from a computer and not from a microcontroller. In this version, compile with `--no-cse`, because the optimizer can otherwise merge two different elements. Before a circuit controls something real, read [Limits and known problems](docs/guide/19-limits.md).
