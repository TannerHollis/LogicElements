"""Compiles the runtime with its feature switches off, one at a time and in groups.

Usage: python tools/firmware/check_switches.py [C compiler]

The compiler has to understand the options of GCC. The default is arm-none-eabi-gcc.
"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = ROOT / "src" / "runtime"
CC = sys.argv[1] if len(sys.argv) > 1 else "arm-none-eabi-gcc"

SWITCHES = ["PROTECTION", "COMPLEX", "ANALOG", "DSP", "TRANSCENDENTAL_MATH", "FLOAT_MATH", "WORD_OPCODES",
            "TIMING_MODEL", "ALIASES", "MULTI_RATE", "EVENT_REC", "SERIAL_BUS", "CRYPTO", "FPU"]

# le_config.h turns some switches on again if another one needs them, so these only count in a group.
GROUPS = [[], *([s] for s in SWITCHES),
          ["PROTECTION", "COMPLEX"],
          ["PROTECTION", "DSP"],
          ["PROTECTION", "COMPLEX", "DSP"],
          ["PROTECTION", "COMPLEX", "DSP", "ANALOG"],
          ["PROTECTION", "COMPLEX", "DSP", "ANALOG", "TRANSCENDENTAL_MATH", "FLOAT_MATH"],
          SWITCHES]


def compile_file(job):
    group, source = job
    command = [CC, "-std=c99", "-fsyntax-only", "-Werror=implicit-function-declaration", "-I", str(RUNTIME / "include"),
               *(f"-DLE_ENABLE_{s}=0" for s in group), str(source)]
    done = subprocess.run(command, capture_output=True, text=True)
    return group, source.name, done.returncode, done.stderr


jobs = [(g, s) for g in GROUPS for s in sorted((RUNTIME / "src").glob("*.c"))]
with ThreadPoolExecutor(os.cpu_count()) as pool:
    results = list(pool.map(compile_file, jobs))

failed = False
for group in GROUPS:
    bad = [(name, err) for g, name, code, err in results if g is group and code != 0]
    label = "all on" if not group else "all off" if group is SWITCHES else "off: " + ", ".join(group)
    print(f"{'FAILED' if bad else 'ok':7} {label}")
    for name, err in bad:
        failed = True
        first = next((line for line in err.splitlines() if "error" in line), err.strip())
        print(f"        {name}: {first}")
sys.exit(1 if failed else 0)
