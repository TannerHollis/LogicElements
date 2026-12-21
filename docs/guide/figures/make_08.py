from kit import INK, RED, SOFT, Figure

f = Figure(670, 172)
x0, w = 30, 290
for k in range(2):
    x = x0 + k * (w + 10)
    f.cells(x, 44, 42, [("Read", "", 44), ("Run the instructions", "", 130), ("Write", "", 46)], 11)
    f.add(f'<rect x="{x + 220}" y="44" width="80" height="42" fill="none" stroke="{INK}" stroke-dasharray="4 3"/>')
    f.text(x + 260, 65, "free time", 10.5, SOFT)
f.arrow((x0, 26), (x0 + w + 10, 26), both=True, label="one period, such as 10 ms", above=9)
f.text(x0, 106, "pins to image", 10, SOFT, "start")
f.text(x0 + 220, 106, "image to pins", 10, SOFT, "end")
for px, dw, label in ((250, 34, "missed"), (306, 90, "seen by the second scan")):
    f.line((px - 12, 150), (px, 150), (px, 132), (px + dw, 132), (px + dw, 150), (px + dw + 12, 150), width=1.3)
    f.text(px + dw / 2, 164, label, 10, RED if label == "missed" else INK)
f.text(30, 141, "a signal on an input pin", 10.5, SOFT, "start")
f.save("08-scan")

f = Figure(670, 92)
f.cells(12, 24, 38, [("DIN", "bits", 52), ("DOUT", "bits", 52), ("B", "bits", 72), ("F", "32-bit float", 104), ("N", "32-bit integer", 88), ("C", "two floats", 88),
                     ("AIN", "raw and scaled", 104), ("AOUT", "float", 84)], 12)
f.text(12, 12, "One block of static memory, cut to the sizes that the program asks for", 10.5, SOFT, "start")
f.save("08-memory")
