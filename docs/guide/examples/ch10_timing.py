"""The timing budget, multi-rate execution, and scans that come at the wrong time."""
import json

from bench import ROOT, Bench, compile_circuit, compile_file, le_compiler, load_circuit

board = json.loads((ROOT / "ports/stm32/stm32f401.leconfig").read_text(encoding="utf-8"))
compiler = le_compiler.LeCompiler(board_profile=board)
compiler.compile(load_circuit("pump.json"))
print(f"pump: {compiler.abstract_cycles} cycles, {compiler.estimated_exec_us:.2f} us on the STM32F401 profile")

feeder = load_circuit("feeder.json")
compiler.compile(feeder)
print(f"feeder: {compiler.abstract_cycles} cycles, {compiler.estimated_exec_us:.2f} us of a {1e6 / feeder['scan_rate_hz']:.2f} us period")
feeder["scan_rate_hz"] = 25000
try:
    compiler.compile(feeder)
except ValueError as error:
    print(error)

bench = Bench(compile_file("pump.json"))
bench.lib.bench_enforce(1)
print("on time:", bench.lib.bench_step(10_000), bench.lib.bench_step(20_000), " 1 us late:", bench.lib.bench_step(30_001))

flow = {
    "name": "Flow", "scan_rate_hz": 1000,
    "elements": [{"name": "X", "type": "ANALOGINPUT", "channel": 0, "mode": "raw"},
                 {"name": "TOTAL", "type": "TOTALIZER", "time_base_sec": 1.0},
                 {"name": "OUT", "type": "ANALOGOUTPUT", "channel": 0}],
    "nets": [{"output": {"name": "X", "port": "out"}, "inputs": [{"name": "TOTAL", "port": "in"}]},
             {"output": {"name": "TOTAL", "port": "out"}, "inputs": [{"name": "OUT", "port": "in"}]}],
}
for label, options in (("every scan", {}), ("multi-rate", {"enable_multi_rate": True, "rate_med_div": 10, "rate_slow_div": 100})):
    bench = Bench(compile_circuit(flow, **options))
    bench["%AIN0"] = 2.0
    bench.run(10)
    print(f"2.0 per second for 10 s, {label}: {bench['%AOUT0']:.3f}")
