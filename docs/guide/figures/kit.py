"""Shapes for the diagrams of the guide. Each make_NN.py in this folder draws the figures of one chapter:

    from kit import Figure
    f = Figure(640, 200)
    f.box(20, 20, 140, 50, "Compiler", "writes a .lebin")
    f.arrow((160, 45), (220, 45), label="upload")
    f.save("compiler-flow")

Text can hold V_1, V_{ab} and x^2, which become subscripts and superscripts. Names such as MAX_AMPS stay as they are.
"""

from __future__ import annotations

import html
import math
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "examples"))  # so that a figure can run the bench

INK, SOFT, LINE, SHADE = "#1f2328", "#59636e", "#c4cad0", "#ececea"
RED = "#b3261e"  # for the one thing to look at, such as a trip or a limit
Point = tuple[float, float]


def n(v: float) -> str:
    return f"{v:.2f}".rstrip("0").rstrip(".")


def rich(text: str) -> str:
    """Escaped text with _ and ^ turned into shifted, smaller letters."""
    out, shift = [], 0.0
    for part in re.split(r"((?<![A-Za-z_][A-Za-z0-9'])[_^](?:\{[^}]*\}|[A-Za-z0-9+\-*]))", text):
        if len(part) > 1 and part[0] in "_^" and re.fullmatch(r"[_^](\{[^}]*\}|.)", part):
            down = 0.25 if part[0] == "_" else -0.38
            out.append(f'<tspan dy="{n(down - shift)}em" font-size="75%">{html.escape(part[1:].strip("{}"))}</tspan>')
            shift = down * 0.75  # em is now that of the full-size text
        elif part:
            move = f' dy="{n(-shift)}em"' if shift else ""
            out.append(f"<tspan{move}>{html.escape(part)}</tspan>" if move else html.escape(part))
            shift = 0.0
    return "".join(out)


