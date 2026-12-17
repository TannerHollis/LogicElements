from kit import AMBER, BLUE, GREEN, INK, RED, SOFT, TEAL, VIOLET, Figure

f = Figure(670, 130)
f.text(14, 14, "Feeder relay on the STM32F401 profile: 47.7 µs of 1,041.7 µs", 11.5, INK, "start", bold=True)
f.add(f'<rect x="14" y="28" width="640" height="28" fill="#fff" stroke="{SOFT}"/><rect x="14" y="28" width="{640 * 47.7 / 1041.67:.1f}" height="28" fill="{BLUE}"/>')
f.text(54, 42, "4.6%", 11, BLUE, "start", bold=True)
f.text(14, 80, "The same scan at 25,000 Hz: 47.7 µs of 40 µs, so the compiler refuses", 11.5, INK, "start", bold=True)
f.add(f'<rect x="14" y="94" width="636.7" height="28" fill="{RED}" fill-opacity=".8"/><rect x="14" y="94" width="534" height="28" fill="{BLUE}"/>')
f.line((548, 88), (548, 128), color=INK, width=2)
f.save("10-budget")

f = Figure(670, 136)
for i, (name, every, color) in enumerate((("Fast", 1, BLUE), ("Medium", 4, TEAL), ("Slow", 12, VIOLET))):
    y = 18 + i * 34
    f.text(66, y + 9, name, 11.5, INK, "end", bold=True)
    for k in range(25):
        x = 80 + k * 23
        f.add(f'<rect x="{x}" y="{y}" width="18" height="18" rx="3" fill="{color if k % every == 0 else "#f1f3f4"}"/>')
f.text(80, 126, "Each column is a scan. Here the medium divisor is 4 and the slow one 12; the defaults are 48 and 480.", 10.5, SOFT, "start")
f.save("10-rates")
