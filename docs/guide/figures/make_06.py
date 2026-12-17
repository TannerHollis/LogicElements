from kit import AMBER, BLUE, GREEN, INK, RED, SOFT, TEAL, VIOLET, Figure

f = Figure(670, 196)
steps = [("Read", "parse JSON, work out\nvariables", BLUE), ("Expand", "turn HDL blocks\ninto elements", BLUE), ("Optimize", "fold, merge, fuse,\nremove", AMBER), ("Order", "sources before\nconsumers", BLUE),
         ("Place", "an address for\nevery signal", BLUE), ("Emit", "instructions and\nstate image", BLUE), ("Check", "board limits and\ntiming", RED), ("Pack", "chunks, checksums,\nsignature", GREEN)]
for i, (title, detail, color) in enumerate(steps):
    x, y = 10 + (i % 4) * 168, 14 + (i // 4) * 92
    f.box(x, y, 146, 66, title, detail, color)
    if i % 4 < 3:
        f.arrow((x + 146, y + 33), (x + 166, y + 33))
f.arrow((587, 80), (587, 93), (83, 93), (83, 104))
f.save("06-pipeline")

f = Figure(670, 96)
f.cells(15, 22, 36, [("60", "opcode: CMP_GT", 106, BLUE), ("00", "modifier", 86, VIOLET), ("01 80", "input a: %F1", 148, TEAL), ("00 80", "input b: %F0", 148, TEAL), ("02 40", "output: %B2", 152, GREEN)], 12)
f.text(15, 11, "8 bytes, low byte first", 10, SOFT, "start")
f.save("06-instruction")