class Figure:
    back = '<rect width="100%" height="100%" fill="#fff"/>\n'  # so that the text is readable on a dark page

    def __init__(self, width: float, height: float) -> None:
        self.width, self.height = width, height
        self.parts: list[str] = []
        self.heads: set[str] = set()

    # --- Basics

    def add(self, markup: str) -> None:
        self.parts.append(markup)

    def text(self, x: float, y: float, text: str, size: float = 12, color: str = INK, anchor: str = "middle", bold: bool = False,
             italic: bool = False, mono: bool = False, turn: float = 0) -> None:
        """Lines are separated by newlines; y is the middle of the first one."""
        style = (' font-weight="600"' if bold else "") + (' font-style="italic"' if italic else "")
        family = ' style="font-family:Consolas,monospace"' if mono else ""
        turned = f' transform="rotate({n(turn)} {n(x)} {n(y)})"' if turn else ""
        for i, line in enumerate(text.split("\n")):
            self.add(f'<text x="{n(x)}" y="{n(y + i * size * 1.32 + size * 0.35)}" font-size="{n(size)}" fill="{color}" '
                     f'text-anchor="{anchor}"{style}{family}{turned}>{rich(line)}</text>')

    def line(self, *points: Point, color: str = INK, width: float = 1.1, dash: str = "") -> None:
        d = "M" + " L".join(f"{n(x)} {n(y)}" for x, y in points)
        self.path(d, color, width, dash)

    def path(self, d: str, color: str = INK, width: float = 1.1, dash: str = "", fill: str = "none", opacity: float = 1) -> None:
        dashed = f' stroke-dasharray="{dash}"' if dash else ""
        shade = f' fill-opacity="{n(opacity)}"' if opacity < 1 else ""
        self.add(f'<path d="{d}" fill="{fill}"{shade} stroke="{color}" stroke-width="{n(width)}" stroke-linejoin="round"{dashed}/>')

    def head(self, at: Point, toward: float, color: str = INK, size: float = 7.5) -> None:
        """An arrowhead with its tip at a point; toward is an angle in radians."""
        x, y = at
        left, right = toward + math.pi - 0.42, toward + math.pi + 0.42
        self.add(f'<path d="M{n(x)} {n(y)} L{n(x + size * math.cos(left))} {n(y + size * math.sin(left))} '
                 f'L{n(x + size * math.cos(right))} {n(y + size * math.sin(right))} Z" fill="{color}"/>')

    def arrow(self, *points: Point, label: str = "", color: str = INK, width: float = 1.1, dash: str = "", both: bool = False,
              above: float = 10, size: float = 10.5) -> None:
        """A line with an arrowhead at its last point. The label goes above the middle of the longest part."""
        def angle(a: Point, b: Point) -> float:
            return math.atan2(b[1] - a[1], b[0] - a[0])

        def back(a: Point, b: Point) -> Point:
            return b[0] - 5 * math.cos(angle(a, b)), b[1] - 5 * math.sin(angle(a, b))

        shown = list(points)
        shown[-1] = back(points[-2], points[-1])
        if both:
            shown[0] = back(points[1], points[0])
        self.line(*shown, color=color, width=width, dash=dash)
        self.head(points[-1], angle(points[-2], points[-1]), color)
        if both:
            self.head(points[0], angle(points[1], points[0]), color)
        if label:
            a, b = max(zip(points, points[1:]), key=lambda s: math.dist(*s))
            x, y = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2
            if abs(b[0] - a[0]) < abs(b[1] - a[1]):
                self.text(x + 7, y - (label.count("\n") * size * 0.66), label, size, INK, "start")
            else:
                self.text(x, y - above - label.count("\n") * size * 1.32, label, size, INK)

    def box(self, x: float, y: float, w: float, h: float, title: str = "", detail: str = "", size: float = 12) -> None:
        """A plain box with a title and, under it, smaller lines."""
        self.add(f'<rect x="{n(x)}" y="{n(y)}" width="{n(w)}" height="{n(h)}" fill="#fff" stroke="{INK}" stroke-width="1.1"/>')
        lines = detail.split("\n") if detail else []
        small = size - 1.8
        total = size * 1.32 * bool(title) + len(lines) * small * 1.35
        top = y + h / 2 - total / 2 + size * 0.66
        if title:
            self.text(x + w / 2, top, title, size, INK, bold=True)
        for i, line in enumerate(lines):
            self.text(x + w / 2, top + size * 1.32 - (size - small) * 0.6 + i * small * 1.35, line, small, INK)

    def group(self, x: float, y: float, w: float, h: float, title: str) -> None:
        """A light frame around other shapes, with its title at the top left."""
        self.add(f'<rect x="{n(x)}" y="{n(y)}" width="{n(w)}" height="{n(h)}" fill="none" stroke="{LINE}" stroke-width="1"/>')
        self.text(x + 9, y + 14, title, 10.5, SOFT, "start")

    def dot(self, x: float, y: float, color: str = INK, r: float = 3) -> None:
        self.add(f'<circle cx="{n(x)}" cy="{n(y)}" r="{n(r)}" fill="{color}"/>')

    def circle(self, x: float, y: float, r: float, color: str = INK, width: float = 1.5, fill: str = "none", dash: str = "", opacity: float = 1) -> None:
        dashed = f' stroke-dasharray="{dash}"' if dash else ""
        self.add(f'<circle cx="{n(x)}" cy="{n(y)}" r="{n(r)}" fill="{fill}" fill-opacity="{n(opacity)}" stroke="{color}" stroke-width="{n(width)}"{dashed}/>')

    # --- Circuits and memory

    def element(self, x: float, y: float, name: str, kind: str, left: str = "", right: str = "out", w: float = 92) -> dict[str, Point]:
        """A function block with its name above it, and its ports, named in strings such as "a b". Returns where each port is."""
        ins, outs = left.split(), right.split()
        rows = max(len(ins), len(outs), 1)
        self.add(f'<rect x="{n(x)}" y="{n(y + 14)}" width="{n(w)}" height="{n(20 + rows * 17)}" fill="#fff" stroke="{INK}" stroke-width="1.1"/>')
        self.text(x + w / 2, y + 6, name, 10.5, INK)
        self.text(x + w / 2, y + 25, kind, 9.4, INK, bold=True)
        ports = {}
        for names, px, anchor, dx in ((ins, x, "start", 5), (outs, x + w, "end", -5)):
            for i, port in enumerate(names):
                py = y + 41 + i * 17
                self.text(px + dx, py, port, 9.5, INK, anchor)
                ports[port if px == x else f"{port}>"] = (px, py)
        return ports

    def wire(self, a: Point, b: Point, bend: float = 0.5, color: str = INK, width: float = 1.1) -> None:
        """A wire with right angles that turns at a fraction of the way, or at an x position if bend is more than 1."""
        x = bend if bend > 1 else a[0] + (b[0] - a[0]) * bend
        self.line(a, *([(x, a[1]), (x, b[1])] if abs(a[1] - b[1]) > 0.5 else []), b, color=color, width=width)

    def cells(self, x: float, y: float, h: float, parts: list[tuple[str, str, float]], size: float = 10.5) -> None:
        """Fields side by side: text, text below, width."""
        for title, below, w in parts:
            self.add(f'<rect x="{n(x)}" y="{n(y)}" width="{n(w)}" height="{n(h)}" fill="#fff" stroke="{INK}" stroke-width="1.1"/>')
            self.text(x + w / 2, y + h / 2 - title.count("\n") * size * 0.66, title, size, INK)
            if below:
                self.text(x + w / 2, y + h + 11, below, 10, INK)
            x += w

    # --- Plots

    def axes(self, x: float, y: float, w: float, h: float, xs: tuple[float, float], ys: tuple[float, float], xlabel: str = "", ylabel: str = "",
             xticks: list[float] | None = None, yticks: list[float] | None = None, logx: bool = False, logy: bool = False) -> "Axes":
        return Axes(self, x, y, w, h, xs, ys, xlabel, ylabel, xticks or [], yticks or [], logx, logy)

    def save(self, name: str) -> None:
        body = "\n".join(self.parts)
        svg = f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {n(self.width)} {n(self.height)}" width="{n(self.width)}" font-family="Arial, Helvetica, sans-serif">\n{self.back}{body}\n</svg>\n'
        (Path(__file__).parent / f"{name}.svg").write_text(svg, encoding="utf-8")


