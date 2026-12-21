"""Variables, aliases, and what the compiler refuses."""
from bench import Bench, compile_circuit, load_circuit
from le_compiler import LeCompiler

for delay in (0.5, 2.0):
    circuit = load_circuit("pump.json")
    circuit["variables"]["TRIP_DELAY_S"] = delay
    bench = Bench(compile_circuit(circuit))
    bench["%DIN0"], bench["%AIN0"] = True, 3500
    bench.step()
    bench["%DIN0"] = False
    print(f"TRIP_DELAY_S = {delay}: the pump stops after {bench.run_until('%DOUT0', False):.2f} s")

circuit = load_circuit("pump.json")
circuit["aliases"] = {"PUMP": "%DOUT0", "AMPS": "%AIN0"}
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
def double_driver(c): c["elements"][-1]["address"] = "%DOUT0"
def misspelled_net(c): c["nets"][0]["inputs"][0]["name"] = "HIHG"
def misspelled_port(c): c["nets"][0]["inputs"][0]["port"] = "q"
def misspelled_property(c): c["elements"][5]["presett"] = c["elements"][5].pop("preset")
def unknown_type(c): c["elements"][4]["type"] = "CMP_GREATER"
def two_sources(c): c["nets"].append({"output": {"name": "STOP", "port": "out"}, "inputs": [{"name": "HIGH", "port": "a"}]})
def wrong_pin(c): c["elements"][0]["address"] = "%DOUT0"

def unknown_word(c): c["elements"][5]["rate"] = "sllow"
def out_of_range(c): c["elements"][5]["preset"] = -5
def placed_register(c): c["elements"].append({"name": "LIMIT", "type": "FLOATREGISTER", "address": "%F0"})


attempt("Two variables that need each other", circular)
attempt("A variable that uses an unknown name", missing)
attempt("A property that uses an unknown name", ghost_property)
attempt("Two elements that drive %DOUT0", double_driver)
attempt("A net to an element that isn't there", misspelled_net)
attempt("An unknown element type", unknown_type)
attempt("A net to a port that isn't there", misspelled_port)
attempt("A property that doesn't exist", misspelled_property)
attempt("Two nets to one input", two_sources)
attempt("An output pin for an input", wrong_pin)
attempt("A word that doesn't exist", unknown_word)
attempt("A number out of range", out_of_range)
attempt("A place for a register", placed_register)

print("\nWithout the net from HIGH to OVERLOAD")
circuit = load_circuit("pump.json")
circuit["nets"] = [net for net in circuit["nets"] if net["output"]["name"] != "HIGH"]
compiler = LeCompiler()
compiler.compile(circuit)
print(next(line for line in compiler.disassembly_text.splitlines() if "TON" in line))
