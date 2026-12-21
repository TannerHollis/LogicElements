"""The guided tour: start the pump, overload it, and watch the timer stop it."""
from bench import Bench, compile_file

bench = Bench(compile_file("pump.json"))


def amps(value: float) -> None:
    bench["%AIN0"] = value / 200 * 4095


def show(what: str) -> None:
    print(f"{bench.seconds:6.2f} s  {what:<26} pump={bench['%DOUT0']:d}  alarm={bench['%DOUT1']:d}")


show("power on")
bench["%DIN0"] = True
bench.run(0.1)
bench["%DIN0"] = False
show("START pressed for 0.1 s")
amps(80)
bench.run(1.0)
show("80 A for 1 s")
amps(150)
trip = bench.run_until("%DOUT0", False)
show(f"150 A: stopped after {trip:.2f} s")
amps(0)
bench.run(1.0)
show("0 A for 1 s")
bench["%DIN0"] = True
bench.step()
show("START pressed again")
