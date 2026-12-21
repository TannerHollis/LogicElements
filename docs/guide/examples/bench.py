"""Drives the LogicElements runtime from Python, for the examples of the guide.

    from bench import Bench, compile_file
    bench = Bench(compile_file("pump.json"))
    bench["%DIN0"] = True
    bench.run(seconds=0.1)
    print(bench["%DOUT0"])

The virtual machine is the C code that runs on a board. Build it once, from the top of the repository:

    cmake -S docs/guide/examples -B build/guide
    cmake --build build/guide --config Release --target guide_bench
"""

from __future__ import annotations

import ctypes as ct
import json
import os
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
TOOLS = Path(os.environ.get("LE_GUIDE_TOOLS", ROOT / "build" / "guide" / "tools"))
sys.path.insert(0, str(ROOT / "tools" / "compiler"))
import le_compiler  # noqa: E402

REGIONS = {"DIN": 0x0000, "DOUT": 0x1000, "AIN": 0x2000, "AOUT": 0x3000, "B": 0x4000, "N": 0x6000, "F": 0x8000, "C": 0xA000}


def library(name: str) -> Path:
    for pattern in (f"{name}.dll", f"lib{name}.so", f"lib{name}.dylib"):
        if (TOOLS / pattern).is_file():
            return TOOLS / pattern
    raise SystemExit(f"{name} isn't in {TOOLS}. Build it with the two commands at the top of bench.py.")


def use_fresh_compiler() -> None:
    """Makes le_compiler.py load the library from the guide's build folder, not from an older build."""
    chosen = str(library("le_compiler"))
    real = os.path.isfile
    os.path.isfile = lambda p: str(p) == chosen or (Path(p).stem.removeprefix("lib") != "le_compiler" and real(p))
    find, ct.util.find_library = ct.util.find_library, lambda name: chosen
    try:
        le_compiler.get_compiler_lib()
    finally:
        os.path.isfile, ct.util.find_library = real, find


use_fresh_compiler()


def load_circuit(name: str) -> dict:
    return json.loads((HERE / name).read_text(encoding="utf-8"))


def compile_circuit(circuit: dict, **options) -> bytes:
    return le_compiler.LeCompiler(**options).compile(circuit)


def compile_file(name: str, **options) -> bytes:
    return compile_circuit(load_circuit(name), **options)


SIGNATURES = (
    ("load", ct.c_int, [ct.c_char_p, ct.c_size_t]), ("swap", ct.c_int, [ct.c_char_p, ct.c_size_t]),
    ("set_period", None, [ct.c_uint32]), ("enforce", None, [ct.c_int]), ("period", ct.c_uint32, []), ("step", ct.c_int, [ct.c_uint32]),
    ("cycles", ct.c_uint32, []), ("reset", None, []), ("start", None, []),
    ("set_bool", None, [ct.c_uint16, ct.c_int]), ("get_bool", ct.c_int, [ct.c_uint16]),
    ("set_float", None, [ct.c_uint16, ct.c_float]), ("get_float", ct.c_float, [ct.c_uint16]),
    ("set_int", None, [ct.c_uint16, ct.c_int32]), ("get_int", ct.c_int32, [ct.c_uint16]),
    ("get_complex", None, [ct.c_uint16, ct.POINTER(ct.c_float), ct.POINTER(ct.c_float)]),
    ("lookup", ct.c_int, [ct.c_char_p]), ("pulse", ct.c_int, [ct.c_char_p, ct.c_float]),
    ("board", None, []), ("exchange", ct.c_int, [ct.c_char_p, ct.c_size_t, ct.c_char_p, ct.c_size_t]))


def bench_library() -> ct.CDLL:
    lib = ct.CDLL(str(library("guide_bench")))
    for name, result, arguments in SIGNATURES:
        function = getattr(lib, f"bench_{name}")
        function.restype, function.argtypes = result, arguments
    return lib


class Bench:
    """One virtual machine. The bench owns the clock: time moves only when a script calls run() or step()."""

    def __init__(self, program: bytes, period_us: int | None = None) -> None:
        lib = self.lib = bench_library()
        self.check(lib.bench_load(program, len(program)), "load")
        if period_us:
            lib.bench_set_period(period_us)
        elif not lib.bench_period():
            lib.bench_set_period(10_000)
        self.period_us = lib.bench_period()
        self.now_us = 0

    @staticmethod
    def check(status: int, what: str) -> None:
        if status:
            raise RuntimeError(f"{what} returned status {status}")

    def address(self, name: str) -> int:
        """The 16-bit address of %DIN0, %F3 and so on, or of an alias such as %PUMP."""
        match = re.fullmatch(r"%(AIN|AOUT|DIN|DOUT|B|N|F|C)(\d+)", name)
        if match:
            return REGIONS[match[1]] + int(match[2])
        found = self.lib.bench_lookup(name.lstrip("%").encode())
        if found < 0:
            raise KeyError(name)
        return found

    def __setitem__(self, name: str, value: float) -> None:
        address = self.address(name)
        region = address & 0xF000
        if region in (0x0000, 0x1000, 0x4000, 0x5000):
            self.lib.bench_set_bool(address, int(value))
        elif region in (0x6000, 0x7000):
            self.lib.bench_set_int(address, int(value))
        else:
            self.lib.bench_set_float(address, value)

    def __getitem__(self, name: str):
        address = self.address(name)
        region = address & 0xF000
        if region in (0x0000, 0x1000, 0x4000, 0x5000):
            return bool(self.lib.bench_get_bool(address))
        if region in (0x6000, 0x7000):
            return self.lib.bench_get_int(address)
        if region == 0xA000:
            re_, im = ct.c_float(), ct.c_float()
            self.lib.bench_get_complex(address, ct.byref(re_), ct.byref(im))
            return complex(re_.value, im.value)
        return self.lib.bench_get_float(address)

    def step(self) -> None:
        """One scan, one period after the last one."""
        self.now_us += self.period_us
        self.check(self.lib.bench_step(self.now_us), "step")

    def run(self, seconds: float) -> None:
        for _ in range(round(seconds * 1e6 / self.period_us)):
            self.step()

    def run_until(self, name: str, value: bool = True, limit: float = 60) -> float | None:
        """Seconds until a signal has a value, or None if it doesn't within the limit."""
        start = self.now_us
        while self.now_us - start < limit * 1e6:
            self.step()
            if self[name] == value:
                return (self.now_us - start) / 1e6
        return None

    @property
    def seconds(self) -> float:
        return self.now_us / 1e6
