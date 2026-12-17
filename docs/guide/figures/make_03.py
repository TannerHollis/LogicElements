from kit import AMBER, BLUE, GREEN, INK, LINE, RED, SOFT, TEAL, VIOLET, Figure  # first, because it finds the examples
from bench import Bench, compile_file


def pump_circuit(f: Figure, x: float, y: float) -> None:
    """The sample circuit, 650 by 250."""
    at = lambda px, py: (x + px, y + py)
    amps = f.element(*at(0, 0), "AMPS", "ANALOGINPUT", "", "out", TEAL)
    limit = f.element(*at(0, 62), "MAX_AMPS", "CONSTANT", "", "out", TEAL)
    stop = f.element(*at(0, 124), "STOP", "DIGITALINPUT", "", "out", TEAL)
    start = f.element(*at(0, 186), "START", "DIGITALINPUT", "", "out", TEAL)
    high = f.element(*at(134, 18), "HIGH", "CMP_GT", "a b")
    timer = f.element(*at(262, 18), "OVERLOAD", "TON", "in")
    halt = f.element(*at(310, 108), "HALT", "OR", "a b")
    alarm = f.element(*at(436, 18), "ALARM", "SR", "set reset")
    run = f.element(*at(436, 150), "RUN", "RS", "set reset")
    lamp = f.element(*at(558, 18), "LAMP", "DIGITALOUTPUT", "in", "", GREEN)
    pump = f.element(*at(558, 150), "PUMP", "DIGITALOUTPUT", "in", "", GREEN)
    f.wire(amps["out>"], high["a"])
    f.wire(limit["out>"], high["b"])
    f.wire(high["out>"], timer["in"])
    f.wire(timer["out>"], alarm["set"])
    branch = (x + 378, timer["out>"][1])
    f.dot(*branch, SOFT, 2.6)
    f.line(branch, (branch[0], y + 92), (x + 292, y + 92), (x + 292, halt["b"][1]), halt["b"], color=SOFT, width=1.4)
    f.wire(stop["out>"], halt["a"], x + 270)
    f.wire(halt["out>"], run["reset"], x + 418)
    f.line(start["out>"], (x + 406, start["out>"][1]), (x + 406, run["set"][1]), run["set"], color=SOFT, width=1.4)
    f.dot(x + 406, run["set"][1], SOFT, 2.6)
    f.line((x + 406, run["set"][1]), (x + 406, alarm["reset"][1]), alarm["reset"], color=SOFT, width=1.4)
    f.wire(alarm["out>"], lamp["in"])
    f.wire(run["out>"], pump["in"])


def pump_run() -> dict[str, list[tuple[float, float]]]:
    """The run of the guided tour, recorded at each scan."""
    bench = Bench(compile_file("pump.json"))
    seen: dict[str, list[tuple[float, float]]] = {"START": [], "amps": [], "PUMP": [], "LAMP": []}
    amps = 0.0
    while bench.seconds < 5.2:
        t = bench.seconds
        if t < 0.5:
            amps = 0
        elif t < 1.5:
            amps = 80
        elif bench["%OUT0"] and t < 4.4:
            amps = 150
        else:
            amps = 0 if t < 4.4 else 80
        bench["%IN0"], bench["%AIN0"] = 0.4 <= t < 0.5 or 4.4 <= t < 4.5, amps / 200 * 4095
        bench.step()
        for name, value in (("START", bench["%IN0"]), ("amps", amps), ("PUMP", bench["%OUT0"]), ("LAMP", bench["%OUT1"])):
            seen[name].append((bench.seconds, float(value)))
    return seen


def traces(f: Figure, x: float, y: float, w: float, end: float, rows: list[tuple[str, list[tuple[float, float]], float, str]], h: float = 34, step: float = 52) -> None:
    """Signals under each other, over the same time."""
    place = lambda t: x + w * t / end
    for s in range(int(end) + 1):
        f.line((place(s), y - 4), (place(s), y + len(rows) * step - 8), color=LINE, width=1)
        f.text(place(s), y + len(rows) * step + 3, f"{s} s", 10, SOFT)
    for i, (name, values, top, color) in enumerate(rows):
        low = y + i * step + h
        f.text(x - 12, low - h / 2, name, 11, INK, "end", bold=True)
        points = []
        for t, v in values:
            p = (place(t), low - h * v / top)
            if points and abs(points[-1][1] - p[1]) > 0.01:
                points.append((p[0], points[-1][1]))
            if len(points) > 1 and points[-1][1] == points[-2][1] == p[1]:
                points.pop()
            points.append(p)
        d = "M" + " L".join(f"{a:.1f} {b:.1f}" for a, b in points)
        f.path(d + f" L{points[-1][0]:.1f} {low} L{points[0][0]:.1f} {low} Z", "none", 0, fill=color, opacity=0.12)
        f.path(d, color, 2)


if __name__ == "__main__":
    f = Figure(670, 250)
    pump_circuit(f, 10, 8)
    f.save("03-circuit")
    run = pump_run()
    f = Figure(670, 240)
    traces(f, 84, 14, 560, 5.2, [("START", run["START"], 1, TEAL), ("Current", run["amps"], 160, AMBER), ("PUMP", run["PUMP"], 1, GREEN), ("LAMP", run["LAMP"], 1, RED)])
    y = 14 + 52 + 34 - 34 * 120 / 160
    f.line((84, y), (644, y), color=RED, width=1, dash="4 4")
    f.text(92, y - 8, "limit, 120 A", 9.5, RED, "start")
    f.save("03-run")
