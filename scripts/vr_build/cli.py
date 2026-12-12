"""Selection and reporting; no compiler needed for --list / --plan."""
import argparse
import fnmatch
import os
from pathlib import Path
import re
import subprocess
import time

from .engine import Runner, cache_lock, read_json, report
from .targets import MODULES, catalogue


ROOT = Path(__file__).resolve().parents[2]


def closure(names, targets):
    result = set(names)
    pending = list(result)
    while pending:
        for needed in targets[pending.pop()].needs:
            if needed not in result:
                result.add(needed)
                pending.append(needed)
    return result


def source_dependencies(target, root=ROOT, include_cache=None):
    """Include graph for change selection even on a fresh checkout (no cache required)."""
    result, pending = set(), [root / s for s in target.sources]
    if target.verifier:
        pending += [root / target.verifier, root / target.verifier.replace("verify-native.py", "src/" +
                    target.verifier.split("/")[0] + "_game.cpp")]
    includes = tuple((root / p).resolve() for p in target.includes) + (root.resolve(),)
    # Shared only within one selection: two ABI targets often read the identical
    # include graph. Never persist it across commands, where sources may change.
    include_cache = {} if include_cache is None else include_cache
    pending = [p.resolve() for p in pending]
    while pending:
        path = pending.pop()
        if path in result:
            continue
        result.add(path)
        key = (path, includes)
        if key not in include_cache:
            dependencies = []
            if path.suffix in (".c", ".cpp", ".h", ".hpp") and path.is_file():
                text = path.read_text(encoding="utf-8-sig")
                for include in re.findall(r'^\s*#\s*include\s*[<"]([^">]+)[">]', text, re.M):
                    found = next((p / include for p in [path.parent, *includes] if (p / include).is_file()), None)
                    if found:
                        dependencies.append(found.resolve())
            include_cache[key] = tuple(dependencies)
        pending.extend(include_cache[key])
    if target.hooks:
        result.update(p.resolve() for p in (root / "vendor/minhook").rglob("*") if p.suffix in (".h", ".c"))
    return result


def changed_files(root, since="HEAD"):
    def git(*arguments):
        process = subprocess.run(["git", "-C", str(root), *arguments], capture_output=True)
        if process.returncode:
            raise RuntimeError(process.stderr.decode("utf-8", errors="replace"))
        return process.stdout.decode("utf-8").split("\0")
    return {p for p in git("diff", "--name-only", "-z", since, "--") +
            git("ls-files", "--others", "--exclude-standard", "-z") if p}


def select(targets, action, modules, patterns=(), changes=None, root=ROOT, build_targets=()):
    tests = {n for n, t in targets.items() if t.test and
             ("Full" in modules or set(t.modules).intersection(modules))}
    products = {n for n, t in targets.items() if t.output and
                ("Full" in modules or set(t.modules).intersection(modules))}
    if patterns:
        tests = {n for n in tests if any(fnmatch.fnmatchcase(n.lower(), p.lower()) or
                 n.lower().startswith(p.lower() + ".") for p in patterns)}
        products = set()  # A single fixture should not force rebuilding its whole module.
        if not tests:
            raise ValueError("No tests matched; use --list to see test names")
    if build_targets:
        if any(n not in targets or not targets[n].output for n in build_targets):
            raise ValueError("Unknown package build target")
        products = set(build_targets)
    if changes is not None:
        paths = {str((root / p).resolve()) for p in changes}
        infrastructure = any(p.startswith("scripts/") or p.startswith(".github/") or
                             (p.startswith("build") and p.endswith(".ps1")) or
                             p in ("dev-vr.ps1", "test-vr.ps1", ".gitmodules") for p in changes)
        ini = any(p.endswith(".ini") for p in changes)
        if not infrastructure and not ini:
            include_cache, target_dependencies = {}, {}

            def dependencies(name):
                if name not in target_dependencies:
                    target_dependencies[name] = {str(p) for p in
                                                 source_dependencies(targets[name], root, include_cache)}
                return target_dependencies[name]

            def affected(name):
                # A submodule update appears in git diff as one directory path.
                # Include dependencies below that gitlink must also select users.
                return any(dependency == changed or dependency.startswith(changed + os.sep)
                           for n in closure({name}, targets)
                           for dependency in dependencies(n) for changed in paths)
            tests = {n for n in tests if affected(n)}
            products = {n for n in products if affected(n)}
    if action == "build":
        return closure(products, targets), set()
    if action == "test":
        return closure(tests, targets), tests
    return closure(products | tests, targets), tests


