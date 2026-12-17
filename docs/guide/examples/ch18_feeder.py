"""The full walkthrough: check the feeder program against a board, sign it, and test it on a simulated fault."""
import json
import math

from bench import ROOT, Bench, le_compiler, load_circuit

board = json.loads((ROOT / "ports/stm32/stm32f401.leconfig").read_text(encoding="utf-8"))
compiler = le_compiler.LeCompiler(board_profile=board)
program = compiler.compile(load_circuit("feeder.json"))
print(f"{compiler.instruction_count} instructions, {len(program)} bytes, {compiler.state_img_len} bytes of state")
print(f"estimated scan {compiler.estimated_exec_us:.1f} us, period {1e6 / 960:.1f} us")

_, secret = le_compiler.generate_keypair(bytes(range(32)))
signed = le_compiler.sign_container(program, secret)
print(f"signed file: {len(signed)} bytes")

bench, phase = Bench(signed), 0


def current(rms: float, seconds: float, until_trip: bool = False) -> bool:
    global phase
    for _ in range(round(seconds * 960)):
        bench["%AIN0"] = rms * math.sqrt(2) * math.sin(2 * math.pi * phase / 16)
        phase += 1
        bench.step()
        if until_trip and bench["%TRIP"]:
            return True
    return False


def show(what: str) -> None:
    print(f"{bench.seconds:7.3f} s  {what:<30} {bench['%AMPS'] / math.sqrt(2):6.2f} A rms  trip={bench['%TRIP']:d}")


current(3, 2)
show("3 A load for 2 s")
current(20, 1)
show("20 A fault for 1 s")
current(3, 5)
show("fault cleared elsewhere, 5 s")
current(20, 10, until_trip=True)
show("20 A fault that stays")
current(0, 0.5)
show("breaker open")
bench["%RESET"] = True
current(0, 0.01)
show("RESET pressed")
