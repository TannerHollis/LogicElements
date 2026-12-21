"""Replaces the running program, and shows what the new program takes over."""
from bench import Bench, compile_circuit, load_circuit


def overloaded(circuit: dict) -> Bench:
    """A bench whose pump has run for one second at 150 A."""
    bench = Bench(compile_circuit(circuit))
    bench["%DIN0"], bench["%AIN0"] = True, 150 / 200 * 4095
    bench.step()
    bench["%DIN0"] = False
    bench.run(1.0)
    return bench


def swap(bench: Bench, circuit: dict, amps: float = 150) -> None:
    program = compile_circuit(circuit)
    bench.check(bench.lib.bench_swap(program, len(program)), "swap")
    print(f"  right after the swap: pump={bench['%DOUT0']:d}")
    bench["%AIN0"] = amps / 200 * 4095


print("Swap in the same program, one second into an overload")
bench = overloaded(load_circuit("pump.json"))
swap(bench, load_circuit("pump.json"))
print(f"  the pump stops {bench.run_until('%DOUT0', False):.2f} s after the swap")

longer = load_circuit("pump.json")
longer["variables"]["TRIP_DELAY_S"] = 5.0
print("Swap in a delay of 5 s")
bench = overloaded(load_circuit("pump.json"))
swap(bench, longer)
print(f"  the pump stops {bench.run_until('%DOUT0', False):.2f} s after the swap")
print(f"  after a normal load it waits {overloaded(longer).run_until('%DOUT0', False) + 1:.2f} s")

higher = load_circuit("pump.json")
next(e for e in higher["elements"] if e["name"] == "MAX_AMPS")["value"] = 180.0
print("Swap in a limit of 180 A")
bench = overloaded(load_circuit("pump.json"))
swap(bench, higher)
stopped = bench.run_until("%DOUT0", False, limit=10)
print(f"  at 150 A the pump {'keeps running' if stopped is None else f'stops {stopped:.2f} s after the swap'}")
print(f"  after a normal load it {'keeps running' if overloaded(higher).run_until('%DOUT0', False, limit=10) is None else 'stops'}")
