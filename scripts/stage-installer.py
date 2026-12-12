"""Build a small installer payload from an explicitly verified VR package.

No compiler, game process, installer, or audio extractor is started here. The
source package is read-only; defaults come from versioned profiles, never a
developer's live INI files. Only the allowlist below can enter the payload.
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath, PureWindowsPath
import re
import sys


RUNTIME_FILES = (
    "LaunchVR.exe", "LaunchCamera.exe", "BloodMoneyCamera.dll",
    "BloodMoneyHands.dll", "BloodMoneyReload.dll", "MetaVRHost.exe",
    "HandsRelay.exe", "BloodMoneyHandsRelay64.dll", "MetaTouchTracking.exe",
    "TouchInput.exe", "openvr_api.dll",
)
OPENXR_RUNTIME_FILES = ("OpenXRVRHost.exe", "openxr_loader.dll")
OPENXR_LICENSE_FILES = ("OPENXR-LICENSE", "JSONCPP-LICENSE")
DXVK_FILES = tuple("renderer-dxvk-x86/" + name
                   for name in ("d3d9.dll", "LICENSE", "provenance.json"))
ON12_FILES = tuple("renderer-d3d9on12-x86/" + name
                   for name in ("d3d9.dll", "NOTICE.txt", "provenance.json"))
CONFIG_FILES = (
    "camera.ini", "vr.ini", "hands.ini", "reload.ini", "mod.ini",
    "weapon-grips.ini", "grip-tuning.ini",
)
REPOSITORY_FILES = (
    ("Settings-BloodMoney-VR.cmd", "Settings-BloodMoney-VR.cmd"),
    ("Collect-Diagnostics.cmd", "Collect-Diagnostics.cmd"),
    ("Collect-Diagnostics.ps1", "Collect-Diagnostics.ps1"),
    ("Record-BloodMoney-VR.cmd", "Record-BloodMoney-VR.cmd"),
    ("Record-VR.ps1", "Record-VR.ps1"),
    ("scripts/record-vr.py", "record-vr.py"),
    ("installer/README-EN.txt", "README-EN.txt"),
    ("vendor/OPENVR-LICENSE", "OPENVR-LICENSE"),
    ("vendor/MINHOOK-LICENSE", "MINHOOK-LICENSE"),
    ("vendor/oculus/LICENSE.txt", "OCULUS-SDK-LICENSE.txt"),
    ("THIRD-PARTY-AUDIO.txt", "THIRD-PARTY-AUDIO.txt"),
)
MANIFEST_NAME = "payload-manifest.json"
VERSION_PATTERN = r"[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+"


def checked_version(value):
    if not isinstance(value, str) or not re.fullmatch(VERSION_PATTERN, value):
        raise ValueError("Version must have four numeric components")
    # Avoid conversion limits on pathological JSON input as well as the Windows
    # version-resource limit. Leading zeroes are retained for exact identity.
    if any(len(part.lstrip("0")) > 5 or int(part.lstrip("0") or "0") > 65535
           for part in value.split(".")):
        raise ValueError("Version components must be between 0 and 65535")
    return value


def checked_manifest_name(value):
    """Validate all source records, including records we will not distribute."""
    if not isinstance(value, str) or not value or "\x00" in value:
        raise ValueError("Invalid source manifest file name")
    normalized = value.replace("\\", "/")
    if (PureWindowsPath(value).drive or normalized.startswith("/") or
            ":" in normalized or any(p in ("", ".", "..") for p in normalized.split("/"))):
        raise ValueError("Unsafe source manifest file name: " + repr(value))
    path = PurePosixPath(normalized)
    if path.is_absolute():
        raise ValueError("Unsafe source manifest file name: " + repr(value))
    return str(path)


def read_input(path, boundary):
    path, boundary = Path(path), Path(boundary).resolve()
    resolved = path.resolve()
    if not resolved.is_relative_to(boundary) or not path.is_file():
        raise ValueError("Required payload input is missing or outside its source directory: " + str(path))
    data = path.read_bytes()
    if not data:
        raise ValueError("Required payload input is empty: " + str(path))
    return data


def read_manifest(package, version=None):
    package = Path(package).resolve()
    try:
        manifest = json.loads(read_input(package / "build-manifest.json", package).decode("utf-8-sig"))
    except (ValueError, UnicodeError) as error:
        raise ValueError("Invalid package build-manifest.json: " + str(error)) from error
    if not isinstance(manifest, dict) or not isinstance(manifest.get("files"), list):
        raise ValueError("Package manifest has no file list")
    package_version = manifest.get("version")
    match = (re.fullmatch(r"vr-dev-(" + VERSION_PATTERN + r")(?:-candidate)?", package_version)
             if isinstance(package_version, str) else None)
    if match is None:
        raise ValueError("Unsupported package version; expected vr-dev-1.2.3.4[-candidate]")
    actual_version = checked_version(match.group(1))
    if version is not None and checked_version(version) != actual_version:
        raise ValueError("Installer version does not match the checked runtime package")
    commit = manifest.get("sourceCommit")
    if not isinstance(commit, str) or not re.fullmatch(r"[0-9a-fA-F]{40}", commit):
        raise ValueError("Package manifest has no valid source commit")
    records = {}
    for record in manifest["files"]:
        if not isinstance(record, dict):
            raise ValueError("Invalid source manifest record")
        name = checked_manifest_name(record.get("file"))
        key = name.casefold()
        if key in records:
            raise ValueError("Duplicate source manifest file: " + name)
        records[key] = record
    return manifest, records, actual_version


def metadata(root, package, version=None):
    """Read manifest identity without creating directories or staging files."""
    manifest, _, actual_version = read_manifest(package, version)
    return {
        "version": actual_version,
        "packageVersion": manifest["version"],
        "sourceCommit": manifest["sourceCommit"].lower(),
        "defaultProfileDirectory": str(Path(root).resolve() / "profiles" / ("dev-" + actual_version)),
    }


def stage(root, package, launcher, output, version=None, profile=None):
    root, package, launcher, output = map(Path, (root, package, launcher, output))
    root, package, launcher = root.resolve(), package.resolve(), launcher.resolve()
    output = output.absolute()
    if output.exists() or output.is_symlink():
        raise ValueError("Payload output already exists; choose a new staging directory")
    # Do not let an output accidentally become part of a read-only input tree.
    if output.resolve().is_relative_to(package):
        raise ValueError("Payload output must be outside the source package")
    if launcher.is_dir():
        launcher = launcher / "BloodMoneyVR.exe"
    if launcher.name != "BloodMoneyVR.exe":
        raise ValueError("Launcher input must be BloodMoneyVR.exe or its output directory")

    manifest, records, version = read_manifest(package, version)
    commit = manifest["sourceCommit"]
    if profile is None:
        profile = root / "profiles" / ("dev-" + version)
        profile_boundary = root
    else:
        profile = Path(profile).resolve()
        profile_boundary = profile
    # Validate all inputs before mkdir, including an explicit profile's seven
    # defaults. The payload manifest records their hashes without author paths.
    if output.resolve().is_relative_to(profile.resolve()):
        raise ValueError("Payload output must be outside the configuration profile")

    # Read and verify every input before creating output; these exact bytes are
    # then staged, avoiding a validation/copy race on the live source package.
    payload = {}
    # Historical Meta-only packages remain distributable. New packages must
    # carry the entire checked OpenXR group; never replace a missing loader or
    # host with the builder checkout's current binaries or third-party notices.
    openxr_files = OPENXR_RUNTIME_FILES + OPENXR_LICENSE_FILES
    with_openxr = any(name.casefold() in records or (package / name).exists()
                      for name in openxr_files)
    # Keep the pinned renderer and its notices tied to the checked package.
    # Older packages without a renderer remain valid; partial or unverified
    # renderer bundles must never silently turn into an Original-only setup.
    with_dxvk = any(name.casefold() in records or (package / name).exists()
                    for name in DXVK_FILES)
    with_on12 = any(name.casefold() in records or (package / name).exists()
                    for name in ON12_FILES)
    checked_files = (RUNTIME_FILES + (openxr_files if with_openxr else ()) +
                     (DXVK_FILES if with_dxvk else ()) + (ON12_FILES if with_on12 else ()))
    for name in checked_files:
        record = records.get(name.casefold())
        if record is None:
            raise ValueError("Required binary is absent from the source manifest: " + name)
        expected = record.get("sha256")
        if not isinstance(expected, str) or not re.fullmatch(r"[0-9a-fA-F]{64}", expected):
            raise ValueError("Invalid source binary hash: " + name)
        data = read_input(package / name, package)
        if (type(record.get("bytes")) is not int or record["bytes"] != len(data) or
                hashlib.sha256(data).hexdigest() != expected.lower()):
            raise ValueError("Source binary does not match the checked package manifest: " + name)
        payload[name] = data
    payload["BloodMoneyVR.exe"] = read_input(launcher, launcher.parent)
    for name in CONFIG_FILES:
        payload[name] = read_input(profile / name, profile_boundary)
    for source, destination in REPOSITORY_FILES:
        data = read_input(root / source, root)
        if source.startswith("installer/README-"):
            data = data.replace(b"@MOD_VERSION@", version.encode("ascii"))
        payload[destination] = data

    result = {
        "version": version,
        "sourceCommit": commit.lower(),
        "files": [{"file": name, "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}
                  for name, data in sorted(payload.items())],
    }
    output.mkdir(parents=True, exist_ok=False)
    for name, data in payload.items():
        (output / name).parent.mkdir(parents=True, exist_ok=True)
        with (output / name).open("xb") as stream:
            stream.write(data)
    with (output / MANIFEST_NAME).open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(result, stream, ensure_ascii=False, indent=2)
        stream.write("\n")
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("root", "package"):
        parser.add_argument("--" + name, required=True)
    for name in ("launcher", "output", "version", "profile-directory"):
        parser.add_argument("--" + name)
    parser.add_argument("--metadata", action="store_true",
                        help="Print package identity as JSON without staging any files")
    args = parser.parse_args(argv)
    if not args.metadata and (args.launcher is None or args.output is None):
        parser.error("--launcher and --output are required when staging a payload")
    try:
        if args.metadata:
            # PowerShell 5.1 may decode native stdout using the OEM code page.
            # ASCII JSON escapes preserve Unicode paths across that boundary.
            print(json.dumps(metadata(args.root, args.package, args.version), ensure_ascii=True))
            return 0
        result = stage(args.root, args.package, args.launcher, args.output,
                       args.version, args.profile_directory)
    except (OSError, ValueError) as error:
        parser.exit(1, "Installer payload refused: " + str(error) + "\n")
    print("Verified installer payload: " + str(len(result["files"])) + " files; version " + result["version"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
