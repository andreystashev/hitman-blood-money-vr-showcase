"""Read-only profile verification for the native two-hand laser adapter."""
import hashlib
from pathlib import Path
import struct
import sys


def verify(path):
    blob = Path(path).read_bytes()
    assert hashlib.sha256(blob).hexdigest() == "c83423b8b5003297869bc1f2cca73ca4336caedd3cd45a3867ab205406dafa8d"
    pe = struct.unpack_from("<I", blob, 0x3C)[0]
    optional = pe + 24
    start = optional + struct.unpack_from("<H", blob, pe + 20)[0]
    sections = [struct.unpack_from("<IIII", blob, start + i * 40 + 8)
                for i in range(struct.unpack_from("<H", blob, pe + 6)[0])]

    def read(va, size):
        for _, rva, raw_size, raw in sections:
            offset = va - 0x400000 - rva
            if 0 <= offset and offset + size <= raw_size:
                return blob[raw + offset:raw + offset + size]
        raise AssertionError(f"Unmapped native address {va:#x}")

    checks = {
        0x652270: "81ece000000053578bf98b4714",
        0x652220: "8b415483c15483ec1883f8047338",
        0x433FC0: "8b542404",
        0x651DC0: "8b014083f8047601cc",
        0x652611: "895f54",
        0x652644: "c706f4cc7900",
        0x62FDAD: "e86e240200",  # Native first gun submits a ray.
        0x62FDC2: "e859240200",  # Native second gun submits a ray.
        0x790AE0: "724c6173657241696d00",  # rLaserAim
    }
    for address, text in checks.items():
        expected = bytes.fromhex(text)
        assert read(address, len(expected)) == expected, f"Native laser profile at {address:#x} differs"
    assert struct.unpack("<I", read(0x79CCF4 + 0xE0, 4))[0] == 0x652270, "Laser class render virtual differs"
    print("PASS native laser EXE profile: display ABI, shared effect class, four-ray queue, frame drain and original dual-weapon submissions.")


if __name__ == "__main__":
    try:
        verify(sys.argv[1])
    except (AssertionError, OSError, struct.error) as error:
        print(f"FAIL native laser profile: {error}", file=sys.stderr)
        sys.exit(1)
