from kit import AMBER, BLUE, GREEN, INK, RED, SOFT, TEAL, VIOLET, Figure

f = Figure(670, 176)
f.box(10, 16, 190, 62, "Board profile", "type VOTE_2OO3, number 0x84,\ninputs A, B, C, output Out", AMBER)
f.box(240, 16, 190, 62, "Compiler", "checks the ports, and writes\na call to number 0x84", BLUE)
f.box(470, 16, 190, 62, "Virtual machine", "sees a number of 0x80 or\nmore, and asks the port", GREEN)
f.arrow((200, 47), (238, 47))
f.arrow((430, 47), (468, 47))
f.box(350, 116, 310, 50, "ext_call in your port", "reads the inputs, runs your C, writes the output", VIOLET)
f.arrow((565, 78), (565, 114), both=True)
f.save("16-call")
