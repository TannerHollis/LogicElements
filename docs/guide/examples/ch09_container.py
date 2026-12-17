"""Takes a .lebin apart, damages it, and signs it."""
import struct
import zlib

from bench import Bench, compile_file, le_compiler


def chunks(data: bytes):
    at = 20
    while at < len(data):
        tag, length, crc, _ = struct.unpack_from("<4sIII", data, at)
        yield tag.decode(), at, length, crc, data[at + 16:at + 16 + length]
        at += 16 + length


if __name__ == "__main__":
    program = compile_file("pump.json")
    magic, version, flags, total, count, _, header_crc = struct.unpack_from("<4sHHIHHI", program)
    print(f"magic {magic[::-1].decode()}, version {version}, flags {flags}, {total} bytes, {count} chunks")
    for tag, at, length, crc, body in chunks(program):
        print(f"{tag}  at {at:3d}  {length:3d} bytes  crc {crc:08X}  {'ok' if zlib.crc32(body) == crc else 'BAD'}")

    first = next(body for tag, _, _, _, body in chunks(program) if tag == "INST")[8:16]
    print("second instruction:", first.hex(" "), "->", struct.unpack("<BBHHH", first))

    damaged = bytearray(program)
    damaged[100] ^= 0x01
    try:
        Bench(bytes(damaged))
    except RuntimeError as error:
        print("one flipped bit:", error)

    public, secret = le_compiler.generate_keypair(bytes(range(32)))
    signed = le_compiler.sign_container(program, secret)
    print(f"signed: {len(program)} -> {len(signed)} bytes, last chunk {list(chunks(signed))[-1][0]}")