def arguments(argv=None):
    parser = argparse.ArgumentParser(description="Incremental Blood Money VR build and separate subsystem tests")
    parser.add_argument("action", choices=("build", "test", "check", "list"), nargs="?", default="check")
    parser.add_argument("--module", action="append", default=[])
    parser.add_argument("--test", action="append", default=[])
    parser.add_argument("--build-target", action="append", default=[], help=argparse.SUPPRESS)
    parser.add_argument("--changed", action="store_true", help="Only targets affected by staged/unstaged/untracked changes")
    parser.add_argument("--since", help="Compare to this Git revision, including committed and local changes")
    parser.add_argument("--failed", help="Rerun failed/blocked tests from a JSON report")
    parser.add_argument("--output", default="dist-vr-dev")
    parser.add_argument("--cache", default=".cache-vr")
    parser.add_argument("--reports", default="reports-vr")
    parser.add_argument("--toolchain", help="LLVM-MinGW directory (otherwise VR_TOOLCHAIN or tools/llvm-mingw*)")
    parser.add_argument("--jobs", type=int, default=min(4, os.cpu_count() or 1))
    parser.add_argument("--timeout", type=int, default=120, help="Seconds per test (compilation has a 180s minimum)")
    parser.add_argument("--game-exe", default=os.environ.get("VR_GAME_EXE"))
    parser.add_argument("--force", action="store_true", help="Rebuild selected targets without using cached objects")
    parser.add_argument("--plan", action="store_true")
    parser.add_argument("--extra-flag", action="append", default=[], help=argparse.SUPPRESS)
    return parser.parse_args(argv)


def main(argv=None):
    args = arguments(argv)
    started = time.monotonic()
    targets = catalogue()
    modules = [m for value in (args.module or ["Full"]) for m in value.split(",")]
    canonical = {m.lower(): m for m in ("Full", *MODULES)}
    try:
        modules = list(dict.fromkeys(canonical[m.lower()] for m in modules))
    except KeyError as error:
        raise ValueError(f"Unknown module {error}; choices: Full, {', '.join(MODULES)}") from error
    if args.jobs < 1 or args.timeout < 1:
        raise ValueError("Jobs and timeout must be positive")
    if args.failed:
        saved = read_json(ROOT / args.failed)
        if not saved or "tests" not in saved:
            raise ValueError("Failed-test report is missing or invalid")
        args.test = [r["name"] for r in saved["tests"] if r["status"] in ("FAIL", "BLOCKED")]
        if not args.test:
            print("No failed tests in the report.")
            return 0
        args.action = "test"
    changes = changed_files(ROOT, args.since or "HEAD") if args.changed or args.since else None
    if args.action == "list":
        for target in targets.values():
            if target.test and ("Full" in modules or set(target.modules).intersection(modules)):
                print(f"{target.name:38} {', '.join(target.modules)}")
        return 0
    names, tests = select(targets, args.action, modules, args.test, changes, build_targets=args.build_target)
    selected = [targets[n] for n in sorted(names)]
    if changes is not None:
        print("Changed files: " + (", ".join(sorted(changes)) or "none"))
    print(f"{args.action.upper()}: {len([t for t in selected if t.sources])} artifacts, "
          f"{len(tests)} tests; modules: {', '.join(modules)}; jobs: {args.jobs}", flush=True)
    if args.plan:
        for target in selected:
            print(("TEST  " if target.name in tests else "BUILD ") + target.name)
        return 0
    builds, results, stats = {}, {}, {}
    if selected:
        try:
            toolchain = args.toolchain or os.environ.get("VR_TOOLCHAIN")
            if not toolchain:
                toolchain = next(iter(sorted((ROOT / "tools").glob("llvm-mingw*"))), None)
            if not toolchain:
                raise RuntimeError("Place LLVM-MinGW in tools/llvm-mingw* or use --toolchain / VR_TOOLCHAIN")
            with cache_lock(ROOT / args.cache):
                runner = Runner(ROOT, ROOT / args.cache, ROOT / args.output, ROOT / toolchain,
                                args.jobs, args.force, args.timeout, args.extra_flag)
                builds = runner.build(selected)
                if tests:
                    results = runner.run_tests([targets[n] for n in sorted(tests)], targets, builds, args.game_exe)
                stats = runner.stats
        except (OSError, RuntimeError, ValueError) as error:
            builds["workflow.configuration"] = {"name": "workflow.configuration", "status": "FAIL", "seconds": 0, "reason": str(error)}
            results.update({n: {"name": n, "status": "BLOCKED", "seconds": 0, "reason": str(error)}
                            for n in tests if n not in results})
    summary = {"action": args.action, "modules": modules, "changedFiles": sorted(changes) if changes is not None else None,
               "seconds": time.monotonic() - started, "cache": stats,
               "builds": [builds[n] for n in sorted(builds)], "tests": [results[n] for n in sorted(results)],
               "failed": any(r["status"] in ("FAIL", "BLOCKED") for r in [*builds.values(), *results.values()])}
    print("\n" + report(ROOT / args.reports, summary))
    print(f"Report: {ROOT / args.reports / 'last.json'}")
    for result in [*builds.values(), *results.values()]:
        if result["status"] in ("FAIL", "BLOCKED") and result.get("log"):
            print(f"Failure log ({result['name']}): {result['log']}")
    return 1 if summary["failed"] else 0
