"""What each optimization level does to the same circuit."""
from bench import le_compiler

IN = lambda name, i: {"name": name, "type": "DIGITALINPUT", "address": f"%DIN{i}"}
WIRE = lambda source, *targets: {"output": {"name": source, "port": "out"}, "inputs": [{"name": n, "port": p} for n, p in targets]}

circuit = {
    "name": "Redundant",
    "elements": [
        IN("A", 0), IN("B", 1), {"name": "YES", "type": "CONSTANT", "dataType": "bool", "value": True},
        {"name": "X", "type": "ANALOGINPUT", "channel": 0, "mode": "raw"}, {"name": "Y", "type": "ANALOGINPUT", "channel": 1, "mode": "raw"},
        {"name": "NOT_B", "type": "NOT"}, {"name": "G1", "type": "AND"}, {"name": "G2", "type": "AND"},
        {"name": "G3", "type": "AND"}, {"name": "G4", "type": "OR"}, {"name": "UNUSED", "type": "XOR"},
        {"name": "PRODUCT", "type": "MUL"}, {"name": "SUM", "type": "ADD"},
        {"name": "O0", "type": "DIGITALOUTPUT", "address": "%DOUT0"}, {"name": "O1", "type": "ANALOGOUTPUT", "channel": 0},
    ],
    "nets": [
        WIRE("B", ("NOT_B", "in"), ("UNUSED", "b")), WIRE("A", ("G1", "a"), ("G2", "a"), ("UNUSED", "a")),
        WIRE("NOT_B", ("G1", "b"), ("G2", "b")), WIRE("YES", ("G3", "b")), WIRE("G1", ("G3", "a")),
        WIRE("G3", ("G4", "a")), WIRE("G2", ("G4", "b")), WIRE("G4", ("O0", "in")),
        WIRE("X", ("PRODUCT", "a"), ("SUM", "b")), WIRE("Y", ("PRODUCT", "b")), WIRE("PRODUCT", ("SUM", "a")), WIRE("SUM", ("O1", "in")),
    ],
}

for name, level in (("-O0", 0), ("-O1", 1), ("-O2", 2), ("-Os", 3)):
    compiler = le_compiler.LeCompiler(opt_level=level)
    program = compiler.compile(circuit)
    print(f"{name}: {compiler.instruction_count} instructions, {compiler.abstract_cycles} cycles, {len(program)} bytes")
    print("\n".join(line.rstrip() for line in compiler.disassembly_text.splitlines() if line.startswith("[0")))
