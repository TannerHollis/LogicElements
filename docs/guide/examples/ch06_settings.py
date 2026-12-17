"""Where a setting lives in the program file: compile twice with different delays, and compare."""
import struct

from bench import compile_circuit, load_circuit
from ch09_container import chunks

circuit = load_circuit("pump.json")
files = []
for delay in (2.0, 5.0):
    circuit["variables"]["TRIP_DELAY_S"] = delay
    files.append(compile_circuit(circuit))
print("sizes:", *map(len, files))
for (tag, _, _, _, old), (_, _, _, _, new) in zip(*map(chunks, files)):
    changed = [i for i, (a, b) in enumerate(zip(old, new)) if a != b]
    print(f"{tag}: {'same' if not changed else f'bytes {changed} differ'}")
    if tag == "SIMG":
        at = changed[0]
        print("  as 32-bit numbers:", *(struct.unpack_from("<I", body, at)[0] for body in (old, new)), "ms")
