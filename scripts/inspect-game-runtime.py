#!/usr/bin/env python3
"""Read-only, stdlib-only Blood Money runtime compatibility diagnostic.

Example (launch the purchased game normally through Steam first):
  python scripts/inspect-game-runtime.py --pid 1234 --exe "path/to/HitmanBloodMoney.exe" --json reports-vr/steam-runtime.json

This tool neither starts the game nor unpacks, patches, injects or suspends it.
Only the explicitly requested JSON report may be written. A ready result means
that the sampled anchors match at the selected build's EXACT RVAs; it does not
certify every mod feature. Installed hooks may replace function entry bytes, so
inspect a clean game process before attaching the VR DLLs.
"""

import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import struct
import sys


PROFILES = {
    "c83423b8b5003297869bc1f2cca73ca4336caedd3cd45a3867ab205406dafa8d": {
        "name": "reference-pc", "image_size": 0x5C0000, "timestamp": 0x4492B845,
        "packed": False, "layout": "legacy-reference",
    },
    "b45bf59665f98b6547152218f33a0fe006836290f004960a49c37918f22d2713": {
        "name": "steam-6860-build-251797", "image_size": 0x5C8000, "timestamp": 0x447EF98A,
        "packed": True, "layout": "steam-port-251797", "entry_stub": "b838779c00ffe0",
    },
    "bf5fbd3cff9b7e926a38b0719737a43fc96d42d03cfa618ee3b9ce17aee42d23": {
        "name": "retail-1.0", "image_size": 0xF5A000, "timestamp": 0x445E87C7,
        "packed": True, "layout": "retail-1.0",
    },
    "957fe9738a10cdc23c371628f36142e4cda65057f59127e277ebb05c68ded7ae": {
        "name": "eidos-12-layout", "image_size": 0x5C0000, "timestamp": 0x44B632D9,
        "packed": False, "layout": "eidos-12-layout",
    },
    "63ac4d021f6541297ff71b15a2cb40cfdcffecdec4c1adc71dbbc20aa28a17a4": {
        "name": "eidos-legacy-packed", "image_size": 0xA051D1, "timestamp": 0x4492B845,
        "packed": True, "layout": "legacy-reference", "entry_stub": "6660892500099c",
    },
}

