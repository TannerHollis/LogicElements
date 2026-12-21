"""A custom node: two-out-of-three voting that the simulator's board layer implements in C."""
from itertools import product

from bench import Bench, le_compiler

board = {"device": {"name": "Simulator"},
         "custom_nodes": [{"type_id": "VOTE_2OO3", "function_id": 3,
                           "inputs": [{"name": n, "type": "bool"} for n in "ABC"], "outputs": [{"name": "Out", "type": "bool"}]}]}
circuit = {"name": "Vote",
           "elements": [*({"name": f"S{i}", "type": "DIGITALINPUT", "address": f"%DIN{i}"} for i in range(3)),
                        {"name": "VOTE", "type": "VOTE_2OO3"}, {"name": "TRIP", "type": "DIGITALOUTPUT", "address": "%DOUT0"}],
           "nets": [*({"output": {"name": f"S{i}", "port": "out"}, "inputs": [{"name": "VOTE", "port": "ABC"[i]}]} for i in range(3)),
                    {"output": {"name": "VOTE", "port": "Out"}, "inputs": [{"name": "TRIP", "port": "in"}]}]}

compiler = le_compiler.LeCompiler(board_profile=board)
bench = Bench(compiler.compile(circuit))
print("\n".join(line.rstrip() for line in compiler.disassembly_text.splitlines() if line.startswith("[0")))
for sensors in product((0, 1), repeat=3):
    for i, value in enumerate(sensors):
        bench[f"%DIN{i}"] = value
    bench.step()
    print(*sensors, "->", int(bench["%DOUT0"]))
