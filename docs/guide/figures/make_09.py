from kit import AMBER, BLUE, GREEN, INK, RED, SOFT, TEAL, VIOLET, Figure  # first, because it finds the examples
from bench import compile_file
from ch09_container import chunks

program = compile_file("pump.json")
COLORS = {"HEAD": SOFT, "INST": BLUE, "STAT": VIOLET, "SIMG": VIOLET, "RIMG": TEAL, "TIME": AMBER}
f = Figure(670, 118)
scale = 640 / len(program)
f.add(f'<rect x="15" y="34" width="{20 * scale:.1f}" height="40" fill="#e8eaed" stroke="{SOFT}"/>')
f.text(15 + 10 * scale, 54, "file", 9.5, SOFT)
for tag, at, length, _, _ in chunks(program):
    x = 15 + at * scale
    f.add(f'<rect x="{x:.1f}" y="34" width="{16 * scale:.1f}" height="40" fill="#e8eaed" stroke="{SOFT}"/>')
    f.cells(x + 16 * scale, 34, 40, [("" if length < 15 else tag, "", length * scale, COLORS[tag])], 11)
    if length < 15:
        f.text(x + (16 + length / 2) * scale, 24, tag, 11, INK, bold=True)
    f.text(x + (16 + length / 2) * scale, 86, str(length), 10, SOFT)
f.text(15, 106, "Drawn to scale, 293 bytes. Gray: the header of the file and of each chunk. Numbers: bytes of content.", 10.5, SOFT, "start")
f.save("09-container")
