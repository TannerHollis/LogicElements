import math

from kit import AMBER, BLUE, GREEN, INK, RED, SOFT, TEAL, VIOLET, Figure  # first, because it finds the examples
from bench import Bench, compile_file
from make_03 import traces

bench, amps, trip, phase = Bench(compile_file("feeder.json")), [], [], 0
for rms, seconds in ((3, 2), (20, 1), (3, 5), (20, 10), (0, 1)):
    for _ in range(seconds * 960):
        bench["%AIN0"] = rms * math.sqrt(2) * math.sin(2 * math.pi * phase / 16)
        phase += 1
        bench.step()
        amps.append((bench.seconds, bench["%AMPS"] / math.sqrt(2)))
        trip.append((bench.seconds, float(bench["%TRIP"])))
        if rms == 20 and bench["%TRIP"]:
            break
f = Figure(670, 136)
end = bench.seconds
traces(f, 84, 14, 560, end, [("Amperes", amps[::4] + amps[-1:], 22, AMBER), ("TRIP", trip[::4] + trip[-1:], 1, RED)])
f.save("18-run")
