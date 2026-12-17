"""The process image: scans, short pulses, and why a value set from outside doesn't stay."""
from bench import Bench, compile_circuit, compile_file, load_circuit

bench = Bench(compile_file("pump.json"))
print("A START pulse that ends before the scan:")
bench["%IN0"] = True
bench["%IN0"] = False
bench.step()
print("  pump =", int(bench["%OUT0"]))
print("A START pulse that lasts through one scan:")
bench["%IN0"] = True
bench.step()
bench["%IN0"] = False
bench.step()
print("  pump =", int(bench["%OUT0"]))

print("Set the output to off, then scan once:")
bench["%OUT0"] = False
print("  before the scan: pump =", int(bench["%OUT0"]))
bench.step()
print("  after the scan:  pump =", int(bench["%OUT0"]))

circuit = load_circuit("pump.json")
circuit["aliases"] = {"START": "%IN0"}
bench = Bench(compile_circuit(circuit))
bench.lib.bench_pulse(b"START", 0.05)
high = []
for _ in range(8):
    bench.step()
    high.append(int(bench["%IN0"]))
print("A 0.05 s pulse on the alias START, at 10 ms per scan:", *high)
