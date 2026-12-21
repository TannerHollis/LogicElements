"""Pairs of elements that look alike but differ, so that no optimization level may merge them."""
import cmath
import math

from bench import Bench, compile_circuit


def wire(source: str, *targets: tuple[str, str]) -> dict:
    return {"output": {"name": source, "port": "out"}, "inputs": [{"name": n, "port": p} for n, p in targets]}


def analog(count: int) -> list[dict]:
    return [{"name": f"X{i}", "type": "ANALOGINPUT", "channel": i, "mode": "raw"} for i in range(count)]


def roots(port: str) -> dict:
    """Two square roots of two different inputs."""
    return {"elements": [*analog(2), {"name": "R0", "type": "SQRT"}, {"name": "R1", "type": "SQRT"},
                         {"name": "Y0", "type": "ANALOGOUTPUT", "channel": 0}, {"name": "Y1", "type": "ANALOGOUTPUT", "channel": 1}],
            "nets": [wire("X0", ("R0", port)), wire("X1", ("R1", port)), wire("R0", ("Y0", "in")), wire("R1", ("Y1", "in"))]}


def clamps() -> dict:
    """The same input, limited to 10 and to 20."""
    constants = [{"name": n, "type": "CONSTANT", "dataType": "Float", "value": v} for n, v in (("LOW", 0.0), ("TEN", 10.0), ("TWENTY", 20.0))]
    return {"elements": [*analog(1), *constants, {"name": "C0", "type": "CLAMP"}, {"name": "C1", "type": "CLAMP"},
                         {"name": "Y0", "type": "ANALOGOUTPUT", "channel": 0}, {"name": "Y1", "type": "ANALOGOUTPUT", "channel": 1}],
            "nets": [wire("X0", ("C0", "in"), ("C1", "in")), wire("LOW", ("C0", "min"), ("C1", "min")), wire("TEN", ("C0", "max")),
                     wire("TWENTY", ("C1", "max")), wire("C0", ("Y0", "in")), wire("C1", ("Y1", "in"))]}


def phasors(kind: str, first: dict, second: dict, ports: tuple[str, ...]) -> dict:
    """Two protection elements on the same phasors, with different settings."""
    targets = lambda port: (("E0", port), ("E1", port))
    return {"elements": [*analog(4), {"name": "P", "type": "RECT2COMPLEX"}, {"name": "Q", "type": "RECT2COMPLEX"},
                         {"name": "E0", "type": kind, **first}, {"name": "E1", "type": kind, **second},
                         {"name": "T0", "type": "DIGITALOUTPUT", "address": "%DOUT0"}, {"name": "T1", "type": "DIGITALOUTPUT", "address": "%DOUT1"}],
            "nets": [wire("X0", ("P", "a")), wire("X1", ("P", "b")), wire("X2", ("Q", "a")), wire("X3", ("Q", "b")),
                     *(wire(source, *targets(port)) for source, port in zip("PQ", ports)),
                     wire("E0", ("T0", "in")), wire("E1", ("T1", "in"))]}


def outputs(circuit: dict, values: list[float], names: tuple[str, str], level: int, seconds: float = 0.01) -> str:
    bench = Bench(compile_circuit(circuit, opt_level=level))
    for i, value in enumerate(values):
        bench[f"%AIN{i}"] = value
    bench.run(seconds)
    return "  ".join(f"{float(bench[name]):g}" for name in names)


voltage = 5 * cmath.rect(10, math.radians(75))
ZONES = phasors("DIST_21", {"reach": 8.0, "line_angle": 75.0, "prefault_v_threshold": 0.0},
                {"reach": 12.0, "line_angle": 75.0, "prefault_v_threshold": 0.0}, ("v", "i"))
PICKUPS = phasors("OVERCURRENT_51", {"pickup": 20.0, "time_dial": 0.1}, {"pickup": 2.0, "time_dial": 0.1}, ("a",))
DIFFERENTIALS = phasors("DIFF_87", {"input_count": 2, "o87p": 50.0}, {"input_count": 2, "o87p": 0.3}, ("a", "b"))
CASES = (("sqrt(4) and sqrt(9), port x", roots("x"), [4, 9], ("%AOUT0", "%AOUT1"), 0.01),
         ("sqrt(4) and sqrt(9), port in", roots("in"), [4, 9], ("%AOUT0", "%AOUT1"), 0.01),
         ("30 limited to 10 and to 20", clamps(), [30], ("%AOUT0", "%AOUT1"), 0.01),
         ("zones of 8 and 12 ohms, at 10 ohms", ZONES, [voltage.real, voltage.imag, 5, 0], ("%DOUT0", "%DOUT1"), 0.01),
         ("51 pickups of 20 and 2 A, at 10 A", PICKUPS, [10, 0, 0, 0], ("%DOUT0", "%DOUT1"), 5),
         ("87 pickups of 50 and 0.3, at 10 A", DIFFERENTIALS, [10, 0, 0, 0], ("%DOUT0", "%DOUT1"), 0.01))

if __name__ == "__main__":
    print(f"{'two outputs':<38} -O0     -O1     -O2")
    for title, circuit, values, names, seconds in CASES:
        print(f"{title:<38}", "    ".join(outputs(circuit, values, names, level, seconds) for level in (0, 1, 2)))