# Verified source: the reference EXE SHA256 above; camera.cpp, hands_game.cpp,
# hands_aim.cpp, interaction_game.cpp and reload_game.cpp. All are image RVAs.
# Wider 24-byte samples intentionally provide more evidence than a generic
# function prologue. No reference EXE or third-party Python package is needed.
ANCHORS = (
    ("camera_copy", 0x39DE0, "5355568bf1578b7c24148d5e2453568bcfe89acb0a00d943", "code"),
    ("camera_root", 0x33540, "8b4424045633f65789701c8970208bf9b90000803f894818", "code"),
    ("camera_frustum", 0x88F00, "83ec0c8b4424188b10568bf18b48082bca85c9894c241cdb", "code"),
    ("camera_render", 0x68CA0, "568bf18b8efc0200008b01ff50448b8efc0200008b1156ff", "code"),
    ("camera_viewport", 0x88CF0, "d944240483ec18568bf18a86ba02000084c00f848b000000", "code"),
    ("camera_visibility", 0x1EB2C0, "8a814b10000084c07505b001c208008a814c10000084c074", "code"),
    ("ik_state_fit", 0x18E150, "81ec500100008bc1558ba89802000085ed8944241c896c24", "code"),
    ("ik_model_space", 0x18BBC0, "51538bd98b83940200008d4830558bd1e80ba2eaff8b83fc", "code"),
    ("ik_root_mat", 0x325E0, "5356578b7c24108bf18d5f188bd68bcbe83b6bffff8b4e50", "code"),
    ("reload_frame", 0x1ED820, "d981ac0f0000d81d74297500dfe0f6c4410f8b97000000d9", "code"),
    ("reload_action", 0x1FBBB0, "a13c08820053568bf18b88480a000085c9578b7c24107409", "code"),
    ("reload_chamber", 0x11CF60, "53568bf18b0657ff90c40400008b7c24103bf88bce75278b", "code"),
    ("interaction_item_drop", 0x114000, "64a1000000006aff683bfe720050", "code"),
    ("interaction_item_state", 0x114C70, "568bf18b464c578b7c240c3bf80f841c010000", "code"),
    ("interaction_pickup", 0x1FFBF0, "568b74240885f6578bf974418b068bce", "code"),
    ("interaction_attach_left", 0x2006F0, "538b5c24085657538bf1e8e154eeff", "code"),
    ("interaction_attach_right", 0x200760, "538b5c24085657538bf1e87154eeff", "code"),
    ("interaction_inventory_add", 0x1C5400, "51558b6c240c5657558bf9e8d007f2ff", "code"),
    ("interaction_inventory_remove", 0x1C5780, "83ec0c538b5c241457538bf9e84f04f2", "code"),
    ("interaction_ref_layout", 0xE5BE0, "a1c0a08b0085c07501", "code"),
    ("interaction_system_layout", 0x174E90, "a12008820083ec30568bf18b880c0b0000", "code"),
    ("interaction_template_layout", 0x114100, "8b15200882008b82b80000008b90900000008954", "code"),
    ("aim_set_target", 0x10FB10, "8b442404d94004d940088b00", "code"),
    ("aim_fire_round", 0x1142F0, "a12cbf990081ecc800000085c0535556", "code"),
    ("aim_segment", 0x25AFE0, "81ec80000000568bf1d94604", "code"),
    ("aim_scope", 0x1F1810, "8b81500b000085c0750332c0c3", "code"),
    ("player_vtable", 0x390E8C, "8036600050756f0050756f00307452007074520010755200", "vtable"),
    ("charge_hit_vtable", 0x391964, "a03f6100f0db6f000070600050f860009058610000716000", "vtable"),
    ("garrote_vtable", 0x3921A0, "a03f6100f0db6f00c08560000004580000fb600050866000", "vtable"),
    ("syringe_vtable", 0x39227C, "a03f6100f0db6f00e0ff6000a08b6000308b6000a08a6000", "vtable"),
)

