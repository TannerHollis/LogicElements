from kit import Figure

f = Figure(670, 176)
f.box(10, 16, 190, 62, "Board profile", "type VOTE_2OO3, number 3,\ninputs A, B, C, output Out")
f.box(240, 16, 190, 62, "Compiler", "checks the ports, and writes\na call to your function 3")
f.box(470, 16, 190, 62, "Virtual machine", "sees that the function is\nyours, and asks the port")
f.arrow((200, 47), (238, 47))
f.arrow((430, 47), (468, 47))
f.box(350, 116, 310, 50, "ext_call in your port", "reads the inputs, runs your C, writes the output")
f.arrow((565, 78), (565, 114), both=True)
f.save("16-call")
