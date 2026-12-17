from kit import SOFT, Figure

f = Figure(670, 84)
f.cells(15, 16, 38, [("AA", "start", 70), ("01", "command", 80), ("01", "sequence", 80), ("00 00", "length of payload", 120), ("", "payload, 0 to 128 bytes", 170), ("44 C5", "CRC-16", 116)], 12)
f.save("15-frame")

f = Figure(670, 296)
for x, name in ((150, "Computer"), (520, "Board")):
    f.box(x - 60, 8, 120, 30, name)
    f.line((x, 38), (x, 288), width=1, dash="4 4")
y = 64
for out, label in ((True, "PROG_BEGIN: size and slot"), (False, "ACK"), (True, "PROG_CHUNK: offset and data"), (False, "ACK, and so on for each chunk"), (True, "PROG_END"), (False, "ACK, or NACK with the reason"), (True, "PROG_SELECT: slot"), (False, "ACK")):
    f.arrow(*(((152, y), (518, y)) if out else ((518, y), (152, y))), label=label, above=8)
    y += 30 if out else 32
f.text(532, 190, "checks the whole\nfile, then copies it\nto the slot", 10, SOFT, "start")
f.save("15-upload")