# Steam samples use the verified port map in src/steam_address_map.hpp, not
# legacy RVAs or a uniform offset. Exact bytes were read from the clean,
# normally Steam-launched app 6860/build 251797 image captured on 2026-10-21:
# SHA256 5a98a5de4a934b4a786d6cfec9491125676a35406898109bc28c0f4b1d1278fa.
# Methods were matched by normalized instruction operands and RTTI method
# slots; these explicit samples keep the diagnostic independent of source
# checkout layout, the old executable, and external Python dependencies.
STEAM_ANCHORS = (
    ("camera_copy", 0x39E30, "5355568bf1578b7c24148d5e2453568bcfe82ac00a00d943", "code"),
    ("camera_root", 0x335B0, "8b4424045633f65789701c8970208bf9b90000803f894818", "code"),
    ("camera_frustum", 0x88D10, "83ec0c8b4424188b10568bf18b48082bca85c9894c241cdb", "code"),
    ("camera_render", 0x68AC0, "568bf18b8efc0200008b01ff50448b8efc0200008b1156ff", "code"),
    ("camera_viewport", 0x88B00, "d944240483ec18568bf18a86ba02000084c00f848b000000", "code"),
    ("camera_visibility", 0x1EAB30, "8a814b10000084c07505b001c208008a814c10000084c074", "code"),
    ("ik_state_fit", 0x18D8E0, "81ec500100008bc1558ba89802000085ed8944241c896c24", "code"),
    ("ik_model_space", 0x18B350, "51538bd98b83940200008d4830558bd1e8cbaaeaff8b83fc", "code"),
    ("ik_root_mat", 0x32650, "5356578b7c24108bf18d5f188bd68bcbe84b6bffff8b4e50", "code"),
    ("reload_frame", 0x1ED090, "d981ac0f0000d81d74197500dfe0f6c4410f8b97000000d9", "code"),
    ("reload_action", 0x1FB360, "a13cf8810053568bf18b88480a000085c9578b7c24107409", "code"),
    ("reload_chamber", 0x11C4C0, "53568bf18b0657ff90c40400008b7c24103bf88bce75278b", "code"),
    ("interaction_item_drop", 0x113570, "64a1000000006aff68dbf4720050", "code"),
    ("interaction_item_state", 0x1141E0, "568bf18b464c578b7c240c3bf80f841c010000", "code"),
    ("interaction_pickup", 0x1FF3A0, "568b74240885f6578bf974418b068bce", "code"),
    ("interaction_attach_left", 0x1FFEA0, "538b5c24085657538bf1e86152eeff", "code"),
    ("interaction_attach_right", 0x1FFF10, "538b5c24085657538bf1e8f151eeff", "code"),
    ("interaction_inventory_add", 0x1C4C00, "51558b6c240c5657558bf9e80005f2ff", "code"),
    ("interaction_inventory_remove", 0x1C4F80, "83ec0c538b5c241457538bf9e87f01f2", "code"),
    ("interaction_ref_layout", 0xE5110, "a1c0908b0085c07501", "code"),
    ("interaction_system_layout", 0x174640, "a120f8810083ec30568bf18b880c0b0000", "code"),
    ("interaction_template_layout", 0x113670, "8b1520f881008b82b80000008b90900000008954", "code"),
    ("aim_set_target", 0x10F080, "8b442404d94004d940088b00", "code"),
    ("aim_fire_round", 0x113860, "a12ca9990081ecc800000085c0535556", "code"),
    ("aim_segment", 0x25A8B0, "81ec80000000568bf1d94604", "code"),
    ("aim_scope", 0x1F1080, "8b81500b000085c0750332c0c3", "code"),
    ("player_vtable", 0x38FE8C, "302e600000b6570000b65700d068520010695200b0695200", "vtable"),
    ("charge_hit_vtable", 0x390964, "10016100c04f6f00e067600020f0600060506100e0686000", "vtable"),
    ("garrote_vtable", 0x3911A0, "10016100c04f6f00a07d6000f05c4d00d0f26000307e6000", "vtable"),
    ("syringe_vtable", 0x39127C, "10016100c04f6f00b0f76000808360001083600080826000", "vtable"),
)

