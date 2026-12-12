"""Exercise a real installer in an isolated folder; never run game code.

Installs, validates, updates and uninstalls the mod using a read-only copy of a
supported EXE as a compatibility fixture and a separately compiled test AppID.
Refuses an existing test registration or shortcuts. Tests same-folder and moved
installations while resetting all seven mod INIs to the shipped defaults and
resetting launcher preferences, preserving unknown files and the production registration.
"""
import argparse
import configparser
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import time
import uuid
import winreg


APP_KEY = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\{D3F39551-4E6C-456B-9A29-6DF9D7CB7A47}_is1"
SMOKE_APP_KEY = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\{8DE44CFA-A638-4B40-9A57-A43A5E987164}_is1"
CONFIG_FILES = (
    "camera.ini", "vr.ini", "hands.ini", "reload.ini", "mod.ini",
    "weapon-grips.ini", "grip-tuning.ini",
)
MODIFIER_DEFAULTS = (
    ("mod.ini", "Features", "AutoReload", "1"),
    ("mod.ini", "Features", "RecoverThrownBlades", "1"),
    ("mod.ini", "Features", "NativeMeleeFinishers", "1"),
    ("mod.ini", "Features", "PhysicalCrouch", "0"),
    ("mod.ini", "Controls", "SprintToggle", "1"),
    ("mod.ini", "UI", "WristControlHints", "1"),
    ("mod.ini", "UI", "ContextActionHints", "1"),
    ("mod.ini", "UI", "ContextHints", "1"),
    ("mod.ini", "UI", "PickupOutline", "1"),
    ("hands.ini", "Interaction", "PhysicalPunches", "1"),
    ("hands.ini", "Interaction", "PhysicalMelee", "1"),
    ("hands.ini", "Interaction", "PhysicalGunButt", "1"),
    ("mod.ini", "Features", "ThrownItemHits", "1"),
)
SUPPORTED = {
    "b45bf59665f98b6547152218f33a0fe006836290f004960a49c37918f22d2713",
    "c83423b8b5003297869bc1f2cca73ca4336caedd3cd45a3867ab205406dafa8d",
    "bf5fbd3cff9b7e926a38b0719737a43fc96d42d03cfa618ee3b9ce17aee42d23",
    "957fe9738a10cdc23c371628f36142e4cda65057f59127e277ebb05c68ded7ae",
    "63ac4d021f6541297ff71b15a2cb40cfdcffecdec4c1adc71dbbc20aa28a17a4",
}


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def run(program, *args):
    return subprocess.run([str(program), *map(str, args)], timeout=90,
                          creationflags=subprocess.CREATE_NO_WINDOW).returncode


