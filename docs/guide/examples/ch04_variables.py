"""Variables, aliases, and what the compiler refuses."""
from bench import Bench, compile_circuit, load_circuit

for delay in (0.5, 2.0):
    circuit = load_circuit("pump.json")
    circuit["variables"]["TRIP_DELAY_S"] = delay
    bench = Bench(compile_circuit(circuit))
    bench["%IN0"], bench["%AIN0"] = True, 3500
    bench.step()
    bench["%IN0"] = False
    print(f"TRIP_DELAY_S = {delay}: the pump stops after {bench.run_until('%OUT0', False):.2f} s")

circuit = load_circuit("pump.json")
circuit["aliases"] = {"PUMP": "%OUT0", "AMPS": "%AIN0"}
bench = Bench(compile_circuit(circuit))
print(f"PUMP is at 0x{bench.address('%PUMP'):04X}, AMPS is at 0x{bench.address('%AMPS'):04X}")


def attempt(what: str, change) -> None:
    broken = load_circuit("pump.json")
    change(broken)
    try:
        compile_circuit(broken)
        print(f"{what}: accepted")
    except ValueError as error:
        print(f"{what}: {error}".strip())


def circular(c): c["variables"] = {"A": "B", "B": "A", "TRIP_DELAY_S": 2.0}
def missing(c): c["variables"]["TRIP_DELAY_S"] = "BASE * 2"
def ghost_property(c): c["elements"][5]["preset"] = "%NOWHERE% * 1000"
def double_driver(c): c["elements"][-1]["address"] = "%Q0"
def misspelled_net(c): c["nets"][0]["inputs"][0]["name"] = "HIHG"
def unknown_type(c): c["elements"][4]["type"] = "CMP_GREATER"


attempt("Two variables that need each other", circular)
attempt("A variable that uses an unknown name", missing)
attempt("A property that uses an unknown name", ghost_property)
attempt("Two elements that drive %Q0", double_driver)
attempt("A net to an element that isn't there", misspelled_net)
attempt("An unknown element type", unknown_type)

print("\nThe address field of a pin")
for written in ("%I3", "%IN3"):
    pins = {"elements": [{"name": "A", "type": "DIGITALINPUT", "address": written}, {"name": "B", "type": "DIGITALOUTPUT", "address": "%Q0"}],
            "nets": [{"output": {"name": "A", "port": "out"}, "inputs": [{"name": "B", "port": "in"}]}]}
    for pin in range(4):
        bench = Bench(compile_circuit(pins))
        bench[f"%IN{pin}"] = True
        bench.step()
        if bench["%OUT0"]:
            print(f"  {written} reads pin {pin}")
