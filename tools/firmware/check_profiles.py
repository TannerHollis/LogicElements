"""Compares the settings of each port with its board profile.

Usage: python tools/firmware/check_profiles.py [C compiler]

The compiler `le` believes the profile, and the board uses le_board_config.h. If they differ, `le`
accepts programs that the board refuses. The C compiler has to understand the options of GCC.
The default is arm-none-eabi-gcc.
"""
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CC = sys.argv[1] if len(sys.argv) > 1 else "arm-none-eabi-gcc"
FEATURES = {"protection": "PROTECTION", "complex": "COMPLEX", "analog": "ANALOG", "dsp": "DSP", "serial_bus": "SERIAL_BUS",
            "event_recorder": "EVENT_REC", "crypto": "CRYPTO", "aliases": "ALIASES", "multi_rate": "MULTI_RATE",
            "word_opcodes": "WORD_OPCODES", "transcendental_math": "TRANSCENDENTAL_MATH", "timing_model": "TIMING_MODEL"}


def expected(profile):
    limits, pins = profile["limits"], profile["pin_map"]
    yield "LE_RAM_WORKSPACE_BYTES", limits["workspace_bytes"]
    yield "LE_MAX_CONFIG_SLOTS", limits["config_slots"]
    yield "LE_SLOT_SIZE_BYTES", limits["slot_size_bytes"]
    yield "LE_NS_PER_ABSTRACT_CYCLE", limits["ns_per_abstract_cycle"]
    for kind, short in (("digital", "DIGITAL"), ("analog", "ANALOG")):
        yield f"LE_MAX_{short}_IN", len(pins[kind]["inputs"])
        yield f"LE_MAX_{short}_OUT", len(pins[kind]["outputs"])
    for key, value in profile["features"].items():
        if isinstance(value, bool):
            yield f"LE_ENABLE_{FEATURES[key]}", int(value)


failed = False
for path in sorted(ROOT.glob("ports/*/*.leconfig")):
    settings = list(expected(json.loads(path.read_text(encoding="utf-8"))))
    # Each wrong setting stops the compiler with its name
    source = '#include "le_config.h"\n' + "".join(
        f'_Static_assert(({name}) == {value}, "{name} is {value} in the profile");\n' for name, value in settings)
    done = subprocess.run([CC, "-std=c11", "-fsyntax-only", "-x", "c", "-", "-I", str(path.parent),
                           "-I", str(ROOT / "src/runtime/include")], input=source, capture_output=True, text=True)
    print(f"{'ok' if done.returncode == 0 else 'FAILED':7} {path.relative_to(ROOT).as_posix()}, {len(settings)} settings")
    if done.returncode:
        failed = True
        print("".join(f"        {line}\n" for line in done.stderr.splitlines() if "error" in line))
sys.exit(1 if failed else 0)
