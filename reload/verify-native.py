"""Read-only checks of the reload ABI and manual firing in the supported EXE."""
import hashlib
import pathlib
import re
import struct
import sys


def verify(path):
    blob = pathlib.Path(path).read_bytes()
    assert hashlib.sha256(blob).hexdigest() == (
        "c83423b8b5003297869bc1f2cca73ca4336caedd3cd45a3867ab205406dafa8d"
    ), "Unsupported executable"
    pe = struct.unpack_from("<I", blob, 0x3C)[0]
    count = struct.unpack_from("<H", blob, pe + 6)[0]
    optional = pe + 24
    base = struct.unpack_from("<I", blob, optional + 28)[0]
    start = optional + struct.unpack_from("<H", blob, pe + 20)[0]
    sections = [struct.unpack_from("<IIII", blob, start + i * 40 + 8)
                for i in range(count)]

    def read(rva, size):
        for _, address, raw_size, raw in sections:
            offset = rva - address
            if 0 <= offset and offset + size <= raw_size:
                return blob[raw + offset:raw + offset + size]
        raise AssertionError(f"Unmapped RVA {rva:#x}")

    source = (pathlib.Path(__file__).parent / "src/reload_game.cpp").read_text()
    constants = dict(re.findall(r"(k\w+)\s*=\s*(0x[0-9A-Fa-f]+)", source))
    prefixes = dict(re.findall(r"unsigned char (\w+)\[\]\{([^}]+)\}", source))
    signatures = re.findall(r"Signature\((0x[0-9A-Fa-f]+|k\w+),(\w+)\)", source)
    assert len(signatures) == 15, "An ABI dependency was added; extend verification"
    for address, name in signatures:
        rva = int(constants.get(address, address), 16)
        expected = bytes(int(value.strip(), 0) for value in prefixes[name].split(","))
        assert read(rva, len(expected)) == expected, f"Original prefix: {name}"

    slots = {0x2F0: 0x10FA00, 0x2F4: 0x2D1350, 0x2EC: 0x10FAE0,
             0x2F8: 0x10FA20, 0x254: 0x111220}
    for table in (0x7985CC, 0x7991E4, 0x79AC7C):
        for offset, rva in slots.items():
            actual = struct.unpack("<I", read(table - base + offset, 4))[0]
            assert actual == base + rva, f"Weapon vtable {table:#x}+{offset:#x}"

    # Native FireRound decrements loaded count only with +D8 enabled, and
    # operation == WO_MANUAL clears readiness. No downloaded disassembler needed.
    bookkeeping = bytes.fromhex(
        "8a86d800000084c0741f8b8e940000008b86a80000004983f801"
        "898e940000007507c6869800000000"
    )
    assert read(0x114B61, len(bookkeeping)) == bookkeeping, "Manual firing ABI"
    magazine = (pathlib.Path(__file__).parent / "src/native_magazine.cpp").read_text()
    native_prefixes = re.findall(r'\{(0x[0-9A-Fa-f]+),"([0-9a-f]+)"\}', magazine)
    assert len(native_prefixes) == 22, "Extend native magazine ABI verification"
    for address, signature in native_prefixes:
        expected = bytes.fromhex(signature)
        assert read(int(address, 16), len(expected)) == expected, f"Magazine ABI {address}"
    # Retail SetPrim returns no boolean: after marking bounds it only pops
    # registers and returns. Its AL can be zero for a successfully set handle.
    assert read(0x31E0F, 17) == bytes.fromhex("397e687407814e3c000010005f5ec20400")
    assert read(0x174D2D, 3) == bytes.fromhex("c20800"), "CRigidBody::GetVertices stack ABI"
    assert read(0x24C480, 7) == bytes.fromhex("83b95c01000014"), "Custom visible-bone count at +15C, maximum 20"
    assert read(0x2493C1, 9) == bytes.fromhex("8b8168010000c20400"), "Base shell selector is +168, never custom magazine override"
    assert struct.unpack("<I",read(0x374084+0x114,4))[0]==base+0xE6CB0, "Static magazine class-call disable slot"
    assert read(0x785A0, 16) == bytes.fromhex("8b44240881ecb8000000538bd98b4804"), "Rigid part render context ABI"
    for table in (0x362CF4, 0x366244):
        assert struct.unpack("<I", read(table + 0x18, 4))[0] == base + 0x785A0
    assert read(0x189A7F, 5) == bytes.fromhex("5e59c21000"), "Header::DePackQuats returns four stack arguments"
    for table, method in ((0x399F54, 0x2493B0), (0x39A30C, 0x24C1D0)):
        assert struct.unpack("<I", read(table + 0x338, 4))[0] == base + method
    # Actual DuplicateInit tail: SetMatPos then DoInit before returning. This
    # sequence is also executed by the x86 adapter regression fixture.
    duplicate_init = bytes.fromhex(
        "8b5424148b0156528b542418528b54241052ff90900100008bf085f675045ec21400"
        "8b4c240c85c974148b44241085c0740c8b1650518bceff92940000008b068bceff5040"
        "f6d81bc023c65ec21400")
    assert read(0xE6670, len(duplicate_init)) == duplicate_init, "Magazine clone lifecycle ABI"
    assert read(0x24DC9B, 10) == bytes.fromhex("6a018bc8ff9238030000"), "Reload must request the magazine effect (true), not fired shells"
    assert read(0x24D13C, 9) == bytes.fromhex("8bce52ff9030010000"), "Rigid body Activate before velocity"
    print("PASS original reload EXE: SHA256, 15 prefixes, 3 weapon vtables, "
          "loaded-ammo spending, manual chamber reset, 22 magazine prefixes, native body suspension, standalone draw flags, shell selector, detached collision hull ABI, custom upgrade bones and full clone lifecycle")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Usage: python " + sys.argv[0] + " GAME_EXE")
    verify(sys.argv[1])
