from kit import SOFT, Figure

f = Figure(670, 196)
steps = [("Read", "parse JSON, work out\nvariables"), ("Expand", "turn HDL blocks\ninto elements"), ("Optimize", "fold, merge, fuse,\nremove"), ("Order", "sources before\nconsumers"),
         ("Place", "an address for\nevery signal"), ("Emit", "instructions and\nstate image"), ("Check", "board limits and\ntiming"), ("Pack", "chunks, checksums,\nsignature")]
for i, (title, detail) in enumerate(steps):
    x, y = 10 + (i % 4) * 168, 14 + (i // 4) * 92
    f.box(x, y, 146, 66, title, detail)
    if i % 4 < 3:
        f.arrow((x + 146, y + 33), (x + 166, y + 33))
f.arrow((587, 80), (587, 93), (83, 93), (83, 104))
f.save("06-pipeline")

f = Figure(670, 96)
f.cells(15, 22, 36, [("60", "opcode: CMP_GT", 106), ("00", "modifier", 86), ("01 80", "input a: %F1", 148), ("00 80", "input b: %F0", 148), ("02 40", "output: %B2", 152)], 12)
f.text(15, 11, "8 bytes, low byte first", 10, SOFT, "start")
f.save("06-instruction")
