"""Check the adapter against the actual supported EXE, without loading the game."""
import hashlib
import pathlib
import re
import struct
import sys


def verify(exe):
    blob = pathlib.Path(exe).read_bytes()
    assert hashlib.sha256(blob).hexdigest() == (
        "c83423b8b5003297869bc1f2cca73ca4336caedd3cd45a3867ab205406dafa8d"
    ), "Unsupported Blood Money executable"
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
        raise AssertionError(f"RVA {rva:#x} has no on-disk data")

    # Closing a self-use row must retain the stock route, not a VR hand equip.
    # The native inventory resolves an owned item by row type; SelectItem then
    # handles painkillers/adrenaline and returns before its normal draw branch.
    def call_target(rva):
        assert read(rva, 1) == b'\xe8'
        return base + rva + 5 + struct.unpack('<i', read(rva + 1, 4))[0]
    assert call_target(0x2810E3) == 0x617FD0
    assert call_target(0x2810EB) == 0x5EC480
    assert struct.unpack('<I', read(0x390E8C + 0x430, 4))[0] == 0x605600
    assert read(0x205738, 5) == bytes.fromhex('3d09010000')
    assert read(0x205792, 5) == bytes.fromhex('3d0b010000')
    assert call_target(0x205753) == 0x5FC0D0
    assert call_target(0x2057AD) == 0x5FC0D0

    # ActionMenu's D4 builder produces alternatives: D8 deliberately omits
    # the HMControl current command/event. The VR full-row rebuild includes
    # that exact valid action through a scoped filter, never PickupMenu.
    assert struct.unpack('<I', read(0x3A13B4 + 0xD4, 4))[0] == base + 0x26BF30
    assert struct.unpack('<I', read(0x3A13B4 + 0xD8, 4))[0] == base + 0x26B610
    assert read(0x26C207, 6) == bytes.fromhex('ff92d8000000')
    assert read(0x26B6A5, 16) == bytes.fromhex('39812808000075a639b130080000759e')
    # Crouched doors: Keyhole15 is selected before the ordinary door branch.
    # Only closed state1, unlockedbyte+4 and absent access refs+C/+10 may
    # offer native Open2 beside it; locks/access commands must stay distinct.
    assert read(0x216BF6, 6) == bytes.fromhex('8a44241984c0')
    assert read(0x216C31, 7) == bytes.fromhex('5f5eb80f000000')
    assert read(0x216B78, 22) == bytes.fromhex('8b44242085c0750c8b44242485c0750432dbeb02b301')
    assert read(0x216D6B, 16) == bytes.fromhex('8a4c241884c9752a83f80374e583f801')
    assert read(0x216D5D, 7) == bytes.fromhex('5f5eb802000000')
    menu_source = (pathlib.Path(__file__).parent / 'src/native_context_menu.cpp').read_text(encoding='utf-8')
    guards = {name: bytes(int(v.strip(), 0) for v in values.split(','))
              for name, values in re.findall(r'const unsigned char (\w+)\[\]\{([^}]+)\}', menu_source)}
    prefixes = re.findall(r'Prefix\((0x[0-9A-Fa-f]+),(\w+),sizeof\(\2\)\)', menu_source)
    assert len(prefixes) >= 8, 'ActionMenu native guards missing'
    for address, name in prefixes:
        expected = guards[name]
        assert read(int(address, 16), len(expected)) == expected, f'ActionMenu {name} ABI {address}'

    # ZItem::GetMainMatPos: canonical trigger (bone31), before the native
    # bone32-only L Hand Attacher branch. Custom visible bones use 15C/160.
    assert read(0x111760,17) == bytes.fromhex('81ecc0000000568bf18b06ff9068020000')
    assert read(0x2504C0,7) == bytes.fromhex('83be5c01000014')
    # Grip-owned inventory: exact close row layout and the sole opening busy
    # callsite. These hooks must never bypass global action/equipment rules.
    for rva, prefix in ((0x281A10, '83ec4855568bf1'), (0x281040, 'a13c088200'),
                        (0x1ED450, '8b44240450'), (0x1ED2D0, '568bf18b06'),
                        (0x27217E, 'e84db1f7ff'),(0x1F4D60,'578bf98a8745130000'),
                        (0x281074, '8b869c010000')):
        assert read(rva, len(bytes.fromhex(prefix))) == bytes.fromhex(prefix), f'Inventory ABI {rva:#x}'
    # PDA uses only the native null-preview row. Assert the renderer skips
    # kind2 before dereferencing an item, and cleanup checks a null preview.
    for rva, signature in ((0x2808C4,'817d00c0000000'),(0x280BF4,'83f802'),
                           (0x280C05,'c7460c00000000'),(0x280DDD,'7408'),
                           (0x280B50,'83ec4c578bf9'),(0x281F10,'558bec83e4f8'),(0x2828DD,'8b94be58010000')):
        assert read(rva,len(bytes.fromhex(signature)))==bytes.fromhex(signature), f'PDA inventory ABI {rva:#x}'
    source = (pathlib.Path(__file__).parent / "src/interaction_game.cpp").read_text()
    prefixes = re.findall(r'\{(0x[0-9A-Fa-f]+),"([0-9a-f]+)"\}', source)
    for rva, hex_bytes in prefixes:
        expected = bytes.fromhex(hex_bytes)
        assert read(int(rva, 16), len(expected)) == expected, f"Prefix at {rva}"
    # ZActor paired torso/root correction. Both the disabled-target branch and
    # its virtual slot must match before bypassing it for a VR-owned captive.
    assert int.from_bytes(read(0x396334+0x238,4),'little')==base+0x23BCC0
    assert read(0x23BCD2,34)==bytes.fromhex('8b4e6cb8000000c08981600200008b566c898270020000c786e0090000000000005e')
    # Pure animation decoder and native state-to-bones conversion, sampled on
    # private buffers. StateFit is already hooked by hands at live startup.
    assert read(0x18E150,15)==bytes.fromhex('81ec500100008bc1558ba898020000')
    assert read(0x18D2D2,29)==bytes.fromhex('8b4424208b8c24c40100008b55285051526868cb9a008bcee841f8ffff')
    # Native mesh identity for pickup contours: factory passes the locator to
    # CreateInstance, constructor retains it at +08, common draws preserve ECX.
    for rva, signature in (
        (0x90C30, '538b1d0caf900056578b7c2410'),
        (0x90BE0, '538b1d0caf900056578b7c2410'),
        (0x715E0, '8b5424088bc18b4c2404894804c700c0287600895008'),
        (0x765EF, '8b44242c8b16508bceff5204'),
        (0x9CA69, '6a025250518bcde8'),
    ):
        expected = bytes.fromhex(signature)
        # Verify call instructions by their prefix, independently of rel32.
        actual = read(rva, len(expected))
        assert actual == expected, f'Pickup renderer ABI at {rva:#x}: {actual.hex()}'
    for name in ('prop_grab.cpp', 'native_hostage.cpp'):
        adapter_source=(pathlib.Path(__file__).parent / 'src' / name).read_text()
        for rva, hex_bytes in re.findall(r'\{(0x[0-9A-Fa-f]+),"([0-9a-f]+)"\}', adapter_source):
            expected=bytes.fromhex(hex_bytes)
            assert read(int(rva,16),len(expected))==expected, f"{name} ABI prefix at {rva}"
    # Native paired entry/release tables and player factory/queue slots.
    for rva, target in ((0x3923E0+8,0x610E00),(0x392438+8,0x610F20),
                        (0x392438+0x14,0x610FB0),(0x390E8C+0x390,0x5F4F30),
                        (0x390E8C+0x37C,0x5EC330)):
        assert int.from_bytes(read(rva,4),'little')==target, f'Native hostage action slot {rva:#x}'
    for name in ('physical_melee.cpp', 'melee_debug_inventory.cpp', 'native_elevator.cpp'):
        adapter_source = (pathlib.Path(__file__).parent / 'src' / name).read_text()
        entries = re.findall(r'Prefix\((0x[0-9A-Fa-f]+),"([0-9a-f]+)"\)', adapter_source)
        assert entries, f"No native signatures found in {name}"
        for rva, hex_bytes in entries:
            expected = bytes.fromhex(hex_bytes)
            assert read(int(rva, 16), len(expected)) == expected, f"{name} ABI prefix at {rva}"
    # NPC tick and navigator slots used only for elevator get-up recovery.
    assert int.from_bytes(read(0x396334+0x15C,4),'little') == base+0x23E1C0
    assert read(0x313C0,13) == bytes.fromhex('d941448b442404d941488b4940')
    # Current HP, not maximum HP: native SubtractHealth writes +928.
    # Scoped world/mirror arm override: native FPS palette toggle, draw command
    # consumer, draw lookup and attached render transforms. No player tick hook.
    for rva, prefix in ((0x6E280,'a150be8e0081ec8400000083f8ff'),
                        (0xB0AF0,'6aff6814e5720064a100000000'),
                        (0x684B0,'a1200882008b887c0900008b11ff6220'),
                        (0x74530,'81ec7c01000053555657')):
        assert read(rva,len(bytes.fromhex(prefix)))==bytes.fromhex(prefix), f'Mirror arm render ABI {rva:#x}'
    expected = bytes.fromhex('d98128090000d8642404d99128090000c2')
    assert read(0x233680, len(expected)) == expected, "Native current-HP subtraction layout"
    # Exact script VM getter, not a movement-state or guessed crime flag.
    assert struct.unpack('<I',read(0x3F3208,4))[0] == 0x6A8CA0
    assert read(0x210E84,20) == bytes.fromhex('8b4e088b116a006a006824090000ff9220010000')
    assert read(0x210FE9,13) == bytes.fromhex('8b01682d090000ff9020010000')
    assert read(0x209C6C,14) == bytes.fromhex('8b49088b10518bc8ff92d0000000')

    # The body adapter calls only these verified native action entries.
    for rva, prefix in {
        0x2A4110: '8b44240850e8c61ae4ff83c40485c0750332c0c38b0d3c088200568bb1440a00008b881c090000e8841ae4ff3bc60f94c05ec3', # VM body-drag predicate, cdecl; owner REF == hero REF.
        0x1EB2C0: '8a814b10000084c07505', # Player WantViewPrimHide; bool __thiscall(byte,bool).
        0x180410: '8a81b0000000c20800', # ZTie visibility query, same two-argument ABI.
        0x1F3A3B: '8b8ed80f0000e82aca', # Player+FD8 -> HideTie(580470).
        0x1FA4A0: '81ec18010000538b9c2420010000',
        0x1F1F40: '81eca400000053568bf1',
        0x16FFB0: '8b4424048d04808a548108',
        0x201C90: '538b5c240c85db568bf1',
        0x12B070: '83494801c3',
        0x12B5E0: '578bf9f64748057406',
        0x12B890: '5356578b7c2410578bf1', # ZAction::Run(player REF), direct X / traversal gate.
        0x1C1820: '8b4424088b4c24048b1189442408', # HMControl door-open wrapper (cdecl).
        0x1C1850: '8b4424088b4c24048b1189442408', # Door-close wrapper.
        0xE7770: '538b5c240856578b7c24148bf18b06', # Geometry SendCommand(message,data,sender).
        0x10EF60: '8b0168e0277700ff9000010000',
        0x2170ED: '8b484485c90f85ae000000',
        0x21666A: '8b56148b42248b4e048b91d403000050526a02',
        0x216688: '8b46148b50248b4e048b81d403000052506a03',
        0x2166A6: '8b56148b42248b4e048b91d403000050526a06',
        0x2166C4: '8b4e048b81d40300006a00506a04',
    }.items():
        expected = bytes.fromhex(prefix)
        assert read(rva, len(expected)) == expected, f"Body disposal prefix at {rva:#x}"
    assert struct.unpack('<I', read(0x38A714 + 0x30, 4))[0] == 0x5C7190
    assert struct.unpack('<I', read(0x390E8C + 0x3CC, 4))[0] == 0x5FA4A0
    assert struct.unpack('<I', read(0x3F2F98, 4))[0] == 0x6A4110
    assert struct.unpack('<I', read(0x390E8C + 0xE8, 4))[0] == 0x5EB2C0
    assert struct.unpack('<I', read(0x3828CC + 0xE8, 4))[0] == 0x580410
    assert read(0x1EB2CC, 3) == bytes.fromhex('c20800') # Query pops exactly two arguments.
    # Animation completion invokes the stock container's StoreBody method.
    assert read(0x20924C, 11) == bytes.fromhex('8b4e10518bc8e8a9dffbff')

    # ReHitman's NoType=1 differs from this EXE. Read the actual value/name
    # pairs; a fixture copied from that enum cannot detect this off-by-one.
    names = [
        "NoType", "Item_LockPick", "Custom_Pistol", "Custom_Pistol_PICKUP",
        "Custom_SniperRifle", "Custom_SubMachineGun", "Custom_AssaultRifle",
        "Custom_ShotGun", "Equip_Bomb_01", "Equip_BombRemote_01",
        "Gun_Browning_01", "Gun_DesertEagle_01", "Gun_HKusp_01",
        "Gun_HKusp_Silenced_01", "Gun_Mauser_01", "Gun_PropMauser_01",
        "Gun_NailGun_01", "Gun_SixShooter_01", "Gun_SnubNosed_01",
        "Gun_Taurus_01", "Gun_Albino_01", "Rifle_Airrifle_01_unused",
        "Rifle_Airrifle_Tranquilizer_01", "Rifle_Enfield_01", "Rifle_FN2000_01",
        "Rifle_M14_01", "Rifle_Remington_01", "Rifle_SG552_01", "Sniper",
        "SniperRifle_Browning_01", "SniperRifle_Dragunov_01", "SniperRifle_SakoTRG_01",
        "SMG_FamaeSAF_01", "SMG_MP5_01", "SMG_MP7_01", "SMG_RugerMP9_01",
        "SMG_SteyrTMP_01", "CC_BaseballBat_01", "CC_FiberWire_01",
    ]
    expected_types = dict(enumerate(names))
    expected_types.update({0xBA: "Gun_SnubNosed_01", 0x12C: "Item_Coin_01",
                          0x28: "CC_Knife_Bowie_01", 0x29: "CC_Knife_Butterfly_01",
                          0x2A: "CC_Knife_Kitchen_01", 0x2B: "CC_Knife_Throwing_01",
                          0x3C: "CloseCombatKitchenKnife", 0xBC: "CC_Knife_Stiletto_01",
                          0xC8: "CC_Knife_MeatCleaver_01", 0xC9: "CC_Hammer_01",
                          0xEA: "Item_Knife_01", 0xEB: "CC_Screwdriver_01",
                          0x13C: "CC_Hammer_Used_01", 0x13F: "CC_Screwdriver_Used_01"})
    for index, name in expected_types.items():
        value, address = struct.unpack("<II", read(0x4031E0 + index * 8, 8))
        assert value == index and read(address - base, len(name) + 1) == name.encode() + b"\0", (
            f"Native item type {index:#x} must be {name}"
        )
    policy = (pathlib.Path(__file__).parent / "src/item_policy.hpp").read_text()
    policy = re.sub(r"//[^\n]*", "", policy)
    for name, value in (("Bomb", 8), ("Detonator", 9), ("FiberWire", 0x26), ("Coin", 0x12C)):
        match = re.search(r"\b" + name + r"\s*=\s*(0x[0-9A-Fa-f]+|[0-9]+)", policy)
        assert match and int(match[1], 0) == value, f"ItemPolicy::{name} differs from native table"
    # Requiem redraws the pair, then refills the aggregate AND both children.
    # This differs from ordinary equip, which leaves aggregate count at zero.
    assert read(0x2C964D,7) == bytes.fromhex('8bcfe8cc6ef8ff')
    assert read(0x2C966E,12) == bytes.fromhex('e8ad6ef8ff8bcde8a66ef8ff')
    assert read(0x2505BB,19) == bytes.fromhex('8b3e8bceff97f8020000508bceff97f4020000')
    # The clip-size upgrade setter writes the shared ammo TEMPLATE (+74), not
    # the weapon instance. Reapplying upgrades to clones must preserve this.
    assert read(0x24C5CD, 8) == bytes.fromhex('8b4c24088948745e')
    assert struct.unpack('<I', read(0x398F14+0x298,4))[0] == 0x510010
    assert read(0x110010,4) == bytes.fromhex('8b4174c3')
    factory_source = (pathlib.Path(__file__).parent / "src/independent_weapon.cpp").read_text()
    factory_prefixes = re.findall(r'\{(0x[0-9A-Fa-f]+),"([0-9a-f]+)"\}', factory_source)
    assert len(factory_prefixes) >= 9, "Independent weapon native guards missing"
    for rva, hex_bytes in factory_prefixes:
        expected = bytes.fromhex(hex_bytes)
        assert read(int(rva, 16), len(expected)) == expected, f"Weapon factory prefix at {rva}"
    pair_source = (pathlib.Path(__file__).parent / "src/independent_weapon_pair.cpp").read_text()
    pair_prefixes = re.findall(r'\{(0x[0-9A-Fa-f]+),"([0-9a-f]+)"\}', pair_source)
    assert len(pair_prefixes) >= 18, "Native pair lifecycle guards missing"
    for rva, hex_bytes in pair_prefixes:
        expected = bytes.fromhex(hex_bytes)
        assert read(int(rva, 16), len(expected)) == expected, f"Pair lifecycle prefix at {rva}"
    # Single holster's native return includes the instant parameter (ret8).
    # The ordinary pair holster has an asynchronous single-only branch, hence
    # the adapter deliberately calls 5FFF20 with instant=true for that case.
    assert read(0x20008D, 3) == bytes.fromhex('c20800')
    assert read(0x2009ED, 9) == bytes.fromhex('57538bcee82af5ffff')
    for table in (0x799F54, 0x79A30C):
        assert struct.unpack('<I', read(table - base + 0x24C, 4))[0] == 0x514100
        assert struct.unpack('<I', read(table - base + 0x300, 4))[0] == 0x64D8D0
    for table in (0x7985CC, 0x79AC7C):
        for offset, entry in ((0x25C, 0x514C70), (0x2EC, 0x50FAE0), (0x2F4, 0x6D1350)):
            assert struct.unpack('<I', read(table - base + offset, 4))[0] == entry
    knife_source = (pathlib.Path(__file__).parent / "src/native_knife_throw.cpp").read_text()
    knife_prefixes = re.findall(r'Signature\((0x[0-9A-Fa-f]+),"([0-9a-f]+)"\)', knife_source)
    assert len(knife_prefixes) >= 6, "Native knife lifecycle guards missing"
    assert struct.unpack('<I',read(0x2A8DA1,4))[0] == base+0x42083C
    assert struct.unpack('<I',read(0x3F3228,4))[0] == base+0x2A8DA0
    for rva, hex_bytes in knife_prefixes:
        expected = bytes.fromhex(hex_bytes)
        assert read(int(rva, 16), len(expected)) == expected, f"Knife lifecycle prefix at {rva}"
    # Independently validate the eyewitness adapter's receiver and event ABI.
    for slot, entry in ((0x120,0x4E7770),(0x164,0x63EFA0),(0x250,0x516520),(0x3EC,0x50BBB0),(0x3F0,0x638650)):
        assert struct.unpack('<I',read(0x396334+slot,4))[0] == entry
    assert read(0x23F169,5) == bytes.fromhex('a170129b00')
    assert read(0x23F173,6) == bytes.fromhex('3b3570129b00')
    assert read(0x1BF198,6) == bytes.fromhex('ff9320010000')
    assert read(0xE7781,6) == bytes.fromhex('ff9064010000')
    assert read(0xE77A0,3) == bytes.fromhex('c20c00')
    assert read(0x12DABC,3) == bytes.fromhex('c20c00')
    # Native range and horizontal/vertical cosine storage/comparison.
    assert read(0x12E280,7) == bytes.fromhex('d99c0a8c400000')
    assert read(0x12E2FD,7) == bytes.fromhex('d99c0a90400000')
    assert read(0x12E37D,7) == bytes.fromhex('d99c0a94400000')
    assert read(0x12F8DA,6) == bytes.fromhex('d94530d84e0c')
    assert read(0x12FA42,3) == bytes.fromhex('d85e10')
    assert read(0x12FA53,3) == bytes.fromhex('d85e14')
    # Native sight uses virtual subject+3F0 and vision mask10. Physical mask2
    # and a ray to the hero's feet can reject a genuinely visible attacker.
    assert read(0x12F1C4,6) == bytes.fromhex('ff90f0030000')
    assert read(0x12FB63,6) == bytes.fromhex('6aff6a106a00')
    assert read(0x12FB71,8) == bytes.fromhex('ff906402000084c0')
    # Read-only acknowledgement follows native ScriptC's existing instance
    # chain and descriptor ancestry, not a write into a guessed AI structure.
    assert read(0x149E73,27) == bytes.fromhex('8b452885c074358b401085c0742e8b0085c074288b700485f67421')
    assert read(0x149EA8,3) == bytes.fromhex('8b7610')
    # If the installed reference script is available, verify the actual
    # equal-priority filter independently of the synthetic receiver fixture.
    hit_script = pathlib.Path(exe).parent / 'Scriptcs' / '_gamerelease' / 'M00.dll'
    if hit_script.is_file():
        script_blob = hit_script.read_bytes()
        script_pe = struct.unpack_from('<I', script_blob, 0x3C)[0]
        script_count = struct.unpack_from('<H', script_blob, script_pe + 6)[0]
        script_sections = script_pe + 24 + struct.unpack_from('<H', script_blob, script_pe + 20)[0]
        strict_priority = bytes.fromhex('8b4424048b00568b7424108b4e183b48687e0a576a0a598d7850f3a55f5ec3')
        matches = False
        for i in range(script_count):
            _, address, raw_size, raw = struct.unpack_from('<IIII', script_blob, script_sections + i * 40 + 8)
            offset = 0x2F7C1 - address
            if 0 <= offset and offset + len(strict_priority) <= raw_size:
                matches = script_blob[raw + offset:raw + offset + len(strict_priority)] == strict_priority
        assert matches, 'Reference civilian hit-state priority/copy contract changed'
    assert struct.unpack('<I', read(0x38998C + 0x6C, 4))[0] == 0x5BED90
    assert struct.unpack('<I', read(0x38998C + 0x80, 4))[0] == 0x4E10A0
    for table in (0x7985CC, 0x79AC7C):
        assert struct.unpack('<I', read(table - base + 0x98, 4))[0] == 0x4E6910
        assert struct.unpack('<I', read(table - base + 0x108, 4))[0] == 0x4E8B60
    # The native knife dispatcher selects projectile category8 and assigns the
    # source player REF after SetTarget. Mine placement uses its collision mask.
    assert read(0x20F020, 11) == bytes.fromhex('ff92b402000083f8087502')
    # Both hammer variants are explicitly dispatched to KnifeThrower even
    # though their template category is not knife. Native hit handling keeps
    # the class3 embedding branch for piercing tools, not blunt hammers.
    assert read(0x20F039, 7) == bytes.fromhex('3dc90000007413')
    assert read(0x20F04C, 7) == bytes.fromhex('3d3c0100007504')
    assert read(0x20F222, 4) == bytes.fromhex('c6476003')
    def melee_class3(item_type):
        if 0x20 <= item_type < 0x39:
            table, indices, offset = 0x249708, 0x249724, item_type - 0x20
        elif 0x3A <= item_type <= 0xC8:
            if item_type == 0xC8:
                return True
            table, indices, offset = 0x24973C, 0x24974C, item_type - 0x3A
        elif 0xCA <= item_type <= 0x13F:
            table, indices, offset = 0x2497DC, 0x2497E8, item_type - 0xCA
        else:
            return False
        index = read(indices + offset, 1)[0]
        return struct.unpack('<I', read(table + 4 * index, 4))[0] == 0x6496D3
    piercing = {0x28, 0x29, 0x2A, 0x2B, 0x3C, 0xBC, 0xC8, 0xEA, 0xEB, 0x13F}
    assert {i for i in range(0x141) if melee_class3(i)} == piercing
    assert read(0x1BF2B4, 18) == bytes.fromhex('53e876a3080083c40483f8030f85c2040000')
    # Embedded geometry is registered on Actor::Model. Pulling it must use
    # the native detach thunk and the original bone, not just change owner.
    assert read(0x1BF70B, 26) == bytes.fromhex('8b4e248b016a00ff90a80000008b4e248b49046a01e81b4fe7ff')
    assert read(0x1BF01A, 2) == bytes.fromhex('6a16')
    # Independent left purchased lasers use the actual bool upgrade getter,
    # and their private game-thread ray preserves native owner exclusion.
    assert struct.unpack('<I', read(0x39A30C + 0x310, 4))[0] == 0x64EAC0
    assert read(0x24EAC0, 11) == bytes.fromhex('8a81bc010000d0e82401c3')
    assert read(0x33FC0, 18) == bytes.fromhex('8b54240483ec1855568bf18b4c242885d157')
    # AimSegment starts at muzzle + normalizedDirection * (+C * +4 * .25).
    # A fresh VR query must set +C=0, even when +48 has been invalidated.
    assert read(0x25B02D, 9) == bytes.fromhex('d94604d80d08447600')
    assert read(0x25B047, 3) == bytes.fromhex('db460c')
    assert read(0x25B066, 5) == bytes.fromhex('e885a9ddff')
    assert read(0x364408, 4) == struct.pack('<f', .25)
    assert read(0x396328, 4) == struct.pack('<f', 4000)
    # Silverballer uses an override between the weapon updater and the hooked
    # base FireRound. Its return address cannot identify who owns ammo debit.
    assert struct.unpack('<I', read(0x39AC7C + 0x324, 4))[0] == 0x64E3C0
    assert read(0x24E3C0, 9) == bytes.fromhex('56578bf1e8275fecff')
    assert read(0x114B5B, 6) == bytes.fromhex('ff9024030000')
    assert read(0x114B6B, 22) == bytes.fromhex('8b8e940000008b86a80000004983f801898e94000000')
    # CopyCameraSpace reads main/perspective flags from camera+2C after its
    # root callback. VR must inspect the source before that callback runs.
    assert read(0x39F6A, 14) == bytes.fromhex('8b472cc1e81a2401888641010000')
    # Factory-created ordinary weapons start with proxy byte120 cleared.
    assert read(0x250274, 2) == bytes.fromhex('33c0')
    assert read(0x2502B6, 6) == bytes.fromhex('888620010000')
    assert read(0x24D8D0, 7) == bytes.fromhex('8b8160010000c3')
    # Single Silverballer type2 becomes aggregate type3 only for the native
    # dual-action upgrade bit12. Splitting type3 must not create a second gun
    # for an ordinary type2 pickup. 6B3020 -> 6B2D00 is the game's conversion.
    assert read(0x2B30CE, 5) == bytes.fromhex('83f8027522')
    assert read(0x2B30DB, 10) == bytes.fromhex('250010000033d20bc274')
    assert read(0x2B30EE, 5) == bytes.fromhex('e80dfcffff')
    assert read(0x2B2D3C, 22) == bytes.fromhex('6a038bce896c2478e8a758f6ff6a038bcee87e52f6ff')

    # These are real on-disk vtables, independent of the synthetic fixture.
    # OperateObject deliberately rejects door actions. Never route them through
    # generic ZAction::Run: the original .97 crash stopped at this exact INT3.
    assert read(0x203834,1)==b'\xcc'
    # OperateDoor is intentionally ignored by the component; HMControl must
    # translate the state descriptor into actor-aware open/close requests.
    assert read(0x1BA368,13)==bytes.fromhex('3b0570e09a00530f8496020000')
    # Native IsClothes class/mask used by incremental outfit discovery.
    assert read(0x1B4350,17)==bytes.fromhex('8b01ff50348b15acdc9a008b0da8dc9a00')
    assert read(0x1F6610,13)==bytes.fromhex('83ec0c56578bf98b87d00f0000')
    assert read(0x201AA0,11)==bytes.fromhex('568bf18b06ff9094030000')
    assert read(0x2038A6,8)==bytes.fromhex('578bcee8f2e1ffff')
    assert int.from_bytes(read(0x3886B4+0x100,4),'little')==0x4E6FC0
    assert read(0x1BA38A,12)==bytes.fromhex('8b8ed00000008b4424308908')
    assert int.from_bytes(read(0x36A4C4+0x120,4),'little')==0x4E7770
    # In particular, their SetRootTM entry is a JMP thunk at 0x4EA7F0.
    # The briefcase type getter belongs to the mission container's extended
    # table. The generic ZItem table has no such method at this slot.
    assert struct.unpack('<I', read(0x3982F4 + 0x2C8, 4))[0] == 0x64B970
    slots = {}
    for offset, rva in re.findall(r'Vtable\(object,(0x[0-9A-Fa-f]+),(0x[0-9A-Fa-f]+)\)', source):
        slots.setdefault(int(offset, 16), set()).add(base + int(rva, 16))
    tables = {
        "ZItem": 0x77252C, "ZItemWeapon": 0x772B64,
        "ZItemAmmo": 0x772EA4, "ZItemContainer": 0x7736F4,
        "ZHM3Item": 0x79801C, "ZHM3ItemBomb": 0x7982F4,
        "ZHM3ItemWeapon": 0x7985CC, "ZHM3ItemContainer": 0x798C3C,
        "ZHM3ItemWeaponCustom": 0x79AC7C,
    }
    for name, table in tables.items():
        for offset, allowed in slots.items():
            if offset >= 0x2EC and "Weapon" not in name:
                continue  # Chamber initialization is guarded by item.weapon.
            actual = struct.unpack("<I", read(table - base + offset, 4))[0]
            assert actual in allowed, (
                f"{name} vtable+{offset:#x}: real entry {actual:#x}, "
                f"adapter accepts {sorted(hex(v) for v in allowed)}"
            )
    # Verify the PC scene traversal independently of the fixture's layout.
    # Pocket versus long-gun discard, for left/right hands. The native wrappers
    # pass a zero REF (implicit current slot) before these action IDs.
    for rva, action, call in ((0x1286E2,5,'ff9210040000'),(0x1286F0,9,'ff9010040000'),
                             (0x128762,6,'ff9210040000'),(0x128770,10,'ff9010040000')):
        assert read(rva,8) == bytes((0x6A,action))+bytes.fromhex(call)
    assert read(0x1286DC,2) == bytes.fromhex('6a00')
    assert read(0x12875C,2) == bytes.fromhex('6a00')
    # PushMode saves D0..E0, not E4. Pop reads E4 into E0, then clears E0.
    assert read(0x1E0DE6,6) == bytes.fromhex('8986e0000000')
    assert read(0x1E0E59,6) == bytes.fromhex('8b8ee4000000')
    assert read(0x1E0E7F,10) == bytes.fromhex('c786e000000000000000')
    # Null raw right item already has a safe jump around ShowItem on scope exit.
    assert read(0x1DFAE5,18) == bytes.fromhex('3bc37503cceb0b8b10538bc8ff92a8000000')
    assert read(0x1DFC37,6) == bytes.fromhex('ff90c0040000')
    assert read(0x1DFC3D,6) == bytes.fromhex('8b8884000000')
    # Mirrored high-level discard entries clear their own slots before the
    # shared PerformDrop callback: interception there would already be late.
    assert read(0x1EC1E0,9) == bytes.fromhex('568bf18a8646130000')
    assert read(0x201270,9) == bytes.fromhex('568bf18a8645130000')
    assert read(0x1EC202,6) == bytes.fromhex('ff92e8040000')
    assert read(0x2012D1,6) == bytes.fromhex('ff90e4040000')
    assert read(0x202928,5) == bytes.fromhex('e8b398feff')
    assert read(0x20297B,5) == bytes.fromhex('e8f0e8ffff')
    assert read(0x231150,6) == bytes.fromhex('ff92c0040000')
    assert read(0x231207,6) == bytes.fromhex('ff920c050000')
    assert read(0x231219,6) == bytes.fromhex('ff907c020000')
    assert read(0x231229,6) == bytes.fromhex('ff92b4040000')
    # Only full-auto mode 4 initializes the burst from the live ammo count.
    assert struct.unpack('<I',read(0x112654+3*4,4))[0] == 0x5125F1
    assert struct.unpack('<I', read(0x36A4C4 + 0x34, 4))[0] == 0x4EA890
    assert read(0xEA890, 6) == bytes.fromhex('a184299700c3')
    assert read(0x317C0, 43) == bytes.fromhex(
        '6683795e007421a1c0a08b0085c07501cca1c0a08b008b500c'
        '0fb7415e8b4a0c6bc0708d440190c333c0c3')
    assert read(0xEB376, 15) == bytes.fromhex('8b068bd98b4860578b793c85ff743b')
    # Binocular entry remembers the currently held left item before replacing
    # it with inventory type 0x10A. Our carry cycle can save that SAME item.
    assert read(0x1E0759,6) == bytes.fromhex('8986cc000000')
    assert read(0x1E0781,5) == bytes.fromhex('680a010000')
    assert struct.unpack('<I',read(0x39801C+0x58,4))[0] == 0x4E5C10
    assert struct.unpack('<I',read(0x39801C+0x5C,4))[0] == 0x4E5C20
    # Scoped placement calls actor +2A4, then copies the mutable stack
    # position into the boid goal. It must not invoke the second teleport.
    assert struct.unpack('<I',read(0x396334+0x2A4,4))[0] == 0x5051F0
    assert read(0x22810A,6) == bytes.fromhex('ff92a4020000')
    assert read(0x228110,12) == bytes.fromhex('8b5424108b4424148b4c2418')
    # Paired preflight matches the native movement integrator's time source.
    assert read(0x124A5E,13) == bytes.fromhex('d9464c57dae9dfe0f6c4447b18')
    assert read(0x124A7E,13) == bytes.fromhex('d9464ceb08a120088200d94050')
    assert read(0x124A8F,6) == bytes.fromhex('d80dcc8c7600')
    assert struct.unpack('<f',read(0x368CCC,4))[0] == 60.0
    # Human-shield direction descriptors: forward, backward, left, right.
    # +18 in each descriptor is the header compared by 627CC0.
    assert read(0x220974,6) == bytes.fromhex('8d86b4010000')
    assert read(0x22092E,6) == bytes.fromhex('8d96d4010000')
    assert read(0x2208ED,6) == bytes.fromhex('8d86f4010000')
    assert read(0x220909,6) == bytes.fromhex('8d8e14020000')
    print(f"PASS actual EXE: {len(prefixes)} adapter + {len(factory_prefixes)} factory + {len(pair_prefixes)} pair prefixes and {len(tables)} item vtables "
          f"({len(slots)} slots each), {len(expected_types)} item type IDs, "
          f"SetRootTM thunk and PC compressed scene locator links")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Usage: python " + sys.argv[0] + " GAME_EXE")
    try:
        verify(sys.argv[1])
    except (OSError, AssertionError, struct.error) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(1)
