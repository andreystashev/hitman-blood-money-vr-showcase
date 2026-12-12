"""Portable tests for exact-RVA classification; no game or Windows APIs opened."""
import importlib.util
from pathlib import Path
import re
import struct
import sys
import unittest


SPEC = importlib.util.spec_from_file_location("inspect_game_runtime", Path(__file__).with_name("inspect-game-runtime.py"))
runtime = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(runtime)


def fixture():
    data = bytearray(4096)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x80)
    data[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<HHI", data, 0x84, 0x14C, 1, 0x447EF98A)
    struct.pack_into("<H", data, 0x94, 224)
    optional = 0x98
    struct.pack_into("<H", data, optional, 0x10B)
    struct.pack_into("<I", data, optional + 16, 0x1000)
    struct.pack_into("<I", data, optional + 28, 0x400000)
    struct.pack_into("<I", data, optional + 56, 0x5C8000)
    section = optional + 224
    data[section:section + 8] = b".text\0\0\0"
    struct.pack_into("<IIII", data, section + 8, 0x5BD000, 0x1000, 0x14F200, 0x400)
    struct.pack_into("<I", data, section + 36, 0xE0000060)
    return data


class RuntimeDiagnosticTests(unittest.TestCase):
    def setUp(self):
        self.header = runtime.pe_header(fixture())
        self.profile = runtime.PROFILES["b45bf59665f98b6547152218f33a0fe006836290f004960a49c37918f22d2713"]
        self.anchors = runtime.profile_anchors(self.profile)
        self.memory = {0x400000 + rva: bytes.fromhex(prefix) for _, rva, prefix, _ in self.anchors}

    def check(self, packed_entry=False):
        anchors = runtime.exact_anchors(lambda address, size: self.memory.get(address), 0x400000, 0x5C8000, self.profile)
        return runtime.classify(self.profile, self.header, self.header, 0x400000, anchors, packed_entry), anchors

    def test_known_exact_layout_is_sampled_ready(self):
        state, anchors = self.check()
        self.assertEqual(state, "ready_sampled_layout")
        self.assertEqual(len(anchors), len(self.anchors))
        self.assertTrue(all(anchor["matches_at_expected_rva"] for anchor in anchors))
        self.assertEqual({anchor["kind"] for anchor in anchors}, {"code", "vtable"})

    def test_steam_uses_the_verified_port_rvas_and_operands(self):
        _, anchors = self.check()
        by_name = {anchor["name"]: anchor for anchor in anchors}
        self.assertEqual(by_name["camera_copy"]["rva"], "0x39E30")
        self.assertEqual(by_name["camera_copy"]["legacy_rva"], "0x39DE0")
        self.assertEqual(by_name["interaction_ref_layout"]["expected"], "a1c0908b0085c07501")
        self.assertEqual({anchor[0] for anchor in runtime.ANCHORS}, {anchor[0] for anchor in runtime.STEAM_ANCHORS})

    def test_steam_does_not_accept_the_old_layout(self):
        self.memory = {0x400000 + rva: bytes.fromhex(prefix) for _, rva, prefix, _ in runtime.ANCHORS}
        state, anchors = self.check()
        self.assertNotEqual(state, "ready_sampled_layout")
        self.assertFalse(any(anchor["matches_at_expected_rva"] for anchor in anchors))

    def test_reference_profile_keeps_legacy_locations_and_bytes(self):
        profile = runtime.PROFILES["c83423b8b5003297869bc1f2cca73ca4336caedd3cd45a3867ab205406dafa8d"]
        memory = {0x400000 + rva: bytes.fromhex(prefix) for _, rva, prefix, _ in runtime.ANCHORS}
        anchors = runtime.exact_anchors(lambda address, size: memory.get(address), 0x400000, 0x5C0000, profile)
        header = dict(self.header, image_size=0x5C0000, timestamp=profile["timestamp"])
        self.assertEqual(runtime.classify(profile, header, header, 0x400000, anchors), "ready_sampled_layout")
        self.assertTrue(all(anchor["rva"] == anchor["legacy_rva"] for anchor in anchors))

    def test_retail10_uses_separate_verified_layout_despite_protection(self):
        profile = runtime.PROFILES["bf5fbd3cff9b7e926a38b0719737a43fc96d42d03cfa618ee3b9ce17aee42d23"]
        self.assertTrue(profile["packed"])
        self.assertEqual(profile["layout"], "retail-1.0")
        memory = {0x400000 + rva: bytes.fromhex(prefix) for _, rva, prefix, _ in runtime.RETAIL10_ANCHORS}
        anchors = runtime.exact_anchors(lambda address, size: memory.get(address), 0x400000, 0xF5A000, profile)
        header = dict(self.header, image_size=0xF5A000, timestamp=0x445E87C7)
        self.assertEqual(runtime.classify(profile, header, header, 0x400000, anchors), "ready_sampled_layout")
        by_name = {anchor["name"]: anchor for anchor in anchors}
        self.assertEqual(by_name["camera_copy"]["rva"], "0x39D90")
        self.assertEqual(by_name["interaction_system_layout"]["expected"], "a120f8810083ec30568bf18b88080b0000")
        self.assertEqual(by_name["interaction_template_layout"]["expected"], "8b1520f881008b82b40000008b90900000008954")
        self.assertEqual({a[0] for a in runtime.RETAIL10_ANCHORS}, {a[0] for a in runtime.ANCHORS})

    def test_retail10_cannot_pass_with_steam_or_reference_code(self):
        profile = runtime.PROFILES["bf5fbd3cff9b7e926a38b0719737a43fc96d42d03cfa618ee3b9ce17aee42d23"]
        header = dict(self.header, image_size=profile["image_size"], timestamp=profile["timestamp"])
        for layout in (runtime.ANCHORS, runtime.STEAM_ANCHORS):
            with self.subTest(layout="steam" if layout is runtime.STEAM_ANCHORS else "reference"):
                memory = {0x400000 + rva: bytes.fromhex(prefix) for _, rva, prefix, _ in layout}
                anchors = runtime.exact_anchors(lambda address, size: memory.get(address), 0x400000, profile["image_size"], profile)
                self.assertNotEqual(runtime.classify(profile, header, header, 0x400000, anchors), "ready_sampled_layout")
                self.assertFalse(any(anchor["matches_at_expected_rva"] for anchor in anchors))

    def test_retail10_class_clues_do_not_reuse_steam_masks(self):
        profile = runtime.PROFILES["bf5fbd3cff9b7e926a38b0719737a43fc96d42d03cfa618ee3b9ce17aee42d23"]
        clues = {name: rva for name, rva, _ in runtime.profile_clues(profile)}
        self.assertEqual(clues["weapon_class"], 0x59A948)
        self.assertEqual(clues["game_data"], 0x41F83C)
        self.assertNotEqual(clues["weapon_class"], dict((name, rva) for name, rva, _ in runtime.STEAM_CLUES)["weapon_class"])

    def test_eidos12_uses_its_own_verified_rvas_and_bytes(self):
        profile = runtime.PROFILES["957fe9738a10cdc23c371628f36142e4cda65057f59127e277ebb05c68ded7ae"]
        self.assertFalse(profile["packed"])
        self.assertEqual(profile["layout"], "eidos-12-layout")
        memory = {0x400000 + rva: bytes.fromhex(prefix) for _, rva, prefix, _ in runtime.EIDOS12_ANCHORS}
        header = dict(self.header, image_size=0x5C0000, timestamp=0x44B632D9)
        anchors = runtime.exact_anchors(lambda address, size: memory.get(address), 0x400000, 0x5C0000, profile)
        self.assertEqual(runtime.classify(profile, header, header, 0x400000, anchors), "ready_sampled_layout")
        by_name = {anchor["name"]: anchor for anchor in anchors}
        self.assertEqual(by_name["camera_copy"]["rva"], "0x39DF0")
        self.assertEqual(by_name["camera_copy"]["legacy_rva"], "0x39DE0")
        self.assertEqual(by_name["camera_viewport"]["rva"], "0x88D20")
        self.assertEqual(by_name["player_vtable"]["expected"], "20396000f0756f00f0756f0060745200a074520040755200")
        self.assertEqual({anchor[0] for anchor in runtime.EIDOS12_ANCHORS}, {anchor[0] for anchor in runtime.ANCHORS})

    def test_eidos12_cannot_pass_with_previous_layouts(self):
        profile = runtime.PROFILES["957fe9738a10cdc23c371628f36142e4cda65057f59127e277ebb05c68ded7ae"]
        header = dict(self.header, image_size=profile["image_size"], timestamp=profile["timestamp"])
        for layout in (runtime.ANCHORS, runtime.STEAM_ANCHORS, runtime.RETAIL10_ANCHORS):
            memory = {0x400000 + rva: bytes.fromhex(prefix) for _, rva, prefix, _ in layout}
            anchors = runtime.exact_anchors(lambda address, size: memory.get(address), 0x400000, profile["image_size"], profile)
            self.assertNotEqual(runtime.classify(profile, header, header, 0x400000, anchors), "ready_sampled_layout")

    def test_eidos12_diagnostic_origins_agree_with_exact_native_map_points(self):
        mapping = Path(__file__).parent.parent / "src" / "eidos12_address_map.hpp"
        points = {int(a, 16): int(b, 16) for a, b in
                  re.findall(r"\{(0x[0-9A-Fa-f]+),(0x[0-9A-Fa-f]+)\}", mapping.read_text(encoding="utf-8"))}
        legacy = {name: rva for name, rva, _, _ in runtime.ANCHORS}
        for name, rva, _, _ in runtime.EIDOS12_ANCHORS:
            self.assertEqual(rva, points[legacy[name]], name)
        clues = {name: rva for name, rva, _ in runtime.CLUES}
        for name, rva, _ in runtime.EIDOS12_CLUES:
            self.assertEqual(rva, points[clues[name]], name)

    def test_eidos_packed_identity_requires_verified_legacy_native_layout(self):
        profile = runtime.PROFILES["63ac4d021f6541297ff71b15a2cb40cfdcffecdec4c1adc71dbbc20aa28a17a4"]
        self.assertTrue(profile["packed"])
        self.assertEqual(profile["layout"], "legacy-reference")
        self.assertEqual(profile["entry_stub"], "6660892500099c")
        memory = {0x400000 + rva: bytes.fromhex(prefix) for _, rva, prefix, _ in runtime.ANCHORS}
        header = dict(self.header, image_size=0xA051D1, timestamp=0x4492B845)
        anchors = runtime.exact_anchors(lambda address, size: memory.get(address), 0x400000, profile["image_size"], profile)
        self.assertEqual(runtime.classify(profile, header, header, 0x400000, anchors, True), "ready_sampled_layout")
        memory.clear()
        anchors = runtime.exact_anchors(lambda address, size: memory.get(address), 0x400000, profile["image_size"], profile)
        self.assertEqual(runtime.classify(profile, header, header, 0x400000, anchors, True), "packed_or_not_ready")

    def test_diagnostic_identities_match_native_allowlist_and_exclude_unverified_disc(self):
        source = (Path(__file__).parent.parent / "src" / "profile.hpp").read_text(encoding="utf-8")
        self.assertEqual(set(runtime.PROFILES), set(re.findall(r'"([0-9a-f]{64})"', source)))
        self.assertNotIn("4ab1b52098dfe89836f9bcce9a20c34fcf2db23b9ed93094c1fa1e1b7f06f478", runtime.PROFILES)

    def test_global_clues_use_the_selected_profile(self):
        steam = {name: rva for name, rva, _ in runtime.profile_clues(self.profile)}
        legacy = {name: rva for name, rva, _ in runtime.profile_clues(None)}
        self.assertEqual(steam["game_data"], 0x41F83C)
        self.assertEqual(legacy["game_data"], 0x42083C)
        self.assertEqual(steam["weapon_class"], 0x59A958)
        self.assertEqual(legacy["weapon_class"], 0x59BF58)

    def test_packing_flag_does_not_select_an_engine_layout(self):
        self.assertEqual(runtime.profile_anchors(dict(self.profile, packed=False)), runtime.STEAM_ANCHORS)
        self.assertEqual(runtime.profile_clues(dict(self.profile, packed=False)), runtime.STEAM_CLUES)
        legacy = dict(self.profile, packed=True, layout="legacy-reference")
        self.assertEqual(runtime.profile_anchors(legacy), runtime.ANCHORS)
        self.assertEqual(runtime.profile_clues(legacy), runtime.CLUES)

    def test_unknown_layout_cannot_fall_back_to_another_engine(self):
        for selector in (runtime.profile_anchors, runtime.profile_clues):
            with self.assertRaises(KeyError):
                selector(dict(self.profile, layout="unverified-layout"))

    def test_packed_has_no_ready_anchors(self):
        self.memory.clear()
        state, _ = self.check(packed_entry=True)
        self.assertEqual(state, "packed_or_not_ready")

    def test_no_packing_evidence_does_not_claim_packed(self):
        self.memory.clear()
        state, _ = self.check()
        self.assertEqual(state, "runtime_not_readable")
        self.memory = {0x400000 + rva: b"\xCC" * len(bytes.fromhex(prefix)) for _, rva, prefix, _ in self.anchors}
        state, _ = self.check()
        self.assertEqual(state, "runtime_anchor_mismatch")

    def test_one_wrong_prefix_rejects_layout(self):
        address = 0x400000 + self.anchors[0][1]
        self.memory[address] = b"\x90" * len(self.memory[address])
        state, _ = self.check()
        self.assertEqual(state, "runtime_anchor_mismatch")

    def test_same_prefixes_at_different_rvas_do_not_pass(self):
        self.memory = {address + 0x100: value for address, value in self.memory.items()}
        state, anchors = self.check()
        self.assertNotEqual(state, "ready_sampled_layout")
        self.assertFalse(any(anchor["matches_at_expected_rva"] for anchor in anchors))

    def test_entry_hook_is_diagnostic_and_not_a_pass(self):
        address = 0x400000 + self.anchors[0][1]
        self.memory[address] = b"\xE9\0\0\0\0" + self.memory[address][5:]
        state, anchors = self.check()
        self.assertEqual(state, "runtime_anchor_mismatch")
        self.assertTrue(anchors[0]["possible_entry_hook"])
        self.assertFalse(anchors[0]["matches_at_expected_rva"])

    def test_unknown_disk_profile_cannot_become_ready(self):
        _, anchors = self.check()
        self.assertEqual(runtime.classify(None, self.header, self.header, 0x400000, anchors), "unsupported_disk_profile")

    def test_wrong_loaded_header_rejects_matching_code(self):
        _, anchors = self.check()
        for key, value in (("machine", 0x8664), ("image_base", 0x500000), ("image_size", 0x10000), ("timestamp", 0x445E87C7)):
            bad = dict(self.header, **{key: value})
            self.assertEqual(runtime.classify(self.profile, self.header, bad, 0x400000, anchors), "runtime_header_mismatch")
        self.assertEqual(runtime.classify(self.profile, self.header, self.header, 0x500000, anchors), "runtime_header_mismatch")

    def test_incomplete_anchor_set_cannot_pass(self):
        _, anchors = self.check()
        self.assertNotEqual(runtime.classify(self.profile, self.header, self.header, 0x400000, anchors[:-1]), "ready_sampled_layout")

    def test_truncated_and_non_pe_headers_rejected(self):
        for data in (b"", b"MZ", bytes(4096), fixture()[:400]):
            with self.assertRaises(ValueError):
                runtime.pe_header(data)
        data = fixture()
        struct.pack_into("<I", data, 0x3C, 0xFFFFFFF0)
        with self.assertRaises(ValueError):
            runtime.pe_header(data)

    def test_header_bounds_and_section_data(self):
        self.assertEqual(self.header["machine"], 0x14C)
        self.assertEqual(self.header["sections"][0]["name"], ".text")
        self.assertEqual(self.header["sections"][0]["raw_size"], 0x14F200)
        data = fixture()
        struct.pack_into("<I", data, 0x98 + 16, 0x5C8000)
        with self.assertRaises(ValueError):
            runtime.pe_header(data)


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
