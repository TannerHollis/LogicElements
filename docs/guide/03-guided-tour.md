# Guided tour

This chapter builds one useful circuit and follows it from the idea to a run. You see each tool once, without the details. Later chapters come back to every step.

> **In this chapter:** You learn how to do the following:
>
> - Read a circuit file.
> - Compile it, and look at the result.
> - Run it, and watch it react.

## The task

A pump has a START button, a STOP button, and a sensor for the motor current. It needs to do the following:

- Start when someone presses START, and keep running after the button is released.
- Stop when someone presses STOP.
- Stop when the current stays above 120 A for two seconds, and light an alarm lamp.
- Keep the lamp on until the next start.

The following figure shows a circuit that does this.

![The pump circuit: current and limit go to a comparison, then to a timer. The timer sets an alarm latch, and together with STOP resets the run latch. START sets the run latch and resets the alarm.](figures/03-circuit.svg "The pump circuit")

Read it from left to right. `HIGH` compares the current with the limit. `OVERLOAD` is a timer that turns on when its input has been on for two seconds. `HALT` is on if either the timer or
STOP is on. `RUN` is a latch: START sets it, `HALT` resets it, and in between it remembers.

## Read the circuit file

The file `docs/guide/examples/pump.json` says the same in text. Each box is an element, as in the following excerpt:

```json
{ "name": "AMPS",     "type": "ANALOGINPUT", "channel": 0, "mode": "scaled",
  "raw_min": 0, "raw_max": 4095, "scale_min": 0.0, "scale_max": 200.0 },
{ "name": "HIGH",     "type": "CMP_GT" },
{ "name": "OVERLOAD", "type": "TON", "preset": "%TRIP_DELAY_S% * 1000" },
{ "name": "RUN",      "type": "RS" }
```

Each wire is a net. A net has one output and any number of inputs. The following one connects START to both latches:

```json
{ "output": { "name": "START", "port": "out" },
  "inputs": [ { "name": "RUN", "port": "set" }, { "name": "ALARM", "port": "reset" } ] }
```

`%TRIP_DELAY_S%` is a variable. The top of the file sets it to 2.0, so the timer gets 2000 ms.

## Compile it

If you haven't built the tools yet, follow [Run the examples](01-about-this-guide.md#run-the-examples) first. Then compile the circuit with the following command:

```powershell
build/guide/tools/le.exe compile docs/guide/examples/pump.json -o build/pump.lebin
```

The compiler reports how large the program is:

```output
[INFO] Optimization stats: 0 instructions eliminated, 0 registers eliminated.
[OK] Compiled 8 instructions into 293 bytes -> build/pump.lebin
```

Eleven elements became eight instructions. START, STOP, and the constant need none, because they're places in memory, and each of the other eight elements needs one. To see them, use the disassembler:

```powershell
build/guide/tools/le.exe disasm build/pump.lebin
```

The middle of its output lists the instructions, in the order in which every scan runs them:

```output
[0000]  SCALE_F        #0        %AIN[0]      SCL[0]       -> %F[1]
[0001]  CMP_GT         0x00      %F[1]        %F[0]        -> %B[2]
[0002]  TON            #0        %B[2]        -            -> %B[2]
[0003]  SR             0x00      %B[2]        %DIN[0]       -> %B[1]
[0004]  OR             0x00      %DIN[1]       %B[2]        -> %B[2]
[0005]  MOVE           0x00      %B[1]        -            -> %DOUT[1]
[0006]  RS             0x00      %DIN[0]       %B[2]        -> %B[0]
[0007]  MOVE           0x00      %B[0]        -            -> %DOUT[0]
```

Names such as `%AIN[0]`, `%DIN[1]`, and `%DOUT[0]` are pins, and `%B` and `%F` are places in memory, for bits and for numbers. [Chapter 8](08-scan-cycle.md#image) describes them all.

The first line scales the reading of the sensor to amperes, and stores it in `%F[1]`. The second one compares it with `%F[0]`, which holds 120. In `%B[2]` you can see the compiler save memory:
three signals use it one after the other, because none of them is needed any longer when the next one arrives.

<a id="run"></a>

## Run it

The script `ch03_pump.py` plays the part of the people and the pump. The following excerpt raises the current and waits for the circuit to react:

```python
amps(150)
trip = bench.run_until("%DOUT0", False)
show(f"150 A: stopped after {trip:.2f} s")
```

The whole script prints the following:

```output
  0.00 s  power on                   pump=0  alarm=0
  0.10 s  START pressed for 0.1 s    pump=1  alarm=0
  1.10 s  80 A for 1 s               pump=1  alarm=0
  3.11 s  150 A: stopped after 2.01 s pump=0  alarm=1
  4.11 s  0 A for 1 s                pump=0  alarm=1
  4.12 s  START pressed again        pump=1  alarm=0
```

The pump keeps running after the button, ignores 80 A, stops after two seconds of 150 A, and keeps its alarm until the next start. STOP is left for you to try. The following figure shows a similar run as signals over time.

![Signals over five seconds. The pump starts with the button. The current goes above the limit, and two seconds later the pump stops and the lamp comes on. A second press starts the pump and clears the lamp.](figures/03-run.svg "A run of the pump circuit, recorded at each scan")

> **Note:** The pump stopped after 2.01 s instead of 2.00 s. The circuit runs 100 times per second, and the timer starts to count in the first scan that sees the high current. From then on it needs 2 s, so the
> total is one scan longer. [Timers](11-timers-and-control.md#timers) has the details.

## Change it

A delay of two seconds might be too short for a large motor. Set `TRIP_DELAY_S` to 5.0 in the file, and compile again. The instructions stay the same, and the file has the same size. Only the setting of the timer changes, and
[chapter 6](06-compiler.md#example-settings) shows you where it is.

> **Try it:** Press STOP and START at the same time. Which one wins? Look at the type of `RUN`, predict the answer, and check it by setting `%DIN0` and `%DIN1` in a copy of the script.

## What to remember

- A circuit file lists elements and nets.
- `le compile` writes the program, and `le disasm` shows what is in it.
- The same instructions run in every scan. Latches and timers remember values from one scan to the next.

Next, [Circuits and elements](04-circuits-and-elements.md) describes the circuit file in full.