# Retail 1.0 has a different engine layout from both legacy and Steam. Addresses
# are independently matched by RTTI slots and normalized instruction operands in
# src/retail10_address_map.hpp. Exact bytes come from the clean, normally started
# child PID 10784 on 2026-10-21 (read-only image capture SHA256
# d39582154130430c607666502f9e2e60a88fd0009d635bf184704085e2b21314).
# The protected bootstrap starts a child and exits; inspect that engine child.
RETAIL10_ANCHORS = (
    ("camera_copy", 0x39D90, "5355568bf1578b7c24148d5e2453568bcfe80ac10a00d943", "code"),
    ("camera_root", 0x33500, "8b4424045633f65789701c8970208bf9b90000803f894818", "code"),
    ("camera_frustum", 0x88ED0, "83ec0c8b4424188b10568bf18b48082bca85c9894c241cdb", "code"),
    ("camera_render", 0x68D40, "568bf18b8efc0200008b01ff50448b8efc0200008b1156ff", "code"),
    ("camera_viewport", 0x88CC0, "d944240483ec18568bf18a86ba02000084c00f848b000000", "code"),
    ("camera_visibility", 0x1EA7A0, "8a814b10000084c07505b001c208008a814c10000084c074", "code"),
    ("ik_state_fit", 0x18D620, "81ec500100008bc1558ba89802000085ed8944241c896c24", "code"),
    ("ik_model_space", 0x18B090, "51538bd98b83940200008d4830558bd1e8fbaceaff8b83fc", "code"),
    ("ik_root_mat", 0x325A0, "5356578b7c24108bf18d5f188bd68bcbe85b6bffff8b4e50", "code"),
    ("reload_frame", 0x1ECD00, "d981ac0f0000d81d74197500dfe0f6c4410f8b97000000d9", "code"),
    ("reload_action", 0x1FB000, "a13cf8810053568bf18b88480a000085c9578b7c24107409", "code"),
    ("reload_chamber", 0x11C460, "53568bf18b0657ff90c40400008b7c24103bf88bce75278b", "code"),
    ("interaction_item_drop", 0x113530, "64a1000000006aff68ebf0720050", "code"),
    ("interaction_item_state", 0x1141A0, "568bf18b464c578b7c240c3bf80f841c010000", "code"),
    ("interaction_pickup", 0x1FF040, "568b74240885f6578bf974418b068bce", "code"),
    ("interaction_attach_left", 0x1FFB40, "538b5c24085657538bf1e80156eeff", "code"),
    ("interaction_attach_right", 0x1FFBB0, "538b5c24085657538bf1e89155eeff", "code"),
    ("interaction_inventory_add", 0x1C4980, "51558b6c240c5657558bf9e8c007f2ff", "code"),
    ("interaction_inventory_remove", 0x1C4D00, "83ec0c538b5c241457538bf9e83f04f2", "code"),
    ("interaction_ref_layout", 0xE5150, "a1c0908b0085c07501", "code"),
    ("interaction_system_layout", 0x1742E0, "a120f8810083ec30568bf18b88080b0000", "code"),
    ("interaction_template_layout", 0x113630, "8b1520f881008b82b40000008b90900000008954", "code"),
    ("aim_set_target", 0x10F060, "8b442404d94004d940088b00", "code"),
    ("aim_fire_round", 0x113820, "a11ca9990081ecc800000085c0535556", "code"),
    ("aim_segment", 0x25A3D0, "81ec80000000568bf1d94604", "code"),
    ("aim_scope", 0x1F0D10, "8b81500b000085c0750332c0c3", "code"),
    ("player_vtable", 0x38FE44, "d02a6000900c5400900c54005069520090695200306a5200", "vtable"),
    ("charge_hit_vtable", 0x39091C, "50d56000a0e16f009064600080ec6000a04c610090656000", "vtable"),
    ("garrote_vtable", 0x391158, "50d56000a0e16f00107a600020185e0030ef6000a07a6000", "vtable"),
    ("syringe_vtable", 0x391234, "50d56000a0e16f0010f46000f07f6000807f6000f07e6000", "vtable"),
)

