"""Draws the pictures of the README, in a light and a dark version, and the logo."""
import re
from pathlib import Path

import kit  # before the others, because it finds the examples
from kit import AMBER, BLUE, GREEN, INK, RED, SOFT, TEAL, Figure
from bench import compile_file, le_compiler, load_circuit
from make_03 import pump_circuit, pump_run, traces
from make_12 import mho, trip_curve

Figure.back = ""  # these have a dark version

IMAGES = Path(__file__).resolve().parents[2] / "images"
DARK = {"#202124": "#e8eaed", "#5f6368": "#9aa0a6", "#dadce0": "#3c4043", "#eceff1": "#303438", "#fff": "#0d1117", "#1a73e8": "#8ab4f8", "#188038": "#81c995",
        "#e37400": "#fdd663", "#d93025": "#f28b82", "#00796b": "#78d9ec", "#e8f0fe": "#1d2b44", "#e6f4ea": "#17301f", "#fef3e0": "#3a2f14", "#fce8e6": "#3d211f",
        "#e0f2f1": "#133036", "#f1f3f4": "#202428", "#bdc1c6": "#5f6368", "#9aa0a6": "#5f6368"}


def publish(f: Figure, name: str) -> None:
    f.save(name)
    made = Path(kit.__file__).parent / f"{name}.svg"
    svg = made.read_text(encoding="utf-8")
    made.unlink()
    (IMAGES / f"{name}-light.svg").write_text(svg, encoding="utf-8")

    (IMAGES / f"{name}-dark.svg").write_text(re.sub(r"#[0-9a-f]{6}\b|#[0-9a-f]{3}\b", lambda m: DARK.get(m[0], m[0]), svg), encoding="utf-8")


compiler = le_compiler.LeCompiler()
program = compiler.compile(load_circuit("pump.json"))
f = Figure(900, 530)
f.add('<rect x="1" y="1" width="898" height="528" rx="12" fill="#fff" stroke="#dadce0" stroke-width="1.5"/>')
f.text(28, 28, "The circuit", 13, SOFT, "start", bold=True)
f.add('<g transform="translate(28 48) scale(1.3)">')
pump_circuit(f, 0, 0)
f.add("</g>")
f.line((28, 372), (872, 372), color="#dadce0", width=1)
f.text(28, 396, f"Compiled: {compiler.instruction_count} instructions, {len(program)} bytes", 13, SOFT, "start", bold=True)
lines = [line.split() for line in compiler.disassembly_text.splitlines() if line.startswith("[0")]
for i, parts in enumerate(lines):
    x, y = 28 + (i // 4) * 218, 420 + (i % 4) * 25
    inputs = " ".join(p for p in parts[3:parts.index("->")] if p != "-")
    f.text(x, y, parts[1].replace("_F", ""), 12, BLUE, "start", bold=True, mono=True)
    f.text(x + 62, y, f"{inputs} → {parts[-1]}".replace("[", "").replace("]", ""), 12, INK, "start", mono=True)
f.text(480, 396, "Running: 80 A, then an overload of 150 A", 13, SOFT, "start", bold=True)
run = pump_run()
f.add('<g transform="translate(470 408) scale(0.72)">')
traces(f, 84, 4, 470, 5.2, [("Current", run["amps"], 160, AMBER), ("PUMP", run["PUMP"], 1, GREEN), ("LAMP", run["LAMP"], 1, RED)], 28, 40)
f.add("</g>")
publish(f, "circuit")

f = Figure(440, 330)
trip_curve(f, 58, 14, 366, 268)
publish(f, "curve")
f = Figure(440, 330)
mho(f, 84, 14, 268)
publish(f, "zone")

# The logo: an AND gate whose output is a pulse
(IMAGES / "logo.svg").write_text('''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64" fill="none">
<defs><linearGradient id="g" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#1a73e8"/><stop offset="1" stop-color="#174ea6"/></linearGradient></defs>
<rect x="2" y="2" width="60" height="60" rx="14" fill="url(#g)"/>
<path d="M9 25h10M9 39h10M45 32h10" stroke="#a8c7fa" stroke-width="3" stroke-linecap="round"/>
<path d="M19 17h12a15 15 0 0 1 0 30H19z" fill="#fff" fill-opacity=".14" stroke="#fff" stroke-width="3" stroke-linejoin="round"/>
<path d="M23 36h4.500v-8h6v8H38" stroke="#fdd663" stroke-width="2.600" stroke-linejoin="round" stroke-linecap="round"/>
</svg>
''', encoding="utf-8")
