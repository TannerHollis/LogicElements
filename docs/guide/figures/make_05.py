from kit import INK, SOFT, Figure

f = Figure(670, 186)
for i, (x, rows) in enumerate(((12, ("10", "0", "0", "0")), (232, ("20", "10", "0", "0")), (452, ("30", "20", "10", "10")))):
    f.group(x, 8, 206, 138, f"Scan {i + 1}")
    for j, (name, value) in enumerate((("x", rows[0]), ("s0", ("0", "10", "20")[i]), ("s1", ("0", "0", "10")[i]), ("y", ("0", "0", "10")[i]))):
        f.cells(x + 14 + j * 45, 44, 34, [(value, name, 38)])
    f.arrow((x + 33, 100), (x + 33, 122), (x + 78, 122), (x + 78, 100))
    f.arrow((x + 92, 100), (x + 92, 122), (x + 123, 122), (x + 123, 100))
for x in (219, 439):
    f.arrow((x, 61), (x + 12, 61))
f.text(335, 168, "Boxes: values that the scan reads.  Arrows: what the registers take at its end.", 11, SOFT)
f.save("05-registers")

f = Figure(670, 168)
f.box(10, 30, 218, 106)
for i, line in enumerate(("if (t < 19.0) {", "    heat = true;", "}")):
    f.text(28, 62 + i * 19, line.replace(" ", " "), 12, INK, "start", mono=True)
f.arrow((234, 83), (280, 83), label="becomes")
cmp = f.element(304, 22, "CMP", "CMP_LT", "a b")
f.text(298, cmp["a"][1], "t", 11, SOFT, "end")
f.text(298, cmp["b"][1], "19", 11, SOFT, "end")
mux = f.element(470, 48, "MUX", "MUX", "sel in0 in1")
f.wire(cmp["out>"], mux["sel"])
f.line((424, mux["in0"][1]), mux["in0"])
f.line((424, mux["in1"][1]), mux["in1"])
f.text(418, mux["in0"][1], "heat, as it was", 11, SOFT, "end")
f.text(418, mux["in1"][1], "true", 11, SOFT, "end")
f.arrow(mux["out>"], (620, mux["out>"][1]))
f.text(626, mux["out>"][1], "heat", 11, INK, "start")
f.save("05-mux")
