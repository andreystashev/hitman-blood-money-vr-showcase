"""Fixture tests for installer staging; no live package or game is touched."""
import ast
import hashlib
import importlib.util
from contextlib import redirect_stderr, redirect_stdout
import io
import json
from pathlib import Path
import tempfile
import re
import unittest
import sys


SPEC = importlib.util.spec_from_file_location("stage_installer", Path(__file__).with_name("stage-installer.py"))
STAGE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(STAGE)


class InstallerCompatibilityPolicyTests(unittest.TestCase):
    """Keep the installer and lifecycle fixture bound to the native identities."""

    def setUp(self):
        root = Path(__file__).resolve().parent.parent
        self.profile = (root / "src" / "profile.hpp").read_text(encoding="utf-8")
        self.installer = (root / "installer" / "BloodMoneyVR.iss").read_text(encoding="utf-8-sig")
        self.hashes = dict(re.findall(r"(\w+Hash)\s*=\s*'([0-9a-f]{64})';", self.installer))
        tree = ast.parse((root / "scripts" / "test-installer-smoke.py").read_text(encoding="utf-8"))
        self.smoke_hashes = next(ast.literal_eval(node.value) for node in tree.body
            if isinstance(node, ast.Assign) and any(isinstance(target, ast.Name) and
                target.id == "SUPPORTED" for target in node.targets))

    def test_installer_and_fixture_accept_only_native_profile_hashes(self):
        native = set(re.findall(r'"([0-9a-f]{64})"', self.profile))
        self.assertEqual(set(self.hashes.values()), native)
        self.assertEqual(self.smoke_hashes, native)
        self.assertIn("bf5fbd3cff9b7e926a38b0719737a43fc96d42d03cfa618ee3b9ce17aee42d23", native)

    def test_installer_unknown_hash_guard_rejects_each_nonmatching_identity(self):
        guard = re.search(r"if ((?:\(Hash <> \w+Hash\)(?: and )?)+) then begin\s*"
                          r"SuppressibleMsgBox\(FmtMessage\(CustomMessage\('UnknownGame'\)", self.installer)
        self.assertIsNotNone(guard, "unknown EXEs must retain the explicit all-identities rejection guard")
        self.assertEqual(re.findall(r"Hash <> (\w+Hash)", guard.group(1)), list(self.hashes))
        for known in self.hashes.values():
            mutation = ("0" if known[0] != "0" else "1") + known[1:]
            self.assertNotIn(mutation, self.hashes.values())
            self.assertNotIn(mutation, self.smoke_hashes)


class InstallerStagingTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="VR-installer-stage-")
        self.addCleanup(self.temporary.cleanup)
        self.base = Path(self.temporary.name)
        self.root = self.base / "repository"
        self.package = self.base / "checked-package"
        self.launcher = self.base / "checked-launcher"
        self.output = self.base / "stage" / "payload"
        self.version = "0.1.8.154"
        for folder in (self.root, self.package, self.launcher):
            folder.mkdir()
        self.manifest = {"sourceCommit": "a" * 40, "version": "vr-dev-" + self.version + "-candidate", "files": []}
        for name in STAGE.RUNTIME_FILES:
            data = ("checked executable: " + name).encode()
            (self.package / name).write_bytes(data)
            self.manifest["files"].append({"file": name, "bytes": len(data),
                                           "sha256": hashlib.sha256(data).hexdigest()})
        for name in STAGE.CONFIG_FILES:
            path = self.root / "profiles" / ("dev-" + self.version) / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("[Default]\nFromTrackedProfile=1\n", encoding="utf-8")
            (self.package / name).write_text("[User]\nPrivateSetting=1\n", encoding="utf-8")
        for source, _ in STAGE.REPOSITORY_FILES:
            path = self.root / source
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("document " + source, encoding="utf-8")
        (self.launcher / "BloodMoneyVR.exe").write_bytes(b"checked launcher")
        self.save_manifest()

    def save_manifest(self):
        (self.package / "build-manifest.json").write_text(json.dumps(self.manifest), encoding="utf-8")

    def run_stage(self):
        return STAGE.stage(self.root, self.package, self.launcher, self.output, self.version)

    def refused(self, pattern):
        with self.assertRaisesRegex(ValueError, pattern):
            self.run_stage()
        self.assertFalse(self.output.exists(), "validation failures must not leave partial payloads")

    def test_exact_allowlist_and_tracked_defaults_without_private_paths(self):
        for name in ("camera.log", "hands-status.json", "weapon-drop-trace.jsonl", "HitmanBloodMoney.exe", "stereo-left.bmp"):
            (self.package / name).write_text("private runtime data", encoding="utf-8")
        (self.package / "interaction-audio").mkdir()
        (self.package / "interaction-audio" / "hit-blade.wav").write_bytes(b"game sound")
        result = self.run_stage()
        expected = {*STAGE.RUNTIME_FILES, *STAGE.CONFIG_FILES,
                    *(destination for _, destination in STAGE.REPOSITORY_FILES),
                    "BloodMoneyVR.exe", STAGE.MANIFEST_NAME}
        self.assertEqual({p.name for p in self.output.iterdir()}, expected)
        self.assertEqual({entry["file"] for entry in result["files"]}, expected - {STAGE.MANIFEST_NAME})
        self.assertEqual((self.output / "Settings-BloodMoney-VR.cmd").read_bytes(),
                         (self.root / "Settings-BloodMoney-VR.cmd").read_bytes())
        for name in STAGE.CONFIG_FILES:
            self.assertIn("FromTrackedProfile=1", (self.output / name).read_text())
            self.assertNotIn("PrivateSetting", (self.output / name).read_text())
        raw = (self.output / STAGE.MANIFEST_NAME).read_text(encoding="utf-8")
        self.assertNotIn(str(self.base), raw)
        self.assertEqual(set(result), {"version", "sourceCommit", "files"})
        for entry in result["files"]:
            data = (self.output / entry["file"]).read_bytes()
            self.assertEqual(entry["sha256"], hashlib.sha256(data).hexdigest())
            self.assertEqual(entry["bytes"], len(data))

    def test_tampered_runtime_binary_refused(self):
        (self.package / "BloodMoneyHands.dll").write_bytes(b"tampered")
        self.refused("does not match")

    def add_dxvk(self):
        for name in STAGE.DXVK_FILES:
            data = ("checked DXVK input: " + name).encode()
            path = self.package / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            self.manifest["files"].append({"file": name, "bytes": len(data),
                                           "sha256": hashlib.sha256(data).hexdigest()})
        self.save_manifest()

    def test_nested_dxvk_group_is_staged_with_checked_notices(self):
        self.add_dxvk()
        result = self.run_stage()
        records = {entry["file"] for entry in result["files"]}
        self.assertEqual(records, {*STAGE.RUNTIME_FILES, *STAGE.CONFIG_FILES, *STAGE.DXVK_FILES,
                                  *(destination for _, destination in STAGE.REPOSITORY_FILES),
                                  "BloodMoneyVR.exe"})
        for name in STAGE.DXVK_FILES:
            self.assertEqual((self.output / name).read_bytes(), (self.package / name).read_bytes())

    def test_on12_group_is_complete_and_hash_checked(self):
        for name in STAGE.ON12_FILES:
            data = ("checked D3D9On12 proxy input: " + name).encode()
            path = self.package / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            self.manifest["files"].append({"file": name, "bytes": len(data),
                                           "sha256": hashlib.sha256(data).hexdigest()})
        self.save_manifest()
        for name in STAGE.ON12_FILES:
            path = self.package / name
            original = path.read_bytes()
            path.write_bytes(b"changed proxy or notice")
            self.refused("does not match")
            path.write_bytes(original)
        result = self.run_stage()
        self.assertTrue(set(STAGE.ON12_FILES).issubset({r["file"] for r in result["files"]}))

    def test_each_dxvk_file_requires_manifest_matching_bytes_and_source(self):
        self.add_dxvk()
        original = list(self.manifest["files"])
        for name in STAGE.DXVK_FILES:
            with self.subTest(name=name):
                self.manifest["files"] = [r for r in original if r["file"] != name]
                self.save_manifest()
                self.refused("absent from the source manifest")
                self.manifest["files"] = original
                self.save_manifest()
                path = self.package / name
                data = path.read_bytes()
                path.write_bytes(b"tampered")
                self.refused("does not match")
                path.unlink()
                self.refused("missing")
                path.write_bytes(data)

    def test_unmanifested_dxvk_bundle_never_silently_ignored(self):
        path = self.package / STAGE.DXVK_FILES[0]
        path.parent.mkdir()
        path.write_bytes(b"unverified renderer")
        self.refused("absent from the source manifest")

    def add_openxr(self):
        for name in STAGE.OPENXR_RUNTIME_FILES + STAGE.OPENXR_LICENSE_FILES:
            data = ("checked OpenXR input: " + name).encode()
            (self.package / name).write_bytes(data)
            self.manifest["files"].append({"file": name, "bytes": len(data),
                                           "sha256": hashlib.sha256(data).hexdigest()})
        self.save_manifest()

    def test_openxr_group_stages_checked_binaries_and_notices(self):
        self.add_openxr()
        # The checked package owns both its binaries and their notices. A
        # different builder checkout must not substitute its vendor copies.
        for name in STAGE.OPENXR_RUNTIME_FILES + STAGE.OPENXR_LICENSE_FILES:
            (self.root / "vendor" / name).write_bytes(b"different current vendor version")
        result = self.run_stage()
        for name in STAGE.OPENXR_RUNTIME_FILES + STAGE.OPENXR_LICENSE_FILES:
            self.assertEqual((self.output / name).read_bytes(), (self.package / name).read_bytes())
        self.assertEqual({record["file"] for record in result["files"]},
                         {*STAGE.RUNTIME_FILES, *STAGE.CONFIG_FILES,
                          *(destination for _, destination in STAGE.REPOSITORY_FILES),
                          *STAGE.OPENXR_RUNTIME_FILES, *STAGE.OPENXR_LICENSE_FILES, "BloodMoneyVR.exe"})

    def test_each_openxr_group_file_requires_manifest_record(self):
        self.add_openxr()
        original = list(self.manifest["files"])
        for name in STAGE.OPENXR_RUNTIME_FILES + STAGE.OPENXR_LICENSE_FILES:
            with self.subTest(name=name):
                self.manifest["files"] = [r for r in original if r["file"] != name]
                self.save_manifest()
                self.refused("absent from the source manifest")

    def test_each_openxr_group_file_requires_matching_bytes(self):
        self.add_openxr()
        for name in STAGE.OPENXR_RUNTIME_FILES + STAGE.OPENXR_LICENSE_FILES:
            with self.subTest(name=name):
                path = self.package / name
                original = path.read_bytes()
                path.write_bytes(b"tampered")
                self.refused("does not match")
                path.write_bytes(original)

    def test_each_openxr_group_file_requires_source_file(self):
        self.add_openxr()
        for name in STAGE.OPENXR_RUNTIME_FILES + STAGE.OPENXR_LICENSE_FILES:
            with self.subTest(name=name):
                path = self.package / name
                original = path.read_bytes()
                path.unlink()
                self.refused("missing")
                path.write_bytes(original)

    def test_unmanifested_openxr_binary_never_silently_ignored(self):
        (self.package / "OpenXRVRHost.exe").write_bytes(b"unverified host")
        self.refused("absent from the source manifest")

    def test_missing_binary_and_manifest_record_refused(self):
        (self.package / "TouchInput.exe").unlink()
        self.refused("missing")
        (self.package / "TouchInput.exe").write_bytes(b"checked executable: TouchInput.exe")
        self.manifest["files"] = self.manifest["files"][:-1]
        self.save_manifest()
        self.refused("absent from the source manifest")

    def test_unsafe_names_rejected_even_for_unselected_files(self):
        for name in ("../secret.txt", "nested/../../secret", r"..\secret", r"C:\secret", "/secret", r"\\server\share", "a//b", "a/./b", "file:stream"):
            with self.subTest(name=name):
                self.manifest["files"].append({"file": name})
                self.save_manifest()
                self.refused("Unsafe")
                self.manifest["files"].pop()

    def test_duplicate_manifest_names_refused(self):
        self.manifest["files"].append(dict(self.manifest["files"][0], file="launchvr.EXE"))
        self.save_manifest()
        self.refused("Duplicate")

    def test_missing_profile_does_not_fall_back_to_live_configuration(self):
        (self.root / "profiles" / ("dev-" + self.version) / "hands.ini").unlink()
        self.refused("missing")

    def test_missing_launcher_and_notice_refused(self):
        (self.launcher / "BloodMoneyVR.exe").unlink()
        self.refused("missing")
        (self.launcher / "BloodMoneyVR.exe").write_bytes(b"launcher")
        (self.root / "vendor" / "OPENVR-LICENSE").unlink()
        self.refused("missing")

    def test_existing_output_is_never_overwritten(self):
        self.output.mkdir(parents=True)
        keep = self.output / "user.ini"
        keep.write_bytes(b"keep")
        with self.assertRaisesRegex(ValueError, "already exists"):
            self.run_stage()
        self.assertEqual(keep.read_bytes(), b"keep")

    def test_invalid_version_or_source_commit_refused(self):
        self.version = "../payload"
        self.refused("Version")
        self.version = "0.1.8.154"
        self.manifest["sourceCommit"] = "not a commit"
        self.save_manifest()
        self.refused("source commit")

    def test_size_mismatch_refused(self):
        self.manifest["files"][0]["bytes"] += 1
        self.save_manifest()
        self.refused("does not match")

    def test_different_runtime_version_refused(self):
        self.manifest["version"] = "vr-dev-0.1.8.153-candidate"
        self.save_manifest()
        self.refused("version does not match")

    def test_future_version_automatically_uses_matching_defaults(self):
        future_version = "0.1.8.156"
        old_profile = self.root / "profiles" / ("dev-" + self.version)
        new_profile = old_profile.with_name("dev-" + future_version)
        old_profile.rename(new_profile)
        self.manifest["version"] = "vr-dev-" + future_version
        self.save_manifest()
        result = STAGE.stage(self.root, self.package, self.launcher, self.output)
        self.assertEqual(result["version"], future_version)
        for name in STAGE.CONFIG_FILES:
            self.assertEqual((self.output / name).read_bytes(), (new_profile / name).read_bytes())

    def test_custom_frozen_profile_without_matching_versioned_defaults(self):
        profile = self.base / "release-defaults"
        profile.mkdir()
        for name in STAGE.CONFIG_FILES:
            (profile / name).write_bytes(("[Release]\nVersioned=" + name + "\n").encode())
        self.manifest["version"] = "vr-dev-0.1.8.156-candidate"
        self.save_manifest()
        result = STAGE.stage(self.root, self.package, self.launcher, self.output, profile=profile)
        self.assertEqual(result["version"], "0.1.8.156")
        self.assertNotIn(str(profile), (self.output / STAGE.MANIFEST_NAME).read_text())
        records = {entry["file"]: entry for entry in result["files"]}
        for name in STAGE.CONFIG_FILES:
            expected = (profile / name).read_bytes()
            self.assertEqual((self.output / name).read_bytes(), expected)
            self.assertNotIn(b"PrivateSetting", expected)
            self.assertEqual(records[name]["sha256"], hashlib.sha256(expected).hexdigest())

    def test_custom_profile_requires_every_nonempty_ini(self):
        profile = self.root / "profiles" / ("dev-" + self.version)
        (profile / "hands.ini").unlink()
        with self.assertRaisesRegex(ValueError, "missing"):
            STAGE.stage(self.root, self.package, self.launcher, self.output, profile=profile)
        self.assertFalse(self.output.exists())
        (profile / "hands.ini").write_bytes(b"")
        with self.assertRaisesRegex(ValueError, "empty"):
            STAGE.stage(self.root, self.package, self.launcher, self.output, profile=profile)
        self.assertFalse(self.output.exists())

    def test_profile_cannot_contain_payload_output(self):
        profile = self.root / "profiles" / ("dev-" + self.version)
        with self.assertRaisesRegex(ValueError, "outside the configuration profile"):
            STAGE.stage(self.root, self.package, self.launcher, profile / "payload", profile=profile)
        self.assertFalse((profile / "payload").exists())

    def test_metadata_cli_is_json_only_and_does_not_write_or_need_launcher(self):
        (self.launcher / "BloodMoneyVR.exe").unlink()
        # Metadata resolves a useful default even before that profile is saved.
        self.manifest["version"] = "vr-dev-0.1.8.156-candidate"
        self.save_manifest()
        before = {path.relative_to(self.base): (path.read_bytes() if path.is_file() else None)
                  for path in self.base.rglob("*")}
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            code = STAGE.main(["--root", str(self.root), "--package", str(self.package), "--metadata"])
        self.assertEqual(code, 0)
        self.assertEqual(err.getvalue(), "")
        self.assertEqual(json.loads(out.getvalue()), {
            "version": "0.1.8.156", "packageVersion": "vr-dev-0.1.8.156-candidate",
            "sourceCommit": "a" * 40,
            "defaultProfileDirectory": str(self.root / "profiles" / "dev-0.1.8.156"),
        })
        after = {path.relative_to(self.base): (path.read_bytes() if path.is_file() else None)
                 for path in self.base.rglob("*")}
        self.assertEqual(before, after)

    def test_staging_cli_supports_auto_version_and_custom_profile(self):
        profile = self.root / "profiles" / ("dev-" + self.version)
        self.manifest["version"] = "vr-dev-0.1.8.156"
        self.save_manifest()
        out = io.StringIO()
        with redirect_stdout(out):
            code = STAGE.main(["--root", str(self.root), "--package", str(self.package),
                               "--launcher", str(self.launcher), "--output", str(self.output),
                               "--profile-directory", str(profile)])
        self.assertEqual(code, 0)
        self.assertEqual(json.loads((self.output / STAGE.MANIFEST_NAME).read_text())["version"], "0.1.8.156")

    def test_unsupported_manifest_versions_and_component_overflow_refused(self):
        for version in (None, 155, [], {}, "vr-main-0.1.8.155", "0.1.8.155", "vr-dev-1.2.3",
                        "vr-dev-1.2.3.4-other", "vr-dev-1.2.3.65536", "vr-dev-1.2.3.-1",
                        "vr-dev-1.2.3.４", "vr-dev-1.2.3." + "9" * 5000):
            with self.subTest(version=str(version)[:80]):
                self.manifest["version"] = version
                self.save_manifest()
                with self.assertRaises(ValueError):
                    STAGE.stage(self.root, self.package, self.launcher, self.output)
                self.assertFalse(self.output.exists())

    def test_explicit_version_is_checked_for_metadata_and_staging(self):
        for version in ("0.1.8.156", "1.2.3.65536", "1.2.3", 155):
            with self.subTest(version=version):
                with self.assertRaises(ValueError):
                    STAGE.metadata(self.root, self.package, version)
                with self.assertRaises(ValueError):
                    STAGE.stage(self.root, self.package, self.launcher, self.output, version)
                self.assertFalse(self.output.exists())

    def test_windows_version_component_boundaries(self):
        self.manifest["version"] = "vr-dev-0.65535.0.65535-candidate"
        self.save_manifest()
        self.assertEqual(STAGE.metadata(self.root, self.package)["version"], "0.65535.0.65535")

    def test_malformed_manifest_values_refused_without_type_errors(self):
        cases = ([], None, {"files": None}, dict(self.manifest, files=[None]),
                 dict(self.manifest, files=[{"file": None}]),
                 dict(self.manifest, sourceCommit=["a" * 40]),
                 dict(self.manifest, files=[{"file": "../private"}]))
        for manifest in cases:
            with self.subTest(manifest=manifest):
                (self.package / "build-manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
                with self.assertRaises(ValueError):
                    STAGE.metadata(self.root, self.package)
                self.assertFalse(self.output.exists())


if __name__ == "__main__":
    # The repository's verifier runner appends its GameExe argument. These
    # tests use private fixtures only and never read that game file.
    unittest.main(argv=[sys.argv[0]], testRunner=unittest.TextTestRunner(stream=sys.stdout))