# Eidos 957 is an ordinary file-mappable PE. Each RVA below is an exact point
# from src/eidos12_address_map.hpp; bytes were read from that exact SHA256 file
# on 2026-10-21. The independent source/RTTI audit establishes method identity;
# this diagnostic samples exact bytes, never applies a uniform code delta.
EIDOS12_ANCHORS = (
    ("camera_copy", 0x39DF0, "5355568bf1578b7c24148d5e2453568bcfe8bacb0a00d943", "code"),
    ("camera_root", 0x33550, "8b4424045633f65789701c8970208bf9b90000803f894818", "code"),
    ("camera_frustum", 0x88F30, "83ec0c8b4424188b10568bf18b48082bca85c9894c241cdb", "code"),
    ("camera_render", 0x68CD0, "568bf18b8efc0200008b01ff50448b8efc0200008b1156ff", "code"),
    ("camera_viewport", 0x88D20, "d944240483ec18568bf18a86ba02000084c00f848b000000", "code"),
    ("camera_visibility", 0x1EB560, "8a814b10000084c07505b001c208008a814c10000084c074", "code"),
    ("ik_state_fit", 0x18E3F0, "81ec500100008bc1558ba89802000085ed8944241c896c24", "code"),
    ("ik_model_space", 0x18BE60, "51538bd98b83940200008d4830558bd1e87b9feaff8b83fc", "code"),
    ("ik_root_mat", 0x325F0, "5356578b7c24108bf18d5f188bd68bcbe83b6bffff8b4e50", "code"),
    ("reload_frame", 0x1EDAC0, "d981ac0f0000d81d74297500dfe0f6c4410f8b97000000d9", "code"),
    ("reload_action", 0x1FBE50, "a13c08820053568bf18b88480a000085c9578b7c24107409", "code"),
    ("reload_chamber", 0x11CF90, "53568bf18b0657ff90c40400008b7c24103bf88bce75278b", "code"),
    ("interaction_item_drop", 0x114030, "64a1000000006aff68ebfe720050", "code"),
    ("interaction_item_state", 0x114CA0, "568bf18b464c578b7c240c3bf80f841c010000", "code"),
    ("interaction_pickup", 0x1FFE90, "568b74240885f6578bf974418b068bce", "code"),
    ("interaction_attach_left", 0x200990, "538b5c24085657538bf1e87152eeff", "code"),
    ("interaction_attach_right", 0x200A00, "538b5c24085657538bf1e80152eeff", "code"),
    ("interaction_inventory_add", 0x1C56A0, "51558b6c240c5657558bf9e86005f2ff", "code"),
    ("interaction_inventory_remove", 0x1C5A20, "83ec0c538b5c241457538bf9e8df01f2", "code"),
    ("interaction_ref_layout", 0xE5C10, "a1c0a08b0085c07501", "code"),
    ("interaction_system_layout", 0x175130, "a12008820083ec30568bf18b880c0b0000", "code"),
    ("interaction_template_layout", 0x114130, "8b15200882008b82b80000008b90900000008954", "code"),
    ("aim_set_target", 0x10FB40, "8b442404d94004d940088b00", "code"),
    ("aim_fire_round", 0x114320, "a12cbf990081ecc800000085c0535556", "code"),
    ("aim_segment", 0x25B280, "81ec80000000568bf1d94604", "code"),
    ("aim_scope", 0x1F1AB0, "8b81500b000085c0750332c0c3", "code"),
    ("player_vtable", 0x390E8C, "20396000f0756f00f0756f0060745200a074520040755200", "vtable"),
    ("charge_hit_vtable", 0x391964, "501a610060dc6f00a0726000f0fa6000305b6100a0736000", "vtable"),
    ("garrote_vtable", 0x3921A0, "501a610060dc6f0060886000a0065800a0fd6000f0886000", "vtable"),
    ("syringe_vtable", 0x39227C, "501a610060dc6f0080026100408e6000d08d6000408d6000", "vtable"),
)

# These values are allowed to be zero before a scene starts. They are clues,
# not compatibility successes: dynamic pointers/class masks cannot be compared
# with the reference file's zero-initialized .data bytes.
CLUES = (
    ("system_interface", 0x420820, 4),
    ("game_data", 0x42083C, 4),
    ("reference_buffer", 0x4BA0C0, 4),
    ("primitive_lookup", 0x4C3E08, 4),
    ("item_template_class", 0x59BF30, 8),
    ("item_class", 0x59BF50, 8),
    ("weapon_class", 0x59BF58, 8),
    ("ammo_class", 0x59BF60, 8),
)

STEAM_CLUES = (
    ("system_interface", 0x41F820, 4),
    ("game_data", 0x41F83C, 4),
    ("reference_buffer", 0x4B90C0, 4),
    ("primitive_lookup", 0x4C2E08, 4),
    ("item_template_class", 0x59A930, 8),
    ("item_class", 0x59A950, 8),
    ("weapon_class", 0x59A958, 8),
    ("ammo_class", 0x59A960, 8),
)

RETAIL10_CLUES = (
    ("system_interface", 0x41F820, 4),
    ("game_data", 0x41F83C, 4),
    ("reference_buffer", 0x4B90C0, 4),
    ("primitive_lookup", 0x4C2E08, 4),
    ("item_template_class", 0x59A920, 8),
    ("item_class", 0x59A940, 8),
    ("weapon_class", 0x59A948, 8),
    ("ammo_class", 0x59A950, 8),
)

# All eight Eidos clue origins independently match exact address-map points.
# This equality is specific to the audited globals, not its code or System ABI.
EIDOS12_CLUES = CLUES


def profile_anchors(profile):
    # Protection/packing is a distribution property, not an engine ABI selector.
    # Multiple unrelated protected EXEs can have different addresses and bytes.
    layout = profile["layout"] if profile else "legacy-reference"
    return {"legacy-reference": ANCHORS, "steam-port-251797": STEAM_ANCHORS,
            "retail-1.0": RETAIL10_ANCHORS, "eidos-12-layout": EIDOS12_ANCHORS}[layout]


