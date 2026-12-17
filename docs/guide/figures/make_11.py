from kit import AMBER, BLUE, GREEN, INK, LINE, RED, SOFT, TEAL, VIOLET, Figure  # first, because it finds the examples
import ch11_signals as ch

f = Figure(670, 196)
rows = [("input", "".join("#" if 3 <= k < 13 else "." for k in range(24)), TEAL), *((k, ch.timer(k), BLUE) for k in ("TON", "TOF", "TP"))]
x0, cell = 70, 21
for k in range(0, 29, 5):
    f.line((x0 + k * cell, 12), (x0 + k * cell, 170), color=LINE, width=1)
    f.text(x0 + k * cell, 182, f"{k * 10} ms", 9.5, SOFT)
for i, (name, marks, color) in enumerate(rows):
    low = 42 + i * 40
    f.text(x0 - 12, low - 12, name, 11.5, INK, "end", bold=True)
    points, last = [(x0, low)], 0
    for k, mark in enumerate(marks):
        v = mark == "#"
        if v != last:
            points += [(x0 + k * cell, low - 24 * last), (x0 + k * cell, low - 24 * v)]
        last = v
    f.line(*points, (x0 + len(marks) * cell, low - 24 * last), color=color, width=2.2)
f.save("11-timers")

f = Figure(670, 250)
ax = f.axes(58, 14, 590, 190, (0, 10), (0, 110), "Seconds", "Percent", [0, 2, 4, 6, 8, 10], [0, 25, 50, 75, 100])
ax.plot([(0, 50), (10, 50)], SOFT, 1.2, "5 4")
loop = ch.tank(10)
ax.plot([(t, level) for t, level, _ in loop], BLUE)
ax.plot([(t, out) for t, _, out in loop], AMBER)
f.text(400, 132, "level", 11, BLUE, bold=True)
f.text(400, 76, "output of the PID", 11, AMBER, bold=True)
f.text(80, 104, "setpoint", 10.5, SOFT, "start")
f.save("11-pid")
