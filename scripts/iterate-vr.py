"""Make a scoped, runnable preview from a checked package, without a release/installer."""
import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

from vr_build.cli import ROOT, changed_files, select
from vr_build.engine import Runner, cache_lock, digest, report, write_json
from vr_build.targets import catalogue


def package_files(base, manifest):
    """Only manifest-listed payload, never runtime logs or paths outside the base."""
    files = {}
    for record in manifest.get('files', []):
        name = record['file']
        path = (base / name).resolve()
        if not path.is_relative_to(base) or path == base:
            raise ValueError('Invalid base package path: ' + name)
        if not path.is_file():
            raise ValueError('Base package file is missing: ' + name)
        # User INIs may differ from the recorded defaults, as in Check-VR.ps1.
        if path.suffix.lower() != '.ini' and digest(path).lower() != record['sha256'].lower():
            raise ValueError('Base package hash mismatch: ' + name)
        files[name] = path
    if not files or 'Launch-BloodMoney-VR.cmd' not in files:
        raise ValueError('Base is not a complete runnable VR package')
    return files


def iteration_selection(targets, changes, base_files, patterns=(), root=ROOT):
    # LaunchReload is renamed when the unified package is assembled.
    aliases = {'LaunchReload.exe': 'LaunchVR.exe'}
    runtime = {n for n, t in targets.items() if t.output and
               aliases.get(t.output, t.output) in base_files}
    names, tests = select(targets, 'check', ['Full'], changes=changes, root=root,
                          build_targets=sorted(runtime))
    if patterns:
        extra, extra_tests = select(targets, 'test', ['Full'], patterns, root=root)
        names |= extra
        tests |= extra_tests
    products = {n for n in names if n in runtime}
    if 'Launch-BloodMoney-VR.cmd' in base_files and 'BloodMoneyVR.exe' not in base_files:
        # Older scoped packages could omit the desktop launcher from the manifest.
        names |= {'installed.launcher', 'installed.launcher-test.x86'}
        tests.add('installed.launcher-test.x86')
        products.add('installed.launcher')
    return names, tests, products


def toolchain_path(root, supplied):
    if supplied or os.environ.get('VR_TOOLCHAIN'):
        return (root / (supplied or os.environ['VR_TOOLCHAIN'])).resolve()
    roots = [root]
    common = subprocess.run(['git', '-C', str(root), 'rev-parse', '--git-common-dir'],
                            capture_output=True, text=True, check=True).stdout.strip()
    roots.append((root / common).resolve().parent)
    for candidate in roots:
        tools = sorted((candidate / 'tools').glob('llvm-mingw*'))
        if tools:
            return tools[0]
    raise ValueError('Use -Toolchain or VR_TOOLCHAIN to select LLVM-MinGW')