def profile_clues(profile):
    layout = profile["layout"] if profile else "legacy-reference"
    return {"legacy-reference": CLUES, "steam-port-251797": STEAM_CLUES,
            "retail-1.0": RETAIL10_CLUES, "eidos-12-layout": EIDOS12_CLUES}[layout]


def pe_header(data):
    """Parse only bounded PE32 headers, from a file or loaded image."""
    if len(data) < 64 or data[:2] != b"MZ":
        raise ValueError("Missing DOS header")
    offset = struct.unpack_from("<I", data, 0x3C)[0]
    if offset > 0x100000 or offset + 24 > len(data) or data[offset:offset + 4] != b"PE\0\0":
        raise ValueError("Invalid PE header offset/signature")
    machine, count, timestamp = struct.unpack_from("<HHI", data, offset + 4)
    optional_size = struct.unpack_from("<H", data, offset + 20)[0]
    optional = offset + 24
    if optional_size < 96 or optional + optional_size + count * 40 > len(data) or not 1 <= count <= 32:
        raise ValueError("Truncated or invalid PE optional/section headers")
    magic = struct.unpack_from("<H", data, optional)[0]
    if magic != 0x10B:
        raise ValueError("Expected a PE32 executable")
    entry = struct.unpack_from("<I", data, optional + 16)[0]
    base = struct.unpack_from("<I", data, optional + 28)[0]
    size = struct.unpack_from("<I", data, optional + 56)[0]
    if not 0 < entry < size <= 0x10000000:
        raise ValueError("Invalid PE image bounds")
    sections = []
    for index in range(count):
        start = optional + optional_size + index * 40
        name = data[start:start + 8].rstrip(b"\0").decode("ascii", "replace")
        virtual_size, rva, raw_size, raw_offset = struct.unpack_from("<IIII", data, start + 8)
        flags = struct.unpack_from("<I", data, start + 36)[0]
        sections.append(dict(name=name, rva=rva, virtual_size=virtual_size,
                             raw_size=raw_size, raw_offset=raw_offset, flags=flags))
    return dict(machine=machine, magic=magic, timestamp=timestamp, image_base=base,
                entry_rva=entry, image_size=size, sections=sections)


def exact_anchors(read, base, image_size, profile=None):
    results = []
    legacy_rvas = {name: rva for name, rva, _, _ in ANCHORS}
    for name, rva, expected_hex, kind in profile_anchors(profile):
        expected = bytes.fromhex(expected_hex)
        actual = read(base + rva, len(expected)) if rva + len(expected) <= image_size else None
        result = dict(name=name, kind=kind, rva=f"0x{rva:X}", legacy_rva=f"0x{legacy_rvas[name]:X}",
                      address=f"0x{base + rva:X}",
                      expected=expected_hex, actual=actual.hex() if actual is not None else None,
                      matches_at_expected_rva=actual == expected)
        if actual is not None and actual[:1] == b"\xE9" and actual != expected:
            result["possible_entry_hook"] = True
        results.append(result)
    return results


def classify(profile, disk, loaded, base, anchors, packed_entry=False):
    if not profile:
        return "unsupported_disk_profile"
    if loaded.get("machine") != 0x14C or loaded.get("image_base") != 0x400000 or base != 0x400000:
        return "runtime_header_mismatch"
    if loaded.get("image_size") != profile["image_size"] or loaded.get("timestamp") != profile["timestamp"]:
        return "runtime_header_mismatch"
    if all(anchor["matches_at_expected_rva"] for anchor in anchors) and len(anchors) == len(profile_anchors(profile)):
        return "ready_sampled_layout"
    matches = sum(anchor["matches_at_expected_rva"] for anchor in anchors)
    # Zero matches alone can also mean a different, fully loaded engine layout.
    # Report packing only when the known disk bootstrap is still present.
    if profile["packed"] and packed_entry and matches == 0:
        return "packed_or_not_ready"
    if anchors and all(anchor["actual"] is None for anchor in anchors):
        return "runtime_not_readable"
    return "runtime_anchor_mismatch"


