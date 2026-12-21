"""Phasors, time overcurrent, differential, and distance, each against a hand calculation."""
import cmath
import math

from bench import Bench, compile_circuit, compile_file

PICKUP, DIAL = 5.0, 0.5


def feeder_trip(multiple: float, limit: float = 60.0) -> tuple[float | None, float]:
    """Seconds until the feeder trips at a multiple of pickup, and the magnitude it measures."""
    bench = Bench(compile_file("feeder.json"))
    peak = multiple * PICKUP * math.sqrt(2)
    for k in range(round(limit * 960)):
        bench["%AIN0"] = peak * math.sin(2 * math.pi * 60 * k / 960)
        bench.step()
        if bench["%DOUT0"]:
            return bench.seconds, bench["%AMPS"]
    return None, bench["%AMPS"]


def pins(count: int) -> list[dict]:
    return [{"name": f"X{i}", "type": "ANALOGINPUT", "channel": i, "mode": "raw"} for i in range(count)]


def wire(source: str, target: str, port: str, out: str = "out") -> dict:
    return {"output": {"name": source, "port": out}, "inputs": [{"name": target, "port": port}]}


def two_phasors(element: dict, first: str, second: str) -> dict:
    """An element with two phasor inputs, each made from two analog inputs."""
    return {"name": "Two", "elements": [*pins(4), {"name": "P", "type": "RECT2COMPLEX"}, {"name": "Q", "type": "RECT2COMPLEX"},
                                        {"name": "E", **element}, {"name": "T", "type": "DIGITALOUTPUT", "address": "%DOUT0"}],
            "nets": [wire("X0", "P", "a"), wire("X1", "P", "b"), wire("X2", "Q", "a"), wire("X3", "Q", "b"),
                     wire("P", "E", first), wire("Q", "E", second), wire("E", "T", "in")]}


def trips(program: bytes, p: complex, q: complex) -> bool:
    bench = Bench(program)
    bench["%AIN0"], bench["%AIN1"], bench["%AIN2"], bench["%AIN3"] = p.real, p.imag, q.real, q.imag
    bench.step()
    return bench["%DOUT0"]


DIFF = compile_circuit(two_phasors({"type": "DIFF_87", "input_count": 2, "o87p": 0.3, "slp1": 0.25, "irs1": 1.5, "slp2": 0.6}, "a", "b"))
MHO = compile_circuit(two_phasors({"type": "DIST_21", "reach": 8.0, "line_angle": 75.0, "prefault_v_threshold": 0.0}, "v", "i"))


def threshold(restraint: float) -> float:
    return 0.3 + 0.25 * min(restraint, 1.5) + 0.6 * max(restraint - 1.5, 0)


if __name__ == "__main__":
    print("Time overcurrent: IEC very inverse, time dial 0.5")
    for multiple in (0.95, 1.5, 2, 3, 5, 10):
        seconds, measured = feeder_trip(multiple)
        hand = f"{DIAL * 13.5 / (multiple - 1):7.3f} s" if multiple > 1 else "  never"
        found = f"{seconds:7.3f} s" if seconds else "no trip"
        print(f"  {multiple:5.2f} x pickup: measured {measured / math.sqrt(2):6.3f} A rms, {found}, by hand {hand}")
    print("Differential: current in at one end, out at the other")
    for into, out in ((5.0, 5.0), (5.0, 4.5), (5.0, 1.0), (0.5, 0.0), (0.3, 0.0)):
        operate, restraint = abs(into - out), into + out
        print(f"  {into} in, {out} out: operate {operate:.2f}, threshold {threshold(restraint):.3f}, trip={trips(DIFF, into, -out):d}")
    print("Distance: reach 8 ohms at 75 degrees")
    for ohms, degrees in ((7.9, 75), (8.1, 75), (6.0, 45), (2.0, 0), (4.0, 0), (4.0, -105)):
        edge = 8 * math.cos(math.radians(degrees - 75))
        tripped = trips(MHO, 5 * cmath.rect(ohms, math.radians(degrees)), 5)
        print(f"  {ohms:3.1f} ohm at {degrees:4d} deg: circle ends at {edge:6.3f}, trip={tripped:d}")
