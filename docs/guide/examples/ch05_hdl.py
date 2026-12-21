"""HDL blocks: an edge detector, a shift register, hysteresis, and what an if costs."""
from bench import Bench, compile_circuit, le_compiler


def block(code: str, inputs: dict, outputs: dict) -> dict:
    """A circuit with one HDL block, wired to %DIN or %AIN and to %DOUT or %AOUT in order."""
    elements, nets = [{"name": "HDL", "type": "HDL_BLOCK", "code": code,
                       "inputs": [{"name": n, "type": t} for n, t in inputs.items()],
                       "outputs": [{"name": n, "type": t} for n, t in outputs.items()]}], []
    for i, (n, t) in enumerate(inputs.items()):
        pin = {"type": "DIGITALINPUT", "address": f"%DIN{i}"} if t == "bool" else {"type": "ANALOGINPUT", "channel": i, "mode": "raw"}
        elements.append({"name": f"IN_{n}", **pin})
        nets.append({"output": {"name": f"IN_{n}", "port": "out"}, "inputs": [{"name": "HDL", "port": n}]})
    for i, (n, t) in enumerate(outputs.items()):
        pin = {"type": "DIGITALOUTPUT", "address": f"%DOUT{i}"} if t == "bool" else {"type": "ANALOGOUTPUT", "channel": i}
        elements.append({"name": f"OUT_{n}", **pin})
        nets.append({"output": {"name": "HDL", "port": n}, "inputs": [{"name": f"OUT_{n}", "port": "in"}]})
    return {"name": "Hdl", "elements": elements, "nets": nets}


def show(title: str, circuit: dict) -> bytes:
    compiler = le_compiler.LeCompiler()
    program = compiler.compile(circuit)
    print(f"{title}: {compiler.instruction_count} instructions")
    print("\n".join(line.rstrip() for line in compiler.disassembly_text.splitlines() if line.startswith("[0")))
    return program


edge = block("reg bool before = false;\npulse = signal && !before;\nbefore = signal;", {"signal": "bool"}, {"pulse": "bool"})
bench = Bench(show("Edge detector", edge))
seen = []
for level in (0, 1, 1, 1, 0, 1):
    bench["%DIN0"] = level
    bench.step()
    seen.append(int(bench["%DOUT0"]))
print("signal 0 1 1 1 0 1\npulse ", *seen)

delay = block("reg float s0 = 0.0;\nreg float s1 = 0.0;\ns0 = x;\ns1 = s0;\ny = s1;", {"x": "float"}, {"y": "float"})
bench = Bench(show("\nTwo-scan delay", delay))
seen = []
for value in (10, 20, 30, 40, 50):
    bench["%AIN0"] = value
    bench.step()
    seen.append(round(bench["%AOUT0"]))
print("x 10 20 30 40 50\ny", *seen)

thermostat = block("reg bool heat = false;\nif (t < 19.0) { heat = true; }\nif (t > 21.0) { heat = false; }\non = heat;",
                   {"t": "float"}, {"on": "bool"})
bench = Bench(show("\nThermostat", thermostat))
seen = []
for value in (18, 20, 22, 20, 18, 20):
    bench["%AIN0"] = value
    bench.step()
    bench.step()
    seen.append(int(bench["%DOUT0"]))
print("t  18 20 22 20 18 20\non", *(f"{v:2d}" for v in seen))
