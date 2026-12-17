from kit import AMBER, BLUE, GREEN, INK, RED, SOFT, TEAL, VIOLET, Figure

# From a circuit to a pin
f = Figure(670, 250)
f.group(8, 8, 318, 120, "On your computer")
f.group(8, 142, 654, 100, "On the microcontroller")
f.box(22, 46, 120, 58, "Circuit", "JSON: elements\nand nets", BLUE)
f.box(190, 46, 122, 58, "Compiler", "checks, optimizes,\nwrites bytes", BLUE)
f.arrow((142, 75), (188, 75))
f.box(370, 46, 130, 58, "Program", ".lebin file", AMBER)
f.arrow((312, 75), (368, 75))
f.box(370, 172, 130, 54, "Virtual machine", "one scan at a time", GREEN)
f.arrow((435, 104), (435, 170), label="upload")
f.box(196, 172, 130, 54, "Process image", "every signal value", GREEN)
f.arrow((368, 199), (328, 199), both=True)
f.box(22, 172, 130, 54, "Port", "pins, clock, flash,\nserial", VIOLET)
f.arrow((194, 199), (154, 199), both=True)
f.box(544, 172, 108, 54, "Custom nodes", "your own C", VIOLET)
f.arrow((500, 199), (542, 199), both=True)
f.save("02-flow")

# What is in the runtime
f = Figure(670, 262)
f.box(10, 10, 650, 42, "Your main loop", "reads the inputs, runs a scan when it's due, writes the outputs, and serves the serial port", SOFT)
f.group(10, 64, 650, 130, "The runtime, in C")
for x, t, d in ((24, "Loader", "checks and unpacks\na program"), (182, "Virtual machine", "runs the\ninstructions"), (340, "Storage", "program slots and\nretained values"),
                (498, "Comms and CLI", "packets and a\ntext terminal")):
    f.box(x, 88, 146, 46, t, d, BLUE, size=11.5)
f.box(24, 144, 620, 38, "Static memory", "a workspace of fixed size, with no malloc", TEAL, size=11.5)
f.box(10, 208, 650, 44, "Hardware abstraction layer", "a table of functions that your port fills in: pins, ADC and DAC, time, UART, flash, I2C, and SPI", VIOLET)
for x in (97, 255, 413, 571):
    f.arrow((x, 194), (x, 206), both=False)
f.save("02-layers")
