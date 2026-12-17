"""Timers, filters, and a PID loop."""
import math

from bench import Bench, compile_circuit


def one(element: dict, digital_out: bool = False, digital_in: bool = False, scan_rate: int = 100) -> dict:
    source = {"name": "X", "type": "DIGITALINPUT", "address": "%IN0"} if digital_in else {"name": "X", "type": "ANALOGINPUT", "channel": 0, "mode": "raw"}
    sink = {"name": "Y", "type": "DIGITALOUTPUT", "address": "%OUT0"} if digital_out else {"name": "Y", "type": "ANALOGOUTPUT", "channel": 0}
    return {"name": "One", "scan_rate_hz": scan_rate, "elements": [source, {"name": "E", **element}, sink],
            "nets": [{"output": {"name": "X", "port": "out"}, "inputs": [{"name": "E", "port": "in"}]},
                     {"output": {"name": "E", "port": "out"}, "inputs": [{"name": "Y", "port": "in"}]}]}


def timer(kind: str) -> str:
    bench, line = Bench(compile_circuit(one({"type": kind, "preset_ms": 50}, True, True))), ""
    for scan in range(24):
        bench["%IN0"] = 3 <= scan < 13
        bench.step()
        line += "#" if bench["%OUT0"] else "."
    return line


pid = {"name": "Loop", "scan_rate_hz": 100,
       "elements": [{"name": "SP", "type": "ANALOGINPUT", "channel": 0, "mode": "raw"}, {"name": "PV", "type": "ANALOGINPUT", "channel": 1, "mode": "raw"},
                    {"name": "C", "type": "PID", "kp": 2.0, "ki": 1.0, "kd": 0.0, "out_min": 0.0, "out_max": 100.0},
                    {"name": "Y", "type": "ANALOGOUTPUT", "channel": 0}],
       "nets": [{"output": {"name": "SP", "port": "out"}, "inputs": [{"name": "C", "port": "a"}]},
                {"output": {"name": "PV", "port": "out"}, "inputs": [{"name": "C", "port": "b"}]},
                {"output": {"name": "C", "port": "out"}, "inputs": [{"name": "Y", "port": "in"}]}]}


def tank(seconds: float, steps: int = 0) -> list[tuple[float, float, float]]:
    """A first-order process: 0.8 units per percent of output, 2 s time constant."""
    bench, level, rows = Bench(compile_circuit(pid)), 0.0, []
    bench["%AIN0"] = 50.0
    for _ in range(round(seconds * 100)):
        bench["%AIN1"] = level
        bench.step()
        level += (0.8 * bench["%AOUT0"] - level) * 0.01 / 2.0
        rows.append((bench.seconds, level, bench["%AOUT0"]))
    return rows


if __name__ == "__main__":
    print("input", "".join("#" if 3 <= s < 13 else "." for s in range(24)))
    for kind in ("TON", "TOF", "TP"):
        print(f"{kind:<5}", timer(kind))

    smooth = one({"type": "LPF"})
    smooth["elements"].append({"name": "ALPHA", "type": "CONSTANT", "dataType": "Float", "value": 0.1})
    smooth["nets"].append({"output": {"name": "ALPHA", "port": "out"}, "inputs": [{"name": "E", "port": "alpha"}]})
    bench = Bench(compile_circuit(smooth))
    bench.step()
    bench["%AIN0"] = 1.0
    values = []
    for _ in range(20):
        bench.step()
        values.append(bench["%AOUT0"])
    print(f"LPF alpha 0.1: after 10 scans {values[9]:.4f}, by hand {1 - 0.9 ** 10:.4f}")

    bench = Bench(compile_circuit(one({"type": "RMS", "window_size": 20}, scan_rate=1000)))
    for k in range(40):
        bench["%AIN0"] = 10 * math.sin(2 * math.pi * 50 * k / 1000)
        bench.step()
    print(f"RMS of a 10 V peak, 50 Hz sine over 20 samples: {bench['%AOUT0']:.4f}, by hand {10 / math.sqrt(2):.4f}")

    rows = tank(10)
    for at in (0.01, 1, 2, 5, 10):
        _, level, output = rows[round(at * 100) - 1]
        print(f"PID after {at:5.2f} s: level {level:6.2f}, output {output:6.2f}")
