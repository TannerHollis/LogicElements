import cmath
import math

from kit import AMBER, BLUE, GREEN, INK, RED, SOFT, TEAL, VIOLET, Axes, Figure  # first, because it finds the examples
import ch12_protection as ch


def feeder_circuit(f: Figure, x: float, y: float) -> None:
    """The feeder relay, 650 by 190."""
    sample = f.element(x, y, "SAMPLE", "ANALOGINPUT", "", "out", TEAL, 84)
    phasor = f.element(x + 112, y, "CURRENT", "PHASOR_1P", "sample", "phasor", w=100)
    oc = f.element(x + 252, y, "OC51", "OVERCURRENT_51", "a", w=104)
    reset = f.element(x + 252, y + 64, "RESET", "DIGITALINPUT", "", "out", TEAL, 104)
    seal = f.element(x + 404, y, "SEAL", "SR", "set reset", w=84)
    trip = f.element(x + 540, y, "TRIP", "DIGITALOUTPUT", "in", "", GREEN, 100)
    polar = f.element(x + 252, y + 130, "POLAR", "COMPLEX2POLAR", "in", "mag", w=104)
    amps = f.element(x + 404, y + 130, "AMPS", "FLOATREGISTER", "in", "", w=100)
    f.wire(sample["out>"], phasor["sample"])
    f.wire(phasor["phasor>"], oc["a"])
    at = x + 232
    f.dot(at, phasor["phasor>"][1], SOFT, 2.6)
    f.line((at, phasor["phasor>"][1]), (at, polar["in"][1]), polar["in"], color=SOFT, width=1.4)
    f.wire(polar["mag>"], amps["in"])
    f.wire(oc["out>"], seal["set"])
    f.wire(reset["out>"], seal["reset"], x + 380)
    f.wire(seal["out>"], trip["in"])


def trip_curve(f: Figure, x: float, y: float, w: float, h: float) -> None:
    """The formula as a line, and the trips of the runtime as dots."""
    ax = f.axes(x, y, w, h, (1, 12), (0.4, 40), "Multiple of pickup", "Seconds to trip", [1, 1.5, 2, 3, 5, 10], [0.5, 1, 2, 5, 10, 20], True, True)
    hand = lambda m: ch.DIAL * 13.5 / (m - 1)
    ax.plot([(m, hand(m)) for m in (1.05 * (12 / 1.05) ** (i / 200) for i in range(201))], BLUE)
    for m in (1.3, 1.5, 2, 2.5, 3, 4, 5, 7, 10):
        seconds, _ = ch.feeder_trip(m)
        f.dot(*ax.at(m, seconds), AMBER, 4.5)


def mho(f: Figure, x: float, y: float, size: float) -> Axes:
    """Every dot is one impedance that the element saw."""
    ax = f.axes(x, y, size, size, (-4.5, 6.5), (-1.5, 9.5), "R, ohms", "X, ohms", [-4, -2, 0, 2, 4, 6], [0, 2, 4, 6, 8])
    middle = cmath.rect(4, math.radians(75))
    f.circle(*ax.at(middle.real, middle.imag), 4 * size / 11, BLUE, 2, TINTED, opacity=0.5)
    for i in range(-8, 13):
        for j in range(-2, 19):
            z = complex(i / 2, j / 2)
            hit = ch.trips(ch.MHO, 5 * z, 5) if z else True
            f.dot(*ax.at(z.real, z.imag), RED if hit else "#bdc1c6", 2.6)
    f.line(ax.at(0, 0), ax.at(*(lambda c: (c.real, c.imag))(cmath.rect(8, math.radians(75)))), color=INK, width=2)
    return ax


TINTED = "#e8f0fe"

if __name__ == "__main__":
    f = Figure(670, 206)
    feeder_circuit(f, 14, 8)
    f.save("12-feeder")

    f = Figure(670, 320)
    trip_curve(f, 62, 14, 380, 258)
    f.line((470, 50), (496, 50), color=BLUE, width=2.5)
    f.text(506, 50, "formula", 11, INK, "start")
    f.dot(483, 76, AMBER, 4.5)
    f.text(506, 76, "what the runtime did", 11, INK, "start")
    f.text(470, 118, "IEC very inverse, time dial 0.5.\nBelow 1 times the pickup it never\ntrips.", 10.5, SOFT, "start")
    f.save("12-curve")

    f = Figure(670, 290)
    ax = f.axes(62, 14, 400, 230, (0, 8), (0, 5), "Restraint: sum of the sizes, A", "Operate: size of the sum, A", [0, 1.5, 4, 6, 8], [0, 1, 2, 3, 4, 5])
    ax.plot([(0, 0.3), (1.5, ch.threshold(1.5)), (8, ch.threshold(8))], BLUE, 2.5)
    for restraint in (k / 2 for k in range(1, 17)):
        for operate in (k / 2 for k in range(0, 11)):
            if operate <= restraint:
                hit = ch.trips(ch.DIFF, (restraint + operate) / 2, -(restraint - operate) / 2)
                f.dot(*ax.at(restraint, operate), RED if hit else "#9aa0a6", 3)
    f.dot(492, 50, RED, 4)
    f.text(506, 50, "trips", 11, INK, "start")
    f.dot(492, 74, "#9aa0a6", 4)
    f.text(506, 74, "doesn't trip", 11, INK, "start")
    f.text(486, 112, "Pickup 0.3, slope 0.25 up to\na restraint of 1.5, then 0.6.", 10.5, SOFT, "start")
    f.save("12-differential")

    f = Figure(670, 340)
    mho(f, 62, 14, 280)
    f.dot(386, 50, RED, 4)
    f.text(400, 50, "trips", 11, INK, "start")
    f.dot(386, 74, "#bdc1c6", 4)
    f.text(400, 74, "doesn't trip", 11, INK, "start")
    f.line((376, 98), (394, 98), color=INK, width=2)
    f.text(400, 98, "reach: 8 ohms at 75 degrees", 11, INK, "start")
    f.save("12-mho")
