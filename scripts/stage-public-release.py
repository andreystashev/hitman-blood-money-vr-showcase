"""Prepare local public artifacts only. Never publish or upload anything."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile


def stage(installer, payload, output, notes=None, channel='beta', english_only=False):
    if channel not in ('alpha', 'beta'):
        raise ValueError('Release channel must be alpha or beta')
    installer, payload, output = map(Path, (installer, payload, output))
    if output.exists():
        raise ValueError('Choose a new public output directory')
    manifest = json.loads((payload / 'payload-manifest.json').read_text(encoding='utf-8-sig'))
    version, commit = manifest.get('version'), manifest.get('sourceCommit')
    if not isinstance(version, str) or not re.fullmatch(r'[0-9]{1,5}(?:\.[0-9]{1,5}){3}', version):
        raise ValueError('Invalid release version')
    if not isinstance(commit, str) or not re.fullmatch(r'[0-9a-f]{40}', commit):
        raise ValueError('Invalid release source commit')
    expected = 'BloodMoneyVR-' + version + '-Setup.exe'
    if installer.name != expected or not installer.is_file():
        raise ValueError('Installer filename must match the checked payload version')
    # Explicit contents: no directory walk, logs, manifests with author paths,
    # build reports, game assets, traces, configuration or memory dumps.
    files = {expected: installer.read_bytes()}
    digest = hashlib.sha256(files[expected]).hexdigest()
    files[expected + '.sha256'] = (digest + '  ' + expected + '\n').encode('ascii')
    # English is the maintained player guide. Keep english_only in the API for
    # compatibility with existing build wrappers, including older payloads.
    for name in ('README-EN.txt',):
        files[name] = (payload / name).read_bytes()
    if notes is not None:
        files['RELEASE-NOTES.md'] = Path(notes).read_bytes()
    else:
        files['RELEASE-NOTES.md'] = ('# Blood Money VR ' + version + ' ' + channel + '\n\n'
            'Community test build. See the included installation and controls guides.\n'
            'Reports are exported locally and shared only by the tester.\n').encode('utf-8')
    record = {'formatVersion': 1, 'version': version, 'channel': channel,
              'sourceCommit': commit, 'installer': expected, 'installerSha256': digest,
              'files': [{'file': name, 'sha256': hashlib.sha256(data).hexdigest()}
                        for name, data in sorted(files.items())]}
    files['release.json'] = (json.dumps(record, indent=2) + '\n').encode('utf-8')
    archive = output.parent / ('BloodMoneyVR-' + version + '-' + channel + '.zip')
    if archive.exists():
        raise ValueError('Public ZIP already exists; do not replace a published artifact')
    output.mkdir(parents=True)
    for name, data in files.items():
        (output / name).write_bytes(data)
    with zipfile.ZipFile(archive, 'x', compression=zipfile.ZIP_DEFLATED) as writer:
        for name, data in sorted(files.items()):
            writer.writestr(name, data)
    return record, archive


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('installer', 'payload', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--notes', type=Path)
    parser.add_argument('--channel', choices=('alpha', 'beta'), default='beta')
    parser.add_argument('--english-only', action='store_true')
    args = parser.parse_args()
    record, archive = stage(args.installer, args.payload, args.output, args.notes, args.channel, args.english_only)
    print('Local public files: ' + str(args.output))
    print('Public ' + args.channel + ' ZIP: ' + str(archive))
    print('Installer SHA256: ' + record['installerSha256'])
    print('No files were uploaded.')


if __name__ == '__main__':
    main()
