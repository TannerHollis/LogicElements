"""The process image: scans, short pulses, and why a value set from outside doesn't stay."""
from bench import Bench, compile_circuit, compile_file, load_circuit

bench = Bench(compile_file("pump.json"))
print("A START pulse that ends before the scan:")
bench["%DIN0"] = True
bench["%DIN0"] = False
bench.step()
print("  pump =", int(bench["%DOUT0"]))
print("A START pulse that lasts through one scan:")
bench["%DIN0"] = True
bench.step()
bench["%DIN0"] = False
bench.step()
print("  pump =", int(bench["%DOUT0"]))

print("Set the output to off, then scan once:")
bench["%DOUT0"] = False
print("  before the scan: pump =", int(bench["%DOUT0"]))
bench.step()
print("  after the scan:  pump =", int(bench["%DOUT0"]))

circuit = load_circuit("pump.json")
circuit["aliases"] = {"START": "%DIN0", "MOTOR": "%DOUT0"}
bench = Bench(compile_circuit(circuit))
bench.lib.bench_pulse(b"START", 0.05)
high = []
for _ in range(8):
    bench.step()
    high.append(int(bench["%DIN0"]))
print("A 0.05 s pulse on the alias START, at 10 ms per scan:", *high)

bench = Bench(compile_circuit(circuit))
bench.step()
bench.lib.bench_pulse(b"MOTOR", 0.05)
high = []
for _ in range(8):
    bench.step()
    high.append(int(bench["%DOUT0"]))
print("The same on the output MOTOR, while the pump is off:  ", *high)