def read_ini(path):
    data = path.read_bytes()
    # Windows INI writes preserve UTF-16 files as well as the ASCII release INIs.
    text = data.decode("utf-16" if data.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig")
    result = configparser.ConfigParser(interpolation=None)
    result.read_string(text)
    return result


def registration_snapshot(app_key):
    """Read both views without creating or modifying any registry entry."""
    def contents(key):
        values, children = {}, {}
        for index in range(winreg.QueryInfoKey(key)[1]):
            name, data, kind = winreg.EnumValue(key, index)
            values[name] = (kind, data)
        for index in range(winreg.QueryInfoKey(key)[0]):
            name = winreg.EnumKey(key, index)
            with winreg.OpenKey(key, name) as child:
                children[name] = contents(child)
        return {"values": values, "children": children}

    snapshot = {}
    for hive_name, hive in (("HKCU", winreg.HKEY_CURRENT_USER), ("HKLM", winreg.HKEY_LOCAL_MACHINE)):
        for view in (winreg.KEY_WOW64_32KEY, winreg.KEY_WOW64_64KEY):
            try:
                with winreg.OpenKey(hive, app_key, 0, winreg.KEY_READ | view) as key:
                    snapshot[(hive_name, view)] = contents(key)
            except FileNotFoundError:
                pass
    return snapshot


def registered_at(directory):
    entries = registration_snapshot(SMOKE_APP_KEY)
    return bool(entries) and all(
        "InstallLocation" in entry["values"] and
        Path(entry["values"]["InstallLocation"][1]).resolve() == directory.resolve()
        for entry in entries.values())


def registered_uninstaller(directory, fixture_root):
    """Resolve only the isolated AppID's current, in-fixture uninstaller."""
    directory, fixture_root = directory.resolve(), fixture_root.resolve()
    assert directory != fixture_root and directory.is_relative_to(fixture_root), "Uninstall target must be inside the fixture"
    entries = registration_snapshot(SMOKE_APP_KEY)
    assert entries, "The fixture AppID has no registered uninstaller"
    candidates = set()
    for entry in entries.values():
        values = entry["values"]
        assert "InstallLocation" in values and Path(values["InstallLocation"][1]).resolve() == directory, "Fixture registration points to a different directory"
        assert "UninstallString" in values, "Fixture registration has no UninstallString"
        command = values["UninstallString"][1]
        assert isinstance(command, str), "Fixture UninstallString must be text"
        match = re.fullmatch(r'\s*(?:"([^"]+)"|([^\s"]+))\s*', command)
        assert match, "Expected a single uninstaller path without command arguments"
        executable = Path(match[1] or match[2])
        assert executable.is_absolute(), "Registered uninstaller path must be absolute"
        executable = executable.resolve()
        assert executable.parent == directory and re.fullmatch(r"unins[0-9]+\.exe", executable.name, re.IGNORECASE), "Registered uninstaller must be a direct fixture file"
        assert executable.is_file(), "The registered fixture uninstaller is missing"
        candidates.add(executable)
    assert len(candidates) == 1, "Fixture registry views disagree on the uninstaller"
    return candidates.pop()


def fixture_shortcuts():
    shell = ctypes.WinDLL("shell32", use_last_error=True)
    shell.SHGetFolderPathW.argtypes = [wintypes.HWND, ctypes.c_int, wintypes.HANDLE,
                                     wintypes.DWORD, wintypes.LPWSTR]
    shell.SHGetFolderPathW.restype = ctypes.c_long
    result = []
    for folder_id, label in ((0x0002, "Programs"), (0x0010, "Desktop")):
        folder = ctypes.create_unicode_buffer(32768)
        assert shell.SHGetFolderPathW(None, folder_id, None, 0, folder) == 0, "Find the user's " + label + " folder"
        result.extend((Path(folder.value) / (name + ".lnk"), arguments) for name, arguments in (
            ("Blood Money VR Installer Test", ""),
            ("Blood Money VR Installer Test Settings", "--settings"),
        ))
    return result


def shortcuts_target(shortcuts, directory):
    for path, arguments in shortcuts:
        if not path.is_file():
            return False
        literal = "'" + str(path).replace("'", "''") + "'"
        script = ("[Console]::OutputEncoding=[System.Text.UTF8Encoding]::new($false);"
                  "$link=(New-Object -ComObject WScript.Shell).CreateShortcut(" + literal + ");"
                  "[pscustomobject]@{Target=$link.TargetPath;Arguments=$link.Arguments;"
                  "WorkingDirectory=$link.WorkingDirectory}|ConvertTo-Json -Compress")
        result = subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
                                capture_output=True, text=True, encoding="utf-8", timeout=30,
                                creationflags=subprocess.CREATE_NO_WINDOW, check=True)
        link = json.loads(result.stdout)
        if (Path(link["Target"]).resolve() != (directory / "BloodMoneyVR.exe").resolve() or
                Path(link["WorkingDirectory"]).resolve() != directory.resolve() or
                link["Arguments"] != arguments):
            return False
    return True


