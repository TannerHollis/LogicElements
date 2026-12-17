"""Draws the pictures of the README, in a light and a dark version: ink on the page, and one color for what the runtime did."""
import cmath
import math
import re
from pathlib import Path

import kit  # before the others, because it finds the examples
from kit import Figure, n
import ch12_protection as ch

IMAGES = Path(__file__).resolve().parents[2] / "images"
INK, FAINT, MARK = "#1f2328", "#afb8c1", "#b3261e"
DARK = {INK: "#d1d7e0", FAINT: "#59636e", MARK: "#ff8a80"}
Figure.back = ""  # the page shows through


def publish(f: Figure, name: str) -> None:
    f.save(name)
    made = Path(kit.__file__).parent / f"{name}.svg"
    svg = made.read_text(encoding="utf-8").replace("Segoe UI, sans-serif", "Arial, Helvetica, sans-serif")
    made.unlink()
    (IMAGES / f"{name}-light.svg").write_text(svg, encoding="utf-8", newline="\n")
    (IMAGES / f"{name}-dark.svg").write_text(re.sub("|".join(DARK), lambda m: DARK[m[0]], svg), encoding="utf-8", newline="\n")


# --- The pump, as a function block diagram

def block(f: Figure, x: float, y: float, name: str, kind: str, ports: tuple[str, ...], w: float = 76) -> None:
    """A block whose first input and output are at y, with its name above it."""
    h = 28 + 24 * len(ports)
    f.add(f'<rect x="{n(x)}" y="{n(y - 36)}" width="{n(w)}" height="{n(h)}" fill="none" stroke="{INK}" stroke-width="1.2"/>')
    f.text(x + w / 2, y - 46, name, 12, INK)
    f.text(x + w / 2, y - 22, kind, 12, INK, bold=True)
    for i, port in enumerate(ports):
        f.text(x + 6, y + 24 * i, port, 11, INK, "start")


def wire(f: Figure, *points: tuple[float, float]) -> None:
    f.line(*points, color=INK, width=1.2)


f = Figure(760, 270)
for y, name in ((62, "AMPS"), (86, "MAX_AMPS = 120"), (222, "STOP"), (252, "START")):
    f.text(112, y, name, 12, INK, "end")
block(f, 160, 62, "HIGH", "CMP_GT", ("a", "b"))
block(f, 290, 62, "OVERLOAD", "TON", ("in", ""))
f.text(328, 86, "2 s", 11, INK)
block(f, 430, 198, "HALT", "OR", ("", ""))
block(f, 576, 62, "ALARM", "SR", ("set", "reset"))
block(f, 576, 174, "RUN", "RS", ("set", "reset"))
wire(f, (118, 62), (160, 62))
wire(f, (118, 86), (160, 86))
wire(f, (236, 62), (290, 62))
wire(f, (366, 62), (576, 62))
wire(f, (398, 62), (398, 198), (430, 198))
wire(f, (118, 222), (430, 222))
wire(f, (506, 198), (576, 198))
wire(f, (118, 252), (544, 252), (544, 86), (576, 86))
wire(f, (544, 174), (576, 174))
for at in ((398, 62), (544, 174)):
    f.dot(*at, INK, 2.8)
for y, name in ((62, "LAMP"), (174, "PUMP")):
    wire(f, (652, y), (694, y))
    f.text(700, y, name, 12, INK, "start")
publish(f, "circuit")


# --- Plots with two axes and no grid

class Plot:
    def __init__(self, f: Figure, xs: tuple[float, float], ys: tuple[float, float], xticks: list[float], yticks: list[float], xlabel: str, ylabel: str,
                 log: bool = False) -> None:
        self.f, self.xs, self.ys, self.log = f, xs, ys, log
        f.line((56, 30), (56, 310), (416, 310), color=INK, width=1)
        for v in xticks:
            x = self.at(v, ys[0])[0]
            f.line((x, 310), (x, 315), color=INK, width=1)
            f.text(x, 325, f"{v:g}".replace("-", "−"), 11, INK)
        for v in yticks:
            y = self.at(xs[0], v)[1]
            f.line((51, y), (56, y), color=INK, width=1)
            f.text(46, y, f"{v:g}".replace("-", "−"), 11, INK, "end")
        f.text(416, 346, xlabel, 12, INK, "end")
        f.text(20, 14, ylabel, 12, INK, "start")

    def at(self, vx: float, vy: float) -> tuple[float, float]:
        part = lambda v, lo, hi: math.log(v / lo) / math.log(hi / lo) if self.log else (v - lo) / (hi - lo)
        return 56 + 360 * part(vx, *self.xs), 310 - 280 * part(vy, *self.ys)


f = Figure(440, 356)
plot = Plot(f, (1, 12), (0.5, 40), [1, 1.5, 2, 3, 5, 10], [0.5, 1, 2, 5, 10, 20, 40], "current, multiple of pickup", "time to trip, s", log=True)
formula = lambda m: ch.DIAL * 13.5 / (m - 1)
first = 1 + ch.DIAL * 13.5 / 40
f.line(*(plot.at(m, formula(m)) for m in (first * (12 / first) ** (i / 200) for i in range(201))), color=INK, width=1.2)
for m in (1.3, 1.5, 2, 2.5, 3, 4, 5, 7, 10):
    x, y = plot.at(m, ch.feeder_trip(m)[0])
    f.line((x - 4, y - 4), (x + 4, y + 4), color=MARK, width=1.6)
    f.line((x - 4, y + 4), (x + 4, y - 4), color=MARK, width=1.6)
x, y = plot.at(2.5, formula(2.5))
f.text(x + 16, y - 12, "IEC very inverse, time dial 0.5", 12, INK, "start")
publish(f, "curve")

f = Figure(440, 356)
plot = Plot(f, (-5.5, 7.64), (-1.2, 9.02), [-4, -2, 0, 2, 4, 6], [0, 2, 4, 6, 8], "R, Ω", "X, Ω")
middle, reach = cmath.rect(4, math.radians(75)), cmath.rect(8, math.radians(75))
for i in range(-10, 15):
    for j in range(-2, 18):
        z = complex(i / 2, j / 2)
        hit = ch.trips(ch.MHO, 5 * z, 5) if z else True
        f.dot(*plot.at(z.real, z.imag), MARK if hit else FAINT, 2 if hit else 1.3)
f.circle(*plot.at(middle.real, middle.imag), 4 * 280 / 10.22, INK, 1.2)
f.line(plot.at(0, 0), plot.at(reach.real, reach.imag), color=INK, width=1.2)
publish(f, "zone")
