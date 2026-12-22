# HDL blocks

Some logic is awkward to draw. An `HDL_BLOCK` lets you write it as a few lines of code. *HDL* stands for hardware description language, and the name is a hint: the code doesn't run line by line. It describes a circuit, and the
compiler turns it into the same elements that you could have drawn.

> **In this chapter:** You learn the following:
>
> - How to write a block, and connect it.
> - What the difference between a wire and a register is.
> - What an `if` costs, and why loops have a fixed length.

## Write a block

The following element turns the moment when a signal comes on into a pulse that is one scan long:

```json
{ "name": "EDGE", "type": "HDL_BLOCK",
  "inputs":  [ { "name": "signal", "type": "bool" } ],
  "outputs": [ { "name": "pulse",  "type": "bool" } ],
  "code": "reg bool before = false; pulse = signal && !before; before = signal;" }
```

The names under `inputs` and `outputs` become the ports for your nets. With one statement per line, the code reads as follows:

```hdl
reg bool before = false;
pulse = signal && !before;
before = signal;
```

The compiler makes two instructions from it. No trace of the block is left at run time:

```output
[0000]  AND            ~B        %DIN[0]       %B[0]        -> %DOUT[0]
[0001]  MOVE           0x00      %DIN[0]       -            -> %B[0]
```

The `~B` means that `AND` inverts its second input. So the first line is `signal && !before`, and the second one stores the signal for the next scan. The script `ch05_hdl.py` feeds it six scans:

```output
signal 0 1 1 1 0 1
pulse  0 1 0 0 0 1
```

<a id="registers"></a>

## Wires and registers

A variable is a *wire* unless you say otherwise. It has a value within one scan, and forgets it. A variable that you declare with `reg` is a *register*. It keeps its value from one scan to the next, and starts with the value in its declaration.

A register forgets its value in a power cycle and starts again from its declaration. To keep it, as for a lockout, write `retain` before `reg`: `retain reg bool locked = false;`. The board then saves it as a [retained value](14-storage-and-swaps.md#retained).

> **Key idea:** When code reads a register, it gets the value from the end of the previous scan. An assignment to a register takes effect at the end of the current scan, wherever it stands in the code.

This is how flip-flops work in hardware, and it has a consequence that surprises programmers. Consider the following code:

```hdl
reg float s0 = 0.0;
reg float s1 = 0.0;
s0 = x;
s1 = s0;
y = s1;
```

In C, `y` would equal `x`. Here, each register adds a delay of one scan, as the following figure shows.

![Three scans with the values of x, s0, s1, and y. A value moves one register further in each scan.](figures/05-registers.svg "A value moves through two registers")

The compiler gets this effect by putting the instructions in reverse order, so that each register is read before it's overwritten:

```output
[0000]  MOVE_F         0x00      %F[1]        -            -> %AOUT[0]
[0001]  MOVE_F         0x00      %F[0]        -            -> %F[1]
[0002]  MOVE_F         0x00      %AIN[0]      -            -> %F[0]
```

A run with rising input shows the delay of two scans:

```output
x 10 20 30 40 50
y 0 0 10 20 30
```

## Conditions

The virtual machine can't jump, so an `if` can't skip code. The compiler works out both sides, and a *multiplexer*, the element `MUX`, picks one of them. The following figure shows it for one line of a thermostat.

![The condition becomes a comparison. Its result selects between the old value of heat and true.](figures/05-mux.svg "An if becomes a comparison and a multiplexer")

The whole thermostat turns heating on below 19 degrees and off above 21, and keeps its state in between:

```hdl
reg bool heat = false;
if (t < 19.0) { heat = true; }
if (t > 21.0) { heat = false; }
on = heat;
```

It takes six instructions, and behaves as follows. Each temperature lasts for two scans, because the output shows the register from the scan before:

```output
t  18 20 22 20 18 20
on  1  1  0  0  1  1
```

At 20 degrees, the output is 1 the first time and 0 the second time. The register makes the difference.

If you assign a variable in only one branch of an `if`, and it isn't a register, the old value has to come from somewhere. The compiler then warns about an *inferred latch*. Declare the variable with `reg` if you want it to remember, or
assign it in both branches.

> **Note:** Both sides of an `if` cost time in every scan. That's the price of a scan whose length doesn't depend on the signals.

## Loops and functions

A `for` loop needs bounds that the compiler can work out. It then writes the body once per turn. A loop of eight turns costs eight times its body, in every scan. `while` isn't available.

A function that you define in a block is copied to each place that calls it. It can't call itself.

The following functions are built in: `abs`, `min`, `max`, `clamp`, `sqrt`, `sin`, `cos`, `tan`, and `atan2`. For phasors, there are `complex(real, imag)` and `polar2complex(size, angle)`, and the parts `.real`, `.imag`, `.mag`, and `.angle`. You can mix complex values and numbers, as in `3.0 * i_a`: the number then has no imaginary part.

The [HDL block guide](../HDL_BLOCK_GUIDE.md) has the full grammar and more examples, such as filters, counters, and a limiter for slopes.

## Choose between a block and elements

Both give the same kind of program, so choose the one that is clearer to read:

- Use **elements** for interlocks, latches, and timers, which people check on a drawing.
- Use a **block** for formulas, for state machines, and for anything with more than a few multiplexers.
- Use a [custom node](16-custom-nodes.md) for hardware, or for work that needs loops whose length depends on data.

## What to remember

- An HDL block is a circuit in text. The compiler turns it into ordinary elements.
- A wire forgets its value after the scan. A register keeps it, and shows a new value one scan later.
- `if` becomes a multiplexer, and loops are written out, so a scan always takes the same path.

Next, [The compiler](06-compiler.md) shows how elements become instructions.
