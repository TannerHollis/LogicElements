from kit import AMBER, BLUE, GREEN, INK, RED, SOFT, TEAL, VIOLET, Figure

f = Figure(670, 190)
f.box(10, 14, 300, 40, "Your main loop", "", SOFT)
f.box(10, 74, 300, 40, "Runtime", "same source on every board", BLUE)
f.box(10, 134, 300, 44, "Port", "le_port.c: registers of your chip", VIOLET)
f.arrow((160, 54), (160, 72))
f.arrow((160, 114), (160, 132), label="le_hal_t")
f.box(360, 14, 300, 40, "Board settings", "le_board_config.h: sizes and features", VIOLET)
f.box(360, 134, 300, 44, "Board profile", ".leconfig: the same limits, for the compiler", AMBER)
f.arrow((510, 54), (510, 132), both=True, label="must agree")
f.arrow((360, 34), (336, 34), (336, 94), (312, 94))
f.save("13-port")

f = Figure(670, 188)
for i, (name, detail, color) in enumerate((("Slot 0", "active", GREEN), ("Slot 1", "", SOFT), ("Slot 2", "", SOFT))):
    f.box(330 + i * 112, 40, 100, 48, name, detail, color)
f.box(18, 40, 120, 48, "Upload", "in chunks", BLUE)
f.box(180, 40, 112, 48, "Hidden copy", "checked here", AMBER)
f.arrow((138, 64), (178, 64))
f.arrow((292, 64), (310, 64), (310, 22), (492, 22), (492, 38), label="only if it's valid")
f.box(330, 138, 212, 42, "Virtual machine", "", GREEN)
f.arrow((380, 90), (380, 136), label="select or swap", color=GREEN)
f.save("14-slots")
