"""Execute the shipped PowerShell collector on isolated synthetic packages.

No live game, existing logs, network service or installed mod is inspected.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import zipfile


ROOT = Path(__file__).resolve().parent.parent
COLLECTOR = ROOT / "Collect-Diagnostics.ps1"
POWERSHELL = shutil.which("powershell.exe") or shutil.which("pwsh.exe")
SECRET = "DO_NOT_EXPORT_PRIVATE_MARKER_8e53b30c"
PRIVATE_PATH = r"C:\Users\PRIVATE_BETA_TEST_USER\Documents\private-save.dmp"
EMAIL = "private-user@example.invalid"
FAKE_PID = 123456789


@unittest.skipUnless(os.name == "nt" and POWERSHELL, "Windows PowerShell collector fixture")
class DiagnosticsTests(unittest.TestCase):
    def setUp(self):
        self.base = ROOT / "reports-vr" / "diagnostics-tests"
        self.base.mkdir(parents=True, exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(prefix="case-", dir=self.base)
        self.workspace = Path(self.temporary.name)
        self.mod = self.workspace / "mod with spaces"
        self.mod.mkdir()
        self.output = self.workspace / "local reports"
        self.addCleanup(self.cleanup_fixture)

    def cleanup_fixture(self):
        # Verify the exact recursive-cleanup target belongs to this test area.
        self.assertEqual(self.workspace.resolve().parent, self.base.resolve())
        self.assertTrue(self.workspace.name.startswith("case-"))
        self.temporary.cleanup()

    def write(self, name, content):
        target = self.mod / name
        target.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(content, bytes):
            target.write_bytes(content)
        else:
            target.write_text(content, encoding="utf-8")
        return target

    def status(self, name, value):
        return self.write(name, json.dumps(value))

    def collect(self, default_output=False):
        output = self.mod / "diagnostics" if default_output else self.output
        before = set(output.glob("*.zip")) if output.exists() else set()
        args = [POWERSHELL, "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
                "-File", str(COLLECTOR), "-ModDirectory", str(self.mod)]
        if not default_output:
            args += ["-OutputDirectory", str(output)]
        result = subprocess.run(args, cwd=self.workspace, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                                errors="replace", timeout=30, check=False)
        self.assertEqual(result.returncode, 0, result.stdout)
        after = set(output.glob("*.zip"))
        self.assertEqual(len(after - before), 1, result.stdout)
        archive = (after - before).pop()
        with zipfile.ZipFile(archive) as package:
            self.assertEqual(set(package.namelist()), {"report.json", "README.txt"})
            exported = b"\n".join(package.read(name) for name in package.namelist()).decode("utf-8-sig")
            for private in (SECRET, PRIVATE_PATH, "PRIVATE_BETA_TEST_USER", EMAIL):
                self.assertNotIn(private, exported)
            report = json.loads(package.read("report.json").decode("utf-8-sig"))
        self.assertTrue(report["privacy"]["localExportOnly"])
        for key in ("automaticUpload", "rawLogsIncluded", "fullIniIncluded", "memoryDumpsIncluded",
                    "screenshotsIncluded", "pathsIncluded"):
            self.assertIs(report["privacy"][key], False)
        self.assertEqual(list(output.glob("report-*")), [], "generated staging directory leaked")
        return archive, report

    def test_empty_package_creates_local_report_with_missing_components(self):
        archive, report = self.collect(default_output=True)
        self.assertEqual(archive.parent, self.mod / "diagnostics")
        self.assertEqual(report["health"]["componentPresent"],
                         {"camera": False, "hands": False, "host": False,
                          "openxrHost": False, "reload": False})
        self.assertFalse(report["health"]["pidAgreementKnown"])
        self.assertFalse(report["health"]["openxrPidAgreementKnown"])
        self.assertFalse(report["package"]["manifestPresent"])

    def test_only_allowlisted_numeric_and_enum_status_fields_survive(self):
        self.status("logs/camera-status.json", {
            "pid": FAKE_PID, "captureFrames": 42, "captureCpuMeanMs": 2.125,
            "hookInstalled": True, "captureWidth": SECRET, "captureHeight": [1080, SECRET],
            "captureResult": {"private": PRIVATE_PATH}, "captureHz": "NaN",
            "trackingBackend": "Meta", "screenMode": "scripted", "tracking": SECRET,
            "unknownSecret": SECRET, "exe": PRIVATE_PATH, "email": EMAIL,
            "audioState": "disabled_or_disconnected", "audioVerified": False,
            "audioDevice": SECRET, "audioMessage": PRIVATE_PATH,
            "backendFallbackUsed": True, "backendFallbackReason": "meta_initialization_failed"})
        self.status("logs/hands-status.json", {"pid": FAKE_PID, "calibrated": True,
            "trackingMessage": SECRET, "runtimeCosts": {"gameplay": {
                "samples": 7, "lastMs": 0.75, "recentMs": SECRET, "unknown": EMAIL}}})
        _, report = self.collect()
        camera = report["components"]["camera"]
        self.assertEqual(camera["captureFrames"], 42)
        self.assertEqual(camera["captureCpuMeanMs"], 2.125)
        self.assertIs(camera["hookInstalled"], True)
        self.assertEqual(camera["trackingBackend"], "Meta")
        self.assertEqual(camera["screenMode"], "scripted")
        self.assertEqual(camera["audioState"], "disabled_or_disconnected")
        self.assertIs(camera["audioVerified"], False)
        self.assertIs(camera["backendFallbackUsed"], True)
        self.assertEqual(camera["backendFallbackReason"], "meta_initialization_failed")
        self.assertNotIn("audioDevice", camera)
        self.assertNotIn("audioMessage", camera)
        for key in ("captureWidth", "captureHeight", "captureResult", "captureHz", "tracking",
                    "unknownSecret", "exe", "email", "pid"):
            self.assertNotIn(key, camera)
        costs = report["components"]["hands"]["runtimeCosts"]["gameplay"]
        self.assertEqual(costs, {"samples": 7, "lastMs": 0.75})

    def test_logs_directory_wins_and_legacy_root_is_only_a_fallback(self):
        self.status("camera-status.json", {"captureFrames": 900})
        self.status("logs/camera-status.json", {"captureFrames": 12})
        self.status("hands-status.json", {"inputEvents": 15})
        self.write("logs/hands-status.json", "{broken json " + SECRET)
        _, report = self.collect()
        self.assertEqual(report["components"]["camera"]["captureFrames"], 12)
        self.assertEqual(report["components"]["hands"]["inputEvents"], 15)

    def test_malformed_scalar_array_and_oversize_status_are_ignored(self):
        self.write("logs/camera-status.json", "{broken " + SECRET)
        self.write("logs/hands-status.json", json.dumps([{"inputEvents": 99, "path": PRIVATE_PATH}]))
        self.write("logs/BloodMoneyVR-status.json", json.dumps(SECRET))
        self.write("logs/reload-status.json", b" " * 131073)
        _, report = self.collect()
        self.assertTrue(all(not value for value in report["health"]["componentPresent"].values()))
        self.assertNotIn("inputEvents", report["components"]["hands"])

    def test_nonfinite_numbers_and_wrong_case_enums_are_not_exported(self):
        self.write("logs/camera-status.json", '{"captureHz":1e400,"captureCpuMeanMs":-1e400,'
                   '"trackingBackend":"meta","tracking":"VALID"}')
        _, report = self.collect()
        for key in ("captureHz", "captureCpuMeanMs", "trackingBackend", "tracking"):
            self.assertNotIn(key, report["components"]["camera"])

    def test_full_ini_unknown_keys_and_text_values_are_not_exported(self):
        self.write("hands.ini", "[Hands]\nEnabled=1\nHandWorldCollision=2\n"
                   "HeadRelative=not-a-number\nNativeArmReach=NaN\n"
                   "TrackedArmLengthPercent=1e3\nMaxArmStretchPercent=999999999\n"
                   "[Interaction]\nDebugMeleeInventory=0\nUnknown=" + SECRET + "\n"
                   "[Credentials]\nEmail=" + EMAIL + "\nPath=" + PRIVATE_PATH)
        self.write("camera.ini", ("[Tracking]\nBackend=Meta\n[Rendering]\nCaptureFastPath=1\n"
                                  "[Camera]\nUnitsPerMeter=100\nUnknown=" + SECRET).encode("utf-16"))
        self.write("vr.ini", "[VR]\nBackend=" + SECRET + "\nAutoStart=1\nFirstPerson=-1\n"
                   "ImmersiveReload=0.25\nStabilizeCamera=1.0000001\n")
        self.write("launcher.ini", "[Game]\nExe=" + PRIVATE_PATH + "\nToken=" + SECRET)
        _, report = self.collect()
        self.assertEqual(report["settings"]["hands.ini"], {
            "Hands.Enabled": 1, "Hands.HandWorldCollision": 2, "Interaction.DebugMeleeInventory": 0})
        self.assertEqual(report["settings"]["camera.ini"]["Tracking.Backend"], "Meta")
        self.assertEqual(report["settings"]["camera.ini"]["Camera.UnitsPerMeter"], 100)
        self.assertEqual(report["settings"]["vr.ini"], {
            "VR.AutoStart": 1, "VR.FirstPerson": -1, "VR.ImmersiveReload": 0.25})
        self.assertNotIn("launcher.ini", report["settings"])

    def test_manifest_verifies_only_exact_allowlisted_files(self):
        self.write("BloodMoneyCamera.dll", b"fixture camera binary")
        self.write("BloodMoneyHands.dll", b"changed fixture")
        digest = hashlib.sha256(b"fixture camera binary").hexdigest()
        self.status("payload-manifest.json", {"version": "0.1.8.164", "sourceCommit": "a" * 40,
            "sourcePath": PRIVATE_PATH, "builderEmail": EMAIL, "files": [
                {"file": "BloodMoneyCamera.dll", "sha256": digest, "secret": SECRET},
                {"file": "BloodMoneyHands.dll", "sha256": "0" * 64},
                {"file": "MetaVRHost.exe", "sha256": "0" * 64},
                {"file": "TouchInput.exe", "sha256": SECRET},
                {"file": PRIVATE_PATH, "sha256": "0" * 64},
                {"file": "../private-save.dmp", "sha256": "0" * 64},
                {"file": "unrelated.bin", "path": PRIVATE_PATH, "secret": SECRET}]})
        _, report = self.collect()
        package = report["package"]
        self.assertEqual(package["version"], "0.1.8.164")
        self.assertEqual(package["sourceCommit"], "a" * 40)
        self.assertEqual({row["file"]: row["state"] for row in package["files"]}, {
            "BloodMoneyCamera.dll": "match", "BloodMoneyHands.dll": "mismatch",
            "MetaVRHost.exe": "missing_or_unreadable", "TouchInput.exe": "invalid_manifest"})
        self.assertNotIn("sourcePath", package)

    def test_manifest_duplicates_and_untrusted_metadata_do_not_escape(self):
        self.status("payload-manifest.json", {"version": SECRET, "sourceCommit": EMAIL,
            "files": [{"file": "BloodMoneyCamera.dll", "sha256": "0" * 64}] * 2})
        _, report = self.collect()
        self.assertEqual(report["package"]["version"], "unknown")
        self.assertNotIn("sourceCommit", report["package"])
        self.assertEqual(report["package"]["files"], [
            {"file": "BloodMoneyCamera.dll", "state": "invalid_manifest"}])

    def test_malformed_payload_uses_development_manifest_fallback(self):
        self.write("payload-manifest.json", "not json " + SECRET)
        self.status("build-manifest.json", {"version": "vr-dev-0.1.8.164-candidate",
            "sourceCommit": "B" * 40, "sourcePath": PRIVATE_PATH, "files": []})
        _, report = self.collect()
        self.assertTrue(report["package"]["manifestPresent"])
        self.assertEqual(report["package"]["version"], "0.1.8.164")
        self.assertEqual(report["package"]["sourceCommit"], "b" * 40)

    def test_bounded_logs_export_error_counts_without_raw_lines(self):
        self.write("logs/camera.log", "old failed line\n" * 80 + "ordinary line\n" * 199 +
                   "failed access denied " + PRIVATE_PATH + " " + EMAIL + " " + SECRET + "\n")
        self.write("logs/hands.log", "current no issue " + SECRET)
        self.write("hands.log", "failed legacy text must not override logs")
        self.write("logs/reload.log", b"x" * 2097153)
        self.write("reload.log", "missing file " + PRIVATE_PATH)
        self.write("unknown-secret.log", "failed " + SECRET)
        self.write("memory.dmp", SECRET)
        self.write("screen.png", SECRET)
        _, report = self.collect()
        events = {row["component"]: row["categories"] for row in report["logEventCategories"]}
        self.assertEqual(events["camera.log"], {"access_denied": 1, "failed_operation": 1})
        self.assertEqual(events["hands.log"], {})
        self.assertEqual(events["reload.log"], {"missing_file": 1})
        self.assertNotIn("unknown-secret.log", events)

    def test_pid_agreement_is_boolean_and_host_own_pid_is_not_compared(self):
        self.status("logs/camera-status.json", {"pid": FAKE_PID})
        self.status("logs/hands-status.json", {"pid": FAKE_PID})
        self.status("logs/reload-status.json", {"pid": FAKE_PID})
        self.status("logs/BloodMoneyVR-status.json", {"gamePid": FAKE_PID, "hostPid": FAKE_PID + 55})
        _, report = self.collect()
        self.assertTrue(all(report["health"]["componentPresent"][name]
                            for name in ("camera", "hands", "host", "reload")))
        self.assertFalse(report["health"]["componentPresent"]["openxrHost"])
        self.assertIs(report["health"]["pidAgreementKnown"], True)
        self.assertIs(report["health"]["pidAgreement"], True)
        self.assertNotIn(str(FAKE_PID), json.dumps(report))
        self.status("logs/reload-status.json", {"pid": FAKE_PID + 1})
        _, report = self.collect()
        self.assertIs(report["health"]["pidAgreement"], False)
        self.status("logs/reload-status.json", {"pid": "123456789"})
        _, report = self.collect()
        self.assertIs(report["health"]["pidAgreementKnown"], False)

    def test_openxr_status_remains_distinct_from_stale_meta_and_exports_no_secrets(self):
        self.status("logs/camera-status.json", {"pid": FAKE_PID})
        self.status("logs/hands-status.json", {"pid": FAKE_PID})
        self.status("logs/reload-status.json", {"pid": FAKE_PID})
        self.status("logs/BloodMoneyVR-status.json", {
            "gamePid": FAKE_PID + 1, "framesSubmitted": 91, "error": -17})
        self.status("logs/BloodMoneyOpenXR-status.json", {
            "gamePid": FAKE_PID, "hostPid": FAKE_PID + 10, "backend": SECRET,
            "phase": "running", "renderMode": "scene", "sessionState": 5,
            "hostReady": True, "visible": True, "error": -92003,
            "framesSubmitted": 456, "headTracked": True, "leftTracked": False,
            "rightTracked": True, "leftInput": False, "rightInput": True,
            "sourceWidth": 1280, "sourceHeight": 1440, "localFloorOffsetMeters": 1.7,
            "recommendedEyeWidth": [1280, SECRET], "errorText": PRIVATE_PATH,
            "runtimeName": EMAIL, "secret": SECRET})
        self.write("logs/BloodMoneyOpenXR.log", "failed " + SECRET + " " +
                   PRIVATE_PATH + " " + EMAIL)
        _, report = self.collect()
        self.assertEqual(report["components"]["host"]["backend"], "Meta")
        self.assertEqual(report["components"]["host"]["framesSubmitted"], 91)
        xr = report["components"]["openxrHost"]
        self.assertEqual(xr, {"backend": "OpenXR", "phase": "running", "renderMode": "scene",
            "sessionState": 5, "hostReady": True, "visible": True, "error": -92003,
            "framesSubmitted": 456, "headTracked": True, "leftTracked": False,
            "rightTracked": True, "leftInput": False, "rightInput": True,
            "sourceWidth": 1280, "sourceHeight": 1440, "localFloorOffsetMeters": 1.7})
        self.assertEqual(report["health"]["pidAgreementBackend"], "Meta")
        self.assertTrue(report["health"]["componentPresent"]["openxrHost"])
        self.assertTrue(report["health"]["pidAgreementKnown"])
        self.assertFalse(report["health"]["pidAgreement"])
        self.assertTrue(report["health"]["openxrPidAgreementKnown"])
        self.assertTrue(report["health"]["openxrPidAgreement"])
        events = {row["component"]: row["categories"] for row in report["logEventCategories"]}
        self.assertEqual(events["BloodMoneyOpenXR.log"], {"failed_operation": 1})
        self.assertNotIn(str(FAKE_PID), json.dumps(report))

    def test_openxr_legacy_fallback_rejects_wrong_enums_types_and_pid(self):
        self.status("logs/camera-status.json", {"pid": FAKE_PID})
        self.write("logs/BloodMoneyOpenXR-status.json", "{broken " + SECRET)
        self.status("BloodMoneyOpenXR-status.json", {
            "gamePid": str(FAKE_PID), "framesSubmitted": 27, "phase": SECRET,
            "renderMode": "SCENE", "visible": [True, SECRET], "error": {"path": PRIVATE_PATH}})
        self.write("logs/BloodMoneyOpenXR.log", b"x" * 2097153)
        self.write("BloodMoneyOpenXR.log", "not found " + SECRET)
        _, report = self.collect()
        self.assertEqual(report["components"]["openxrHost"],
                         {"backend": "OpenXR", "framesSubmitted": 27})
        self.assertTrue(report["health"]["componentPresent"]["openxrHost"])
        self.assertFalse(report["health"]["openxrPidAgreementKnown"])
        self.assertFalse(report["health"]["openxrPidAgreement"])
        events = {row["component"]: row["categories"] for row in report["logEventCategories"]}
        self.assertEqual(events["BloodMoneyOpenXR.log"], {"missing_file": 1})

    def test_repeated_exports_preserve_every_unrelated_file(self):
        self.output.mkdir()
        keep = self.output / "unrelated-personal.txt"
        keep.write_text(SECRET, encoding="utf-8")
        self.write("existing-save.dmp", SECRET)
        first, _ = self.collect()
        first_digest = hashlib.sha256(first.read_bytes()).hexdigest()
        second, _ = self.collect()
        self.assertNotEqual(first, second)
        self.assertEqual(hashlib.sha256(first.read_bytes()).hexdigest(), first_digest)
        self.assertEqual(keep.read_text(encoding="utf-8"), SECRET)
        self.assertEqual((self.mod / "existing-save.dmp").read_text(encoding="utf-8"), SECRET)

    def test_reparse_logs_directory_is_not_followed(self):
        outside = self.workspace / "outside-private"
        outside.mkdir()
        (outside / "camera-status.json").write_text(json.dumps({"captureFrames": 777}), encoding="utf-8")
        link = self.mod / "logs"
        junction = False
        try:
            os.symlink(outside, link, target_is_directory=True)
        except (OSError, NotImplementedError):
            result = subprocess.run(["cmd.exe", "/d", "/c", "mklink", "/J", str(link), str(outside)],
                                    capture_output=True, timeout=10, check=False)
            if result.returncode:
                self.skipTest("Creating a test symlink/junction is not permitted")
            junction = True
        try:
            _, report = self.collect()
            self.assertNotIn("captureFrames", report["components"]["camera"])
            self.assertFalse(report["health"]["componentPresent"]["camera"])
        finally:
            if junction:
                os.rmdir(link)
            else:
                os.unlink(link)
        self.assertTrue((outside / "camera-status.json").exists())


if __name__ == "__main__":
    # The repository verifier supplies a GameExe argument; fixtures stay local.
    unittest.main(argv=[__file__], verbosity=2)