def add_user_marker(path, marker, utf16=False):
    data = path.read_bytes()
    encoding = "utf-16" if data.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig"
    text = data.decode(encoding)
    text += "\r\n; stale configuration marker\r\n[InstallerSmokeUser]\r\nMarker=" + marker + "\r\n"
    path.write_bytes(text.encode("utf-16" if utf16 else "utf-8"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--installer", required=True, type=Path)
    parser.add_argument("--game-exe", required=True, type=Path)
    parser.add_argument("--steam-game-exe", type=Path,
                        help="Optional exact Steam autodetection expectation; --game-exe may be a different supported PC build")
    parser.add_argument("--hold-fixture", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--test-identity", action="store_true",
                        help="Required: use a separately compiled /DInstallerSmoke installer; preserves the user's installed app registration")
    parser.add_argument("--default-renderer", choices=("Original", "DXVK"), default="Original",
                        help="Must match the installer's /DDefaultRenderer value")
    args = parser.parse_args()
    if not args.test_identity:
        parser.error("--test-identity and a separately compiled /DInstallerSmoke installer are required")
    production_registration = registration_snapshot(APP_KEY)
    assert not registration_snapshot(SMOKE_APP_KEY), "The test AppID is already installed; choose a clean fixture"
    shortcuts = fixture_shortcuts()
    assert not any(path.exists() for path, _ in shortcuts), "The fixture shortcuts already exist; do not overwrite them"
    assert args.output.is_absolute() and not args.output.exists(), "Choose a new absolute fixture directory"
    original_hash = digest(args.game_exe)
    assert original_hash in SUPPORTED, "Need a supported, unchanged game EXE"
    root = args.output.resolve()
    game = root / "\u0418\u0433\u0440\u0430 \u0441 \u043f\u0440\u043e\u0431\u0435\u043b\u0430\u043c\u0438" / "HitmanBloodMoney.exe"
    app = root / "\u041c\u043e\u0434 \u0441 \u043f\u0440\u043e\u0431\u0435\u043b\u0430\u043c\u0438"
    moved_app = root / "\u041d\u043e\u0432\u0430\u044f \u043f\u0430\u043f\u043a\u0430 \u043c\u043e\u0434\u0430"
    game.parent.mkdir(parents=True)
    shutil.copy2(args.game_exe, game)
    report = {"tests": [], "gameExecuted": False, "directory": str(root),
              "fixtureExecutable": str(args.game_exe.resolve()), "fixtureSha256": original_hash}

    def check(name, condition):
        assert condition, name
        report["tests"].append({"name": name, "status": "PASS"})

    def install(label, exe=game, destination=app):
        return run(args.installer, "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART",
                   "/SP-", '/TASKS=desktopicon', "/LANG=english",
                   *(["/GAMEEXE=" + str(exe)] if exe is not None else []), "/DIR=" + str(destination),
                   '/FIXTUREAPPID=8DE44CFA-A638-4B40-9A57-A43A5E987164',
                   "/LOG=" + str(root / (label + ".log")))

    def uninstall(label, destination):
        return run(registered_uninstaller(destination, root), "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART",
                   "/LOG=" + str(root / (label + ".log")))

    try:
        check("install-unicode-path", install("install") == 0)
        config = (app / "launcher.ini").read_text(encoding="utf-8-sig")
        check("game-path-written", "Exe=" + str(game) in config)
        def fresh_launcher(directory, selected_game, language="en"):
            ini = read_ini(directory / "launcher.ini")
            return (set(ini.sections()) == {"Game", "Launcher"} and
                    dict(ini["Game"]) == {"exe": str(selected_game)} and
                    dict(ini["Launcher"]) == {"connection": "Auto", "language": language,
                                               "renderer": args.default_renderer})

        check("fresh-launcher-settings", fresh_launcher(app, game))
        check("installed-launcher-validates", run(app / "BloodMoneyVR.exe", "--validate") == 0)
        check("fixture-registration-created", registered_at(app))
        check("fixture-shortcuts-created", shortcuts_target(shortcuts, app))
        settings_entry = app / "Settings-BloodMoney-VR.cmd"
        check("installed-settings-entry", settings_entry.is_file() and
              '"%~dp0BloodMoneyVR.exe" --settings' in settings_entry.read_text(encoding="utf-8-sig"))
        payload = json.loads((app / "payload-manifest.json").read_text(encoding="utf-8"))
        check("payload-hashes", all(digest(app / entry["file"]) == entry["sha256"] for entry in payload["files"]))
        if args.default_renderer == "DXVK":
            dxvk_names = {"renderer-dxvk-x86/" + name for name in ("d3d9.dll", "LICENSE", "provenance.json")}
            check("nested-dxvk-bundle-installed", dxvk_names.issubset({entry["file"] for entry in payload["files"]}) and
                  all((app / name).is_file() for name in dxvk_names))
        factory_settings = {name: (app / name).read_bytes() for name in CONFIG_FILES}

        def factory_configs(directory):
            return all((directory / name).is_file() and
                       (directory / name).read_bytes() == data
                       for name, data in factory_settings.items())

        version = tuple(map(int, payload["version"].split(".")))
        fresh_settings = {name: read_ini(app / name) for name in ("mod.ini", "hands.ini")}
        reload_default, equip_default = ("1", "0") if version >= (0, 1, 8, 177) else ("0", "1")
        defaults = MODIFIER_DEFAULTS + (("mod.ini", "Features", "InventoryEquipAnimations", equip_default),)
        if version >= (0, 1, 8, 177):
            defaults = tuple(row for row in defaults if row[2] != "PickupOutline") + (
                ("mod.ini", "UI", "PickupOutline", "0"),
                ("hands.ini", "Interaction", "HostageGrab", "1"),
            )
        check("fresh-visible-modifier-defaults", all(
            fresh_settings[name].get(section, key, fallback=None) == expected
            for name, section, key, expected in defaults))
        check("fresh-punch-knockout-enabled", fresh_settings["hands.ini"]["Interaction"]["PunchKnockout"] == "1")
        check("fresh-physical-reload-default", fresh_settings["mod.ini"]["Features"]["ImmersiveReload"] == reload_default)
        vr_settings = app / "vr.ini"
        runtime_defaults = version >= (0, 1, 8, 170)
        if runtime_defaults:
            fresh = read_ini(vr_settings)
            check("fresh-auto-backend-and-fallback", fresh["VR"]["Backend"] == "Auto" and fresh["VR"]["AllowBackendFallback"] == "1")
            check("fresh-headset-audio-and-fallback", fresh["Audio"]["Output"] == "Auto" and fresh["Audio"]["FallbackToDefault"] == "1")
        # An old profile must not silently survive an update, even when the
        # same installer version is used again. Include every shipped INI and
        # a UTF-16 calibration file and stale launcher preferences.
        for name in CONFIG_FILES:
            add_user_marker(app / name, "stale-" + name, utf16=name == "camera.ini")
        vr_settings.write_bytes(b"[VR]\r\nBackend=Meta\r\nAllowBackendFallback=0\r\nAutoStart=0\r\n"
                                b"[Audio]\r\nOutput=Default\r\nFallbackToDefault=0\r\n")
        (app / "launcher.ini").write_text(
            "[Game]\nExe=" + str(game) + "\n[Launcher]\nConnection=VDXR\nLanguage=en\nRenderer=Original\n"
            "[OldLauncher]\nMarker=erase\n", encoding="utf-8")
        marker = app / "keep-user-file.txt"
        marker.write_text("belongs to the user", encoding="utf-8")
        check("update", install("update") == 0)
        check("update-resets-all-seven-configs", factory_configs(app))
        check("update-resets-launcher-preferences-and-unknown-keys", fresh_launcher(app, game))
        check("update-preserves-unknown-file", marker.read_text(encoding="utf-8") == "belongs to the user")
        check("update-restores-factory-runtime-settings", vr_settings.read_bytes() == factory_settings["vr.ini"])

        # Broken or missing settings are replaced before any postinstall INI
        # edits, rather than being parsed or carried into the new installation.
        (app / "camera.ini").write_bytes(b"\x00\xffbroken stale camera data")
        (app / "weapon-grips.ini").unlink()
        (app / "grip-tuning.ini").write_text("[OldCalibration]\nOffset=123\n", encoding="utf-16")
        (app / "hands.ini").write_bytes(b"[Interaction]\r\nPhysicalPunches=0\r\nDebugMeleeInventory=1\r\n")
        check("reinstall-repairs-missing-corrupt-and-utf16-settings", install("repair-settings") == 0)
        check("repaired-configs-match-all-seven-factory-files", factory_configs(app))
        for name in CONFIG_FILES:
            add_user_marker(app / name, "same-version-" + name)
        # Replacing a known config must unlink an old hardlink first, so a
        # separate user file cannot be changed through that config's inode.
        outside_config = root / "unrelated hardlinked config.txt"
        outside_bytes = b"unrelated user file must stay byte-identical\r\n"
        outside_config.write_bytes(outside_bytes)
        for name in ("camera.ini", "launcher.ini"):
            linked = app / name
            linked.unlink()
            os.link(outside_config, linked)
        check("same-version-reinstall", install("same-version-reinstall") == 0)
        check("same-version-reinstall-resets-all-seven-configs", factory_configs(app))
        check("same-version-reinstall-resets-launcher-preferences", fresh_launcher(app, game))
        check("config-hardlink-replacement-preserves-unrelated-file", outside_config.read_bytes() == outside_bytes)

        # A refused update must leave even stale settings untouched.
        for name in CONFIG_FILES:
            add_user_marker(app / name, "busy-" + name, utf16=name == "camera.ini")
        busy_settings = {name: (app / name).read_bytes() for name in CONFIG_FILES}

        # A short-lived helper owns only this private fixture path. No real
        # game/helper is terminated and no global process-name assumption is used.
        fixture = app / "busy fixture" / "TouchInput.exe"
        fixture.parent.mkdir()
        shutil.copy2(args.hold_fixture, fixture)
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateEventW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.BOOL, wintypes.LPCWSTR]
        kernel.CreateEventW.restype = wintypes.HANDLE
        kernel.SetEvent.argtypes = [wintypes.HANDLE]
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        event_name = "Local\\BloodMoneyVRInstallerSmoke-" + uuid.uuid4().hex
        event = kernel.CreateEventW(None, True, False, event_name)
        assert event, "CreateEventW"
        holder = None
        try:
            holder = subprocess.Popen([str(fixture), event_name], creationflags=subprocess.CREATE_NO_WINDOW)
            time.sleep(0.15)
            check("fixture-running", holder.poll() is None)
            check("busy-path-detected", run(app / "BloodMoneyVR.exe", "--check-install-path", app) == 4)
            check("neighbor-path-allowed", run(app / "BloodMoneyVR.exe", "--check-install-path", str(app) + " other") == 0)
            check("update-refuses-loaded-folder", install("busy-update") != 0)
            check("moved-update-refuses-loaded-old-folder", install("busy-moved-update", destination=moved_app) != 0)
            check("busy-moved-update-writes-no-new-payload", not (moved_app / "BloodMoneyVR.exe").exists())
            check("busy-moved-update-keeps-old-registration-and-shortcuts", registered_at(app) and shortcuts_target(shortcuts, app))
            check("uninstall-refuses-loaded-folder", uninstall("busy-uninstall", app) != 0)
            check("busy-refusal-keeps-files", (app / "BloodMoneyVR.exe").is_file() and all(
                (app / name).read_bytes() == data for name, data in busy_settings.items()))
        finally:
            kernel.SetEvent(event)
            if holder is not None:
                holder.wait(timeout=10)
            kernel.CloseHandle(event)

        bad = root / "unsupported" / "HitmanBloodMoney.exe"
        bad.parent.mkdir()
        bad.write_bytes(b"unsupported fixture, not executable")
        refused = root / "refused install"
        check("unsupported-exe-refused", install("unsupported", bad, refused) != 0)
        check("refusal-writes-no-payload", not (refused / "BloodMoneyVR.exe").exists())
        check("unsupported-exe-keeps-previous-installation", registered_at(app) and (app / "BloodMoneyVR.exe").is_file())
        equivalent_game_dir = str(game.parent) + "\\..\\" + game.parent.name
        check("game-directory-refused", install("game-dir", game, equivalent_game_dir) != 0)
        check("game-directory-untouched", not (game.parent / "BloodMoneyVR.exe").exists())

        # Changing the install folder must remove the registered old binaries,
        # install factory INIs in the new location, and retarget every shortcut.
        # Both the old location and the new destination contain stale settings;
        # only the game path preselected by the current wizard may be carried.
        mod_settings = app / "mod.ini"
        customized, changed_reload = re.subn(rb'(?im)^(AutoReload\s*=\s*)1(\r?)$', rb'\g<1>0\2', mod_settings.read_bytes())
        customized, changed_crouch = re.subn(rb'(?im)^(PhysicalCrouch\s*=\s*)0(\r?)$', rb'\g<1>1\2', customized)
        assert changed_reload == 1 and changed_crouch == 1, "Fresh modifier defaults must be explicit"
        mod_settings.write_bytes(customized)
        changed_game = root / "\u0414\u0440\u0443\u0433\u0430\u044f \u043a\u043e\u043f\u0438\u044f \u0438\u0433\u0440\u044b" / "HitmanBloodMoney.exe"
        changed_game.parent.mkdir()
        shutil.copy2(args.game_exe, changed_game)
        # Settings may have selected a different supported copy since setup's
        # previous-data record was written. Omit /GAMEEXE to test that choice.
        (app / "launcher.ini").write_text(
            "[Game]\nExe=" + str(changed_game) + "\n[Launcher]\nConnection=VDXR\nLanguage=en\n"
            "; keep connection choice\n[InstallerSmokeUser]\nMarker=keep-launcher\n", encoding="utf-8")
        moved_app.mkdir(exist_ok=True)
        for name in CONFIG_FILES:
            (moved_app / name).write_text("[StaleDestination]\nMarker=" + name + "\n",
                                         encoding="utf-16" if name == "camera.ini" else "utf-8")
        moved_marker = moved_app / "keep-new-user-file.txt"
        moved_marker.write_text("new destination belongs to the user", encoding="utf-8")
        old_app = app
        # Simulate a removed helper without interacting with antivirus software.
        # Setup must restore its own guard before invoking the old uninstaller.
        missing_helper = old_app / "BloodMoneyVR.exe"
        assert missing_helper.resolve().is_relative_to(root), "Missing-helper fixture must stay inside this smoke directory"
        missing_helper.unlink()
        check("moved-update-old-launcher-missing-fixture", not missing_helper.exists())
        check("moved-update", install("moved-update", exe=None, destination=moved_app) == 0)
        check("moved-update-resets-all-seven-destination-configs", factory_configs(moved_app))
        moved_features = read_ini(moved_app / "mod.ini")["Features"]
        check("moved-update-restores-factory-modifier-choices", moved_features["AutoReload"] == "1" and
              moved_features["PhysicalCrouch"] == "0" and moved_features["ImmersiveReload"] == reload_default and
              moved_features["InventoryEquipAnimations"] == equip_default)
        check("moved-update-resets-launcher-and-uses-current-wizard-game", fresh_launcher(moved_app, changed_game))
        old_binary_names = [entry["file"] for entry in payload["files"] if entry["file"].lower().endswith((".exe", ".dll"))]
        check("moved-update-removes-old-binaries", bool(old_binary_names) and all(not (old_app / name).exists() for name in old_binary_names))
        check("moved-update-relocates-settings-entry", not (old_app / settings_entry.name).exists() and
              (moved_app / settings_entry.name).is_file())
        check("moved-update-removes-retired-folder-settings", all(not (old_app / name).exists() for name in (*CONFIG_FILES, "launcher.ini")))
        check("moved-update-keeps-old-unknown-file", marker.read_text(encoding="utf-8") == "belongs to the user")
        check("moved-update-keeps-new-unknown-file", moved_marker.read_text(encoding="utf-8") == "new destination belongs to the user")
        check("moved-update-registers-new-directory", registered_at(moved_app))
        check("moved-update-retargets-shortcuts", shortcuts_target(shortcuts, moved_app))
        check("moved-launcher-validates", run(moved_app / "BloodMoneyVR.exe", "--validate") == 0)
        app = moved_app
        check("uninstall", uninstall("uninstall", app) == 0)
        check("uninstall-removes-binaries", not (app / "BloodMoneyVR.exe").exists() and not (app / "BloodMoneyCamera.dll").exists())
        check("uninstall-removes-settings-entry", not (app / settings_entry.name).exists())
        check("uninstall-keeps-fresh-launcher-settings", fresh_launcher(app, changed_game))
        check("uninstall-keeps-all-seven-factory-configs", factory_configs(app))
        check("uninstall-keeps-user-file", marker.read_text(encoding="utf-8") == "belongs to the user")
        check("uninstall-keeps-new-user-file", moved_marker.read_text(encoding="utf-8") == "new destination belongs to the user")
        check("uninstall-removes-fixture-registration-and-shortcuts", not registration_snapshot(SMOKE_APP_KEY) and not any(path.exists() for path, _ in shortcuts))
        check("original-game-unchanged", digest(args.game_exe) == original_hash and digest(game) == original_hash)
        check("changed-game-copy-unchanged", digest(changed_game) == original_hash)
        # With no GAMEEXE override and no previous registration, the actual
        # Steam library search must select a supported Steam installation, which
        # need not be the --game-exe fixture when testing a non-Steam PC build.
        auto = root / "Steam autodetection"
        auto_result = run(args.installer, "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART",
                          "/SP-", "/TASKS=desktopicon", "/LANG=english",
                          '/FIXTUREAPPID=8DE44CFA-A638-4B40-9A57-A43A5E987164',
                          "/DIR=" + str(auto), "/LOG=" + str(root / "steam-autodetect.log"))
        check("steam-library-autodetection", auto_result == 0)
        auto_config = (auto / "launcher.ini").read_text(encoding="utf-8-sig")
        auto_paths = [line[4:].strip() for line in auto_config.splitlines() if line.startswith("Exe=")]
        check("steam-path-auto-written", len(auto_paths) == 1 and Path(auto_paths[0]).is_absolute())
        auto_game = Path(auto_paths[0])
        check("steam-autodetect-fresh-english-launcher", fresh_launcher(auto, auto_game, "en"))
        check("steam-autodetect-supported-exe", auto_game.is_file() and digest(auto_game) in SUPPORTED)
        if args.steam_game_exe:
            check("steam-path-matches-expected", auto_game.resolve() == args.steam_game_exe.resolve())
        check("auto-detected-launcher-validates", run(auto / "BloodMoneyVR.exe", "--validate") == 0)
        check("auto-detected-install-uses-all-seven-factory-configs", factory_configs(auto))
        check("auto-detected-shortcuts-created", shortcuts_target(shortcuts, auto))
        check("auto-detection-uninstall", uninstall("auto-uninstall", auto) == 0)
        check("auto-detection-uninstall-clears-fixture-registration-and-shortcuts", not registration_snapshot(SMOKE_APP_KEY) and
              not any(path.exists() for path, _ in shortcuts))
    finally:
        # Leave all fixture files/logs for review. No recursive cleanup against a
        # computed destination, and never touch a different app installation.
        report["gameUnchanged"] = digest(args.game_exe) == original_hash
        report["productionRegistrationUnchanged"] = registration_snapshot(APP_KEY) == production_registration
        (root / "smoke-result.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
        assert report["productionRegistrationUnchanged"], "The production app registration was modified by a fixture"
    print("Installer smoke: " + str(len(report["tests"])) + " checks passed; game not executed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