class Axes:
    """A plotting area: at() turns values into places on the figure."""

    def __init__(self, f: Figure, x: float, y: float, w: float, h: float, xs: tuple[float, float], ys: tuple[float, float], xlabel: str, ylabel: str,
                 xticks: list[float], yticks: list[float], logx: bool, logy: bool) -> None:
        self.f, self.x, self.y, self.w, self.h, self.xs, self.ys, self.logx, self.logy = f, x, y, w, h, xs, ys, logx, logy
        f.line((x, y), (x, y + h), (x + w, y + h), width=1)
        for v in xticks:
            px = self.at(v, ys[0])[0]
            f.line((px, y + h), (px, y + h + 4), width=1)
            f.text(px, y + h + 13, f"{v:g}".replace("-", "−"), 10)
        for v in yticks:
            py = self.at(xs[0], v)[1]
            f.line((x - 4, py), (x, py), width=1)
            f.text(x - 8, py, f"{v:g}".replace("-", "−"), 10, anchor="end")
        if xlabel:
            f.text(x + w / 2, y + h + 30, xlabel, 11)
        if ylabel:
            f.text(x - 38, y + h / 2, ylabel, 11, turn=-90)

    def at(self, vx: float, vy: float) -> Point:
        def place(v: float, lo: float, hi: float, log: bool) -> float:
            return (math.log(v / lo) / math.log(hi / lo)) if log else (v - lo) / (hi - lo)

        return self.x + self.w * place(vx, *self.xs, self.logx), self.y + self.h * (1 - place(vy, *self.ys, self.logy))

    def plot(self, points: list[Point], color: str = INK, width: float = 1.4, dash: str = "") -> None:
        """A curve, cut at the edges of the area."""
        def inside(p: Point) -> bool:
            return min(self.xs) <= p[0] <= max(self.xs) and min(self.ys) <= p[1] <= max(self.ys)

        run: list[Point] = []
        for p in points:
            if inside(p):
                run.append(self.at(*p))
            elif run:
                if len(run) > 1:
                    self.f.line(*run, color=color, width=width, dash=dash)
                run = []
        if len(run) > 1:
            self.f.line(*run, color=color, width=width, dash=dash)
