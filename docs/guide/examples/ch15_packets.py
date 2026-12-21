"""Talks to a simulated board in packets: ping, upload, select, start, set a signal, read back, fetch a record, and list changes."""
import ctypes as ct
import struct

from bench import bench_library, compile_circuit, compile_file, load_circuit

board = bench_library()
board.bench_board()
REPLY = {0x80: "ACK", 0x8F: "NACK", 0x81: "PONG", 0x82: "CAPS", 0xA0: "IMAGE"}


def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = (crc << 1 ^ 0x1021 if crc & 0x8000 else crc << 1) & 0xFFFF
    return crc


def packet(command: int, payload: bytes = b"", sequence: int = 1) -> bytes:
    body = struct.pack("<BBH", command, sequence, len(payload)) + payload
    return b"\xAA" + body + struct.pack("<H", crc16(body))


def ask(command: int, payload: bytes = b"") -> tuple[int, bytes]:
    sent, reply = packet(command, payload), ct.create_string_buffer(8192)
    size = board.bench_exchange(sent, len(sent), reply, 8192)
    got = reply.raw[:size]
    assert struct.unpack("<H", got[-2:])[0] == crc16(got[1:-2])
    return got[1], got[5:-2]


def say(what: str, answer: tuple[int, bytes]) -> None:
    print(f"{what:<34} {REPLY[answer[0]]:<5} {answer[1][:8].hex(' ')}")


def upload(data: bytes, slot: int) -> tuple[int, bytes]:
    answer = ask(0x10, struct.pack("<IB", len(data), slot))
    if answer[0] != 0x80:
        return answer
    for at in range(0, len(data), 64):
        ask(0x11, struct.pack("<H", at) + data[at:at + 64])
    return ask(0x12)


print("PING on the wire:", packet(0x01).hex(" "))
say("PING", ask(0x01))
caps = ask(0x02)[1]
print(f"CAPS: {caps[3:35].rstrip(bytes(1)).decode()}, {struct.unpack_from('<I', caps, 45)[0]} bytes of workspace, "
      f"{caps[49]} slots of {struct.unpack_from('<I', caps, 50)[0]} bytes, active slot {caps[54]}")
program = compile_file("pump.json")
broken = bytearray(program)
broken[100] ^= 1
say("Upload to the active slot 0", upload(program, 0))
say("Upload a damaged file to slot 1", upload(bytes(broken), 1))
say("Upload the pump to slot 1", upload(program, 1))
say("Select slot 1", ask(0x15, b"\x01"))
say("Start", ask(0x30, b"\x01"))
say("Set START to on", ask(0x40, struct.pack("<HB", 0x0000, 1)))
board.bench_step(10_000)
kind, image = ask(0x20)
bits = [image[i // 8] >> i % 8 & 1 for i in range(4)]
say("Read the image", (kind, image))
print(f"inputs {bits[:2]}, outputs {bits[2:]}")

say("Reset", ask(0x30, b"\x03"))
say("Start", ask(0x30, b"\x01"))
print("status of the next scan:", board.bench_step(20_000))

# A board that records the start of the pump
circuit = load_circuit("pump.json")
circuit["event_recorder"] = {
    "trigger": "START",
    "levels": [{"length": 8, "pre_trigger": 3, "registers": ["START", "STOP", "RUN"]}]}
program = compile_circuit(circuit)
print(f"\nwith a recorder: {len(program)} bytes")
say("Upload to slot 2", upload(program, 2))
say("Select slot 2", ask(0x15, b"\x02"))
say("Start", ask(0x30, b"\x01"))


def status() -> tuple:
    """State of level 0, its rows, the row of the trigger, bytes in a row, and the number of the record."""
    data = ask(0x50, b"\x00")[1]
    samples, trigger_row, row_bytes = struct.unpack_from("<3H", data, 14)
    return data[4], samples, trigger_row, row_bytes, struct.unpack_from("<I", data, 24)[0]


now = 100_000
for scan in range(12):
    board.bench_set_bool(0x0000, 5 <= scan < 7)  # START is on for two scans
    now += 10_000
    board.bench_step(now)
    if scan in (4, 5, 11):
        print(f"after scan {scan:>2}: state {status()[0]}")

state, samples, trigger_row, row_bytes, record = status()
rows = b""
while len(rows) < samples * row_bytes:
    rows += ask(0x51, struct.pack("<BII", 0, record, len(rows)))[1][9:]
print("   ms  START STOP RUN")
for row in range(samples):
    time, *values = struct.unpack_from("<Q3B", rows, row * row_bytes)
    print(f"{time / 1000:>5.0f}  {values[0]:^5} {values[1]:^4} {values[2]:^3}{'  <- trigger' if row == trigger_row else ''}")
say("Wait for the next one", ask(0x52, b"\x00"))
print("state", status()[0])

# A board that lists every change of three signals
circuit = load_circuit("pump.json")
circuit["ser"] = {"capacity": 20, "channels": ["START", "STOP", {"address": "RUN", "trigger": "both"}]}
program = compile_circuit(circuit)
print(f"\nwith a list of changes: {len(program)} bytes")
say("Upload to slot 1", upload(program, 1))
say("Select slot 1", ask(0x15, b"\x01"))
say("Start", ask(0x30, b"\x01"))
for scan in range(400):
    board.bench_set_bool(0x0000, 100 <= scan < 118)
    board.bench_set_bool(0x0001, 350 <= scan < 362)
    now += 10_000
    board.bench_step(now)

last = 0
print("number  time (ms)  signal")
while events := ask(0x59, struct.pack("<I", last))[1][4:]:
    for time, last, address, channel, value in struct.iter_unpack("<QIHBB", events):
        print(f"{last:>6}  {time / 1000:>9.0f}  {['START', 'STOP', 'RUN'][channel]:<5} {'on' if value else 'off'}")
print(f"newest change: {struct.unpack_from('<I', ask(0x58)[1], 8)[0]}")