def normalize_path(path):
    # Realpath also resolves ordinary directory junctions. QueryFullProcessImageName
    # returns a DOS path, not a device path. Windows paths are case-insensitive.
    return os.path.normcase(os.path.realpath(os.path.abspath(path)))


class WindowsProcess:
    """Exact-path-bound handle using VM_READ | QUERY_LIMITED_INFORMATION only."""
    def __init__(self, pid, expected_path):
        if os.name != "nt":
            raise OSError("Live inspection requires Windows")
        from ctypes import wintypes as w
        self.k = ctypes.WinDLL("kernel32", use_last_error=True)
        self.k.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
        self.k.OpenProcess.restype = w.HANDLE
        self.k.QueryFullProcessImageNameW.argtypes = [w.HANDLE, w.DWORD, w.LPWSTR, ctypes.POINTER(w.DWORD)]
        self.k.QueryFullProcessImageNameW.restype = w.BOOL
        self.k.ReadProcessMemory.argtypes = [w.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                             ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
        self.k.ReadProcessMemory.restype = w.BOOL
        self.k.CloseHandle.argtypes = [w.HANDLE]
        self.handle = self.k.OpenProcess(0x0010 | 0x1000, False, pid)
        if not self.handle:
            raise ctypes.WinError(ctypes.get_last_error())
        self.pid = pid
        try:
            path = ctypes.create_unicode_buffer(32768)
            length = w.DWORD(len(path))
            if not self.k.QueryFullProcessImageNameW(self.handle, 0, path, ctypes.byref(length)):
                raise ctypes.WinError(ctypes.get_last_error())
            self.path = path.value
            if normalize_path(self.path) != normalize_path(expected_path):
                raise ValueError(f"PID executable path differs from --exe: {self.path}")
        except Exception:
            self.close()
            raise

    def read(self, address, length):
        if not 0 < length <= 65536 or address <= 0 or address + length > 0x100000000:
            return None
        output = ctypes.create_string_buffer(length)
        got = ctypes.c_size_t()
        okay = self.k.ReadProcessMemory(self.handle, ctypes.c_void_p(address), output,
                                        length, ctypes.byref(got))
        return output.raw if okay and got.value == length else None

    def module(self):
        from ctypes import wintypes as w

        class ModuleEntry(ctypes.Structure):
            _fields_ = [("dwSize", w.DWORD), ("th32ModuleID", w.DWORD), ("th32ProcessID", w.DWORD),
                        ("GlblcntUsage", w.DWORD), ("ProccntUsage", w.DWORD),
                        ("modBaseAddr", ctypes.c_void_p), ("modBaseSize", w.DWORD),
                        ("hModule", w.HMODULE), ("szModule", w.WCHAR * 256),
                        ("szExePath", w.WCHAR * 260)]

        self.k.CreateToolhelp32Snapshot.argtypes = [w.DWORD, w.DWORD]
        self.k.CreateToolhelp32Snapshot.restype = w.HANDLE
        self.k.Module32FirstW.argtypes = [w.HANDLE, ctypes.POINTER(ModuleEntry)]
        self.k.Module32FirstW.restype = w.BOOL
        self.k.Module32NextW.argtypes = [w.HANDLE, ctypes.POINTER(ModuleEntry)]
        self.k.Module32NextW.restype = w.BOOL
        snapshot = self.k.CreateToolhelp32Snapshot(0x08 | 0x10, self.pid)
        if snapshot == ctypes.c_void_p(-1).value:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            entry = ModuleEntry()
            entry.dwSize = ctypes.sizeof(entry)
            okay = self.k.Module32FirstW(snapshot, ctypes.byref(entry))
            while okay:
                if normalize_path(entry.szExePath) == normalize_path(self.path):
                    return entry.modBaseAddr, entry.modBaseSize
                okay = self.k.Module32NextW(snapshot, ctypes.byref(entry))
            raise ValueError("The exact executable module is not enumerated yet; retry after normal startup")
        finally:
            self.k.CloseHandle(snapshot)

    def close(self):
        if self.handle:
            self.k.CloseHandle(self.handle)
            self.handle = None


def inspect(pid, executable):
    path = Path(executable).resolve(strict=True)
    data = path.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    profile = PROFILES.get(digest)
    disk = pe_header(data)
    report = dict(pid=pid, requested_executable=str(path), sha256=digest,
                  disk_profile=profile["name"] if profile else "unknown", disk_pe=disk,
                  state="unsupported_disk_profile", ready=False,
                  access="PROCESS_VM_READ | PROCESS_QUERY_LIMITED_INFORMATION",
                  warning="Live hooks can alter entry prefixes. Run before VR DLL injection. Sampled layout is not feature validation.")
    # Unknown disk files receive no process memory inspection and no optimistic
    # result, even if some generic prologue would happen to match.
    if not profile:
        return report
    process = WindowsProcess(pid, path)
    try:
        # Bind the queried process path to the SAME file hash, not just a name.
        if hashlib.sha256(Path(process.path).read_bytes()).hexdigest() != digest:
            raise ValueError("Process executable hash differs from the inspected --exe")
        base, module_size = process.module()
        report.update(process_executable=process.path, module_base=f"0x{base:X}", module_size=module_size)
        header_data = process.read(base, 4096)
        if header_data is None:
            report["state"] = "runtime_not_readable"
            return report
        try:
            loaded = pe_header(header_data)
        except ValueError as error:
            report.update(state="runtime_header_mismatch", error=str(error))
            return report
        report["loaded_pe"] = loaded
        report["loaded_header_matches_disk"] = all(loaded[key] == disk[key] for key in
            ("machine", "magic", "timestamp", "image_base", "entry_rva", "image_size", "sections"))
        entry_stub = bytes.fromhex(profile.get("entry_stub", ""))
        entry = process.read(base + disk["entry_rva"], len(entry_stub) or 7)
        packed_entry = bool(profile["packed"] and entry_stub and entry == entry_stub)
        report["disk_entry_runtime_prefix"] = entry.hex() if entry is not None else None
        report["packed_entry_stub_present"] = packed_entry
        anchors = exact_anchors(process.read, base, loaded["image_size"], profile)
        report["anchor_layout"] = profile["layout"]
        report["anchors"] = anchors
        report["matches_at_expected_rvas"] = sum(anchor["matches_at_expected_rva"] for anchor in anchors)
        report["anchor_count"] = len(anchors)
        report["global_layout_clues"] = []
        legacy_clues = {name: rva for name, rva, _ in CLUES}
        for name, rva, length in profile_clues(profile):
            actual = process.read(base + rva, length) if rva + length <= loaded["image_size"] else None
            report["global_layout_clues"].append(dict(name=name, rva=f"0x{rva:X}",
                legacy_rva=f"0x{legacy_clues[name]:X}",
                raw=actual.hex() if actual is not None else None,
                dwords=list(struct.unpack("<" + "I" * (length // 4), actual)) if actual is not None else None,
                diagnostic_only=True))
        report["state"] = classify(profile, disk, loaded, base, anchors, packed_entry)
        report["ready"] = report["state"] == "ready_sampled_layout"
        return report
    finally:
        process.close()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--pid", type=int, required=True, help="PID of the normally launched, unmodified game")
    parser.add_argument("--exe", required=True, help="Exact installed EXE path; its SHA256 must identify a known profile")
    parser.add_argument("--json", type=Path, help="Optional output report file (existing file is not overwritten)")
    args = parser.parse_args(argv)
    if not 0 < args.pid <= 0xFFFFFFFF:
        parser.error("--pid must be a positive Windows process ID")
    try:
        report = inspect(args.pid, args.exe)
    except (OSError, ValueError, struct.error) as error:
        report = dict(pid=args.pid, requested_executable=args.exe, ready=False, state="inspection_failed", error=str(error))
    serialized = json.dumps(report, ensure_ascii=True, indent=2) + "\n"
    print(serialized, end="")
    if args.json:
        try:
            # Deliberately no directory creation or destructive overwrite.
            with args.json.open("x", encoding="utf-8") as output:
                output.write(serialized)
        except OSError as error:
            print(f"Cannot create report: {error}", file=sys.stderr)
            return 3
    return 0 if report["ready"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
