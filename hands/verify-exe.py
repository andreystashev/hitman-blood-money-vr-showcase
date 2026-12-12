"""Read-only verification of the positional IK entry points; Python stdlib only."""
import hashlib
import pathlib
import struct
import sys


def main():
    path = pathlib.Path(sys.argv[1])
    blob = path.read_bytes()
    expected_hash = "c83423b8b5003297869bc1f2cca73ca4336caedd3cd45a3867ab205406dafa8d"
    digest = hashlib.sha256(blob).hexdigest()
    if digest != expected_hash:
        raise ValueError(f"Unsupported EXE SHA256: {digest}")
    if blob[:2] != b"MZ":
        raise ValueError("Missing DOS header")
    pe = struct.unpack_from("<I", blob, 0x3C)[0]
    if blob[pe:pe + 4] != b"PE\0\0":
        raise ValueError("Missing PE header")
    machine, count, timestamp = struct.unpack_from("<HHI", blob, pe + 4)
    optional_bytes = struct.unpack_from("<H", blob, pe + 20)[0]
    optional = pe + 24
    image_base = struct.unpack_from("<I", blob, optional + 28)[0]
    image_size = struct.unpack_from("<I", blob, optional + 56)[0]
    if (machine, timestamp, image_base, image_size) != (0x14C, 0x4492B845, 0x400000, 0x5C0000):
        raise ValueError("Unexpected PE build profile")

    def read(rva, size):
        for index in range(count):
            section = optional + optional_bytes + index * 40
            virtual_size, address, raw_size, raw = struct.unpack_from("<IIII", blob, section + 8)
            offset = rva - address
            if 0 <= offset and offset + size <= raw_size:
                return blob[raw + offset:raw + offset + size]
        raise ValueError(f"RVA 0x{rva:X} has no complete on-disk range")

    entries = {
        "Model::StateFit": (0x18E150, "81ec500100008bc1558ba898020000"),
        "Model::ModelSpaceBones": (0x18BBC0, "51538bd98b83940200008d4830558bd1"),
        "ZBaseGeom::GetRootTM": (0x33540, "8b4424045633f65789701c897020"),
        "ZBaseGeom::GetRootMat": (0x325E0, "5356578b7c24108bf18d5f18"),
        "ZLNKWHANDS::SetHandTarget": (0x11C660, "8b516c85d27435"),
        "Camera::ReplaceMode": (0x1E0F30,"568bf1e848ebffff8b442408"),
        "ReloadStart scope suspension": (0x1FBDC1,"e86a51feff"),
        "Native action scope restoration": (0x209B97,"e89473fdff"),
    }
    for name, (rva, signature) in entries.items():
        expected = bytes.fromhex(signature)
        actual = read(rva, len(expected))
        if actual != expected:
            raise ValueError(f"{name} signature differs: {actual.hex()}")
        print(f"PASS {name}: RVA 0x{rva:X}, VA 0x{image_base + rva:X}")
    call = read(0x75802, 5)
    if call[0] != 0xE8 or 0x75802 + 5 + struct.unpack_from("<i", call, 1)[0] != 0x18E150:
        raise ValueError("StateFit original animation callsite differs")
    print("PASS StateFit callsite: VA 0x475802; SHA256 and PE build profile match")
    print("Static verification only; no game launch, injection or headset session.")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Usage: python " + sys.argv[0] + " GAME_EXE")
    try:
        main()
    except (OSError, ValueError, struct.error) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(1)