def source_delta(root, manifest):
    changes = changed_files(root, manifest['sourceCommit'])
    # Exact recorded contents take precedence over Git's dirty flag: otherwise
    # every successful uncommitted fix is selected again in the next iteration.
    for record in manifest.get('sources', []):
        path = root / record['file']
        if path.is_file() and digest(path).lower() == record['sha256'].lower():
            changes.discard(record['file'])
        else:
            changes.add(record['file'])
    return changes


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', required=True)
    parser.add_argument('--output')
    parser.add_argument('--since', help='Also include a pre-fix commit in selection (base delta is always included)')
    parser.add_argument('--test', action='append', default=[], help='Additional regression; never removes affected tests')
    parser.add_argument('--cache', default='.cache-vr')
    parser.add_argument('--reports', default='reports-vr')
    parser.add_argument('--toolchain')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--game-exe', default=os.environ.get('VR_GAME_EXE'))
    parser.add_argument('--plan', action='store_true')
    args = parser.parse_args(argv)
    if args.jobs < 1:
        raise ValueError('Jobs must be positive')
    started = time.monotonic()
    base = (ROOT / args.base).resolve()
    output = (ROOT / (args.output or datetime.now().strftime('dist-vr-iterate-%Y%m%d-%H%M%S-%f'))).resolve()
    if output.exists() or output == base or base.is_relative_to(output):
        raise ValueError('Choose a new OutputDirectory; existing packages are never overwritten')
    manifest_path = base / 'build-manifest.json'
    base_hash = digest(manifest_path)
    manifest = json.loads(manifest_path.read_text(encoding='utf-8-sig'))
    revision = manifest.get('sourceCommit')
    if not revision:
        raise ValueError('Base manifest must record a sourceCommit')
    # A base ahead/on another branch must never silently downgrade components.
    ancestor = subprocess.run(['git', '-C', str(ROOT), 'merge-base', '--is-ancestor', revision, 'HEAD'],
                              capture_output=True)
    if ancestor.returncode:
        raise ValueError('Base sourceCommit must be an ancestor of HEAD; select its development branch/worktree')
    changes = source_delta(ROOT, manifest)
    if args.since:
        changes |= changed_files(ROOT, args.since)
    files = package_files(base, manifest)
    targets = catalogue()
    names, tests, products = iteration_selection(targets, changes, files, args.test)
    print(f'ITERATE: {len(products)} runtime components, {len(tests)} affected/additional tests', flush=True)
    print(f'Base: {base}\nOutput: {output}', flush=True)
    for name in sorted(names):
        print(('TEST  ' if name in tests else 'BUILD ') + name)
    if args.plan:
        return 0
    builds, results, stats = {}, {}, {}
    cache = (ROOT / args.cache).resolve()
    # Build/check first. A failed test leaves no runnable-looking preview behind.
    if names:
        with cache_lock(cache):
            runner = Runner(ROOT, cache, cache / 'iteration-products',
                            toolchain_path(ROOT, args.toolchain), jobs=args.jobs)
            builds = runner.build([targets[n] for n in sorted(names)])
            results = runner.run_tests([targets[n] for n in sorted(tests)], targets, builds, args.game_exe)
            stats = runner.stats
    summary = {'action': 'iterate', 'modules': ['Affected'], 'changedFiles': sorted(changes),
               'seconds': time.monotonic() - started, 'cache': stats,
               'builds': list(builds.values()), 'tests': list(results.values()),
               'failed': any(r['status'] in ('FAIL', 'BLOCKED') for r in [*builds.values(), *results.values()])}
    print(report(ROOT / args.reports, summary))
    if summary['failed']:
        return 1
    if digest(manifest_path) != base_hash:
        raise ValueError('Base manifest changed during the build; choose a completed package')
    # Copy only the checked payload and unchanged user settings. No profile/version
    # bump, docs regeneration, shortcut updates or installer staging on this path.
    output.mkdir(parents=True)
    for name, path in files.items():
        target = output / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, target)
    for name in products:
        target = targets[name]
        relative = 'LaunchVR.exe' if target.output == 'LaunchReload.exe' else target.output
        shutil.copy2(builds[name]['output'], output / relative)
        for source, relative in target.assets:
            (output / relative).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / source, output / relative)
    if 'Check-VR.ps1' in files:
        shutil.copy2(ROOT / 'Check-VR.ps1', output / 'Check-VR.ps1')
    scope = 'Iteration-scoped; base=' + str(manifest.get('version', base.name))
    command = ['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
               str(ROOT / 'write-vr-manifest.ps1'), '-OutputDirectory', os.path.relpath(output, ROOT), '-ValidationScope', scope]
    subprocess.run(command, cwd=ROOT, check=True, capture_output=True, text=True)
    final = json.loads((output / 'build-manifest.json').read_text(encoding='utf-8-sig'))
    write_json(output / 'iteration-check.json', summary)
    final['iteration'] = {'baseDirectory': str(base), 'baseManifestSha256': base_hash,
                          'baseSourceCommit': revision, 'baseValidationScope': manifest.get('validationScope'),
                          'products': sorted(products), 'tests': sorted(tests),
                          'changedFiles': sorted(changes), 'report': 'iteration-check.json',
                          'createdUtc': datetime.now(timezone.utc).isoformat()}
    write_json(output / 'build-manifest.json', final)
    print(f'Ready: {output / "Launch-BloodMoney-VR.cmd"}')
    print(f'Total: {time.monotonic()-started:.2f}s; no installer built.')
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:
        print('Iteration failed: ' + str(error), file=sys.stderr)
        sys.exit(1)
