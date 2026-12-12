"""Small standard-library build runner: dependency files, cached objects, isolated tests."""
import concurrent.futures
import contextlib
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import threading
import time
import xml.etree.ElementTree as ET


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def signature(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True).encode()).hexdigest()


def write_json(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")
    temporary.replace(path)


def read_json(path):
    try:
        return json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def dependency_paths(text, root):
    # -MT vr avoids confusing the make rule's colon with a Windows drive letter.
    text = text.replace("\\\n", "").replace("\\\r\n", "")
    if not text.startswith("vr:"):
        raise ValueError("Invalid compiler dependency file")
    tokens = re.findall(r"(?:\\.|[^\s])+", text[3:])
    return sorted({str((Path(root) / re.sub(r"\\([ #:$\\])", r"\1", token)).resolve())
                   for token in tokens})


@contextlib.contextmanager
def cache_lock(cache):
    """OS-owned lock: crashes release it; two commands cannot corrupt shared outputs."""
    cache.mkdir(parents=True, exist_ok=True)
    with (cache / "run.lock").open("a+b") as handle:
        # Windows byte-range locks also deny reads of a locked byte. Acquire
        # before accessing the file; locking a byte beyond EOF is supported.
        handle.seek(0)
        try:
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise RuntimeError("Another VR build/test command is using this cache. "
                               "Wait for it or use a separate --cache directory.") from error
        try:
            yield
        finally:
            handle.seek(0)
            if os.name == "nt":
                msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)
            else:
                fcntl.flock(handle, fcntl.LOCK_UN)


def execute(command, cwd, timeout):
    """No shell; timeout kills only the process tree started by this command."""
    options = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP} if os.name == "nt" else {"start_new_session": True}
    process = subprocess.Popen([str(x) for x in command], cwd=cwd,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **options)
    try:
        output, _ = process.communicate(timeout=timeout)
        return process.returncode, output.decode("utf-8", errors="replace")
    except subprocess.TimeoutExpired:
        if os.name == "nt":
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"], capture_output=True)
        else:
            os.killpg(process.pid, signal.SIGKILL)
        output, _ = process.communicate()
        return 124, output.decode("utf-8", errors="replace") + f"\nTIMEOUT after {timeout}s\n"


class Runner:
    def __init__(self, root, cache, output, toolchain, jobs=4, force=False, timeout=120, extra_flags=()):
        self.root, self.cache, self.output = map(lambda p: Path(p).resolve(), (root, cache, output))
        self.toolchain = Path(toolchain).resolve()
        self.jobs, self.force, self.timeout = jobs, force, timeout
        self.extra_flags = tuple(extra_flags)
        self.hashes, self.compilers = {}, {}
        self.hash_lock = threading.Lock()
        self.print_lock = threading.Lock()
        self.stats = {"objectsBuilt": 0, "objectsCached": 0, "linksBuilt": 0, "linksCached": 0,
                      "linksRestored": 0}
        self.logs = self.cache / "logs"
        self.logs.mkdir(parents=True, exist_ok=True)

    def say(self, text):
        with self.print_lock:
            print(text, flush=True)

    def file_hash(self, path):
        # Dependency paths are already absolute. Re-resolving every SDK path for
        # every target makes an unchanged full build spend seconds on filesystem IO.
        path = os.path.abspath(os.fspath(path))
        # Content, not mtimes: Git checkout/reset and preserved timestamps are safe.
        with self.hash_lock:
            if path not in self.hashes:
                self.hashes[path] = digest(path)
            return self.hashes[path]

    def compiler(self, arch, c=False):
        key = (arch, c)
        if key not in self.compilers:
            triple = "i686" if arch == "x86" else "x86_64"
            name = triple + "-w64-mingw32-clang" + ("" if c else "++")
            compiler = self.toolchain / "bin" / (name + (".exe" if os.name == "nt" else ""))
            if not compiler.is_file():
                raise RuntimeError(f"Compiler missing: {compiler}")
            code, version = execute([compiler, "--version"], self.root, 30)
            if code:
                raise RuntimeError(version)
            # Include the actual driver/linker as well as a possible target wrapper.
            binaries = [compiler]
            for pattern in ("clang*.exe", "clang-[0-9]*", "ld.lld*", "libLLVM*.dll"):
                binaries += list((self.toolchain / "bin").glob(pattern))
            identity = signature([str(compiler), version, [(str(p), self.file_hash(p))
                                 for p in sorted(set(binaries)) if p.is_file()]])
            self.compilers[key] = (str(compiler), identity)
        return self.compilers[key]

    def artifact(self, target):
        if target.output:
            return self.output / target.output
        extension = ".dll" if "-shared" in target.link else ".exe"
        return self.cache / "bin" / target.name / (target.name + extension)

    def copy_artifact(self, source, destination):
        """Publish a checked artifact without exposing a partial DLL/EXE to callers."""
        destination.parent.mkdir(parents=True, exist_ok=True)
        temporary = destination.with_name(destination.stem + ".tmp" + destination.suffix)
        shutil.copy2(source, temporary)
        temporary.replace(destination)
        self.hashes.pop(str(destination), None)

    def units(self, target):
        if any(source in ("src/installed_launcher.cpp", "src/installed_launcher_test.cpp",
                          "src/launcher_shared_adapter_test.cpp") for source in target.sources):
            if not (self.root / "vendor/vr-mod-shared/include/vr_mod_shared/window.hpp").is_file():
                raise RuntimeError("Vendored launcher headers are missing. Restore the complete source tree.")
        units = []
        sources = [(s, False) for s in target.sources]
        if target.hooks:
            hde = "hde32" if target.arch == "x86" else "hde64"
            sources += [("vendor/minhook/src/" + s + ".c", True) for s in ("buffer", "hook", "trampoline", "hde/" + hde)]
        for source, c in sources:
            compiler, identity = self.compiler(target.arch, c)
            flags = ["-O2"] if c else ["-std=c++17", "-O2", *target.flags]
            includes = ("vendor/minhook/include",) if c else target.includes
            flags += ["-I" + str(self.root / p) for p in includes] + list(self.extra_flags)
            # Same source/ABI/defines/options => one object shared by DLLs and tests.
            key = signature([str(self.root / source), target.arch, flags, identity])
            directory = self.cache / "objects" / key
            units.append({"key": key, "source": str(self.root / source), "compiler": compiler,
                          "flags": flags, "output": directory / "unit.o", "meta": directory / "unit.json"})
        return units

    def fresh(self, meta, output, key):
        if self.force or not output.is_file():
            return False
        saved = read_json(meta)
        if saved.get("key") != key or not saved.get("dependencies"):
            return False
        try:
            return (saved.get("outputHash") == self.file_hash(output) and
                    all(self.file_hash(p) == h for p, h in saved["dependencies"].items()))
        except OSError:
            return False

    def compile_unit(self, unit):
        output, meta, key = unit["output"], unit["meta"], unit["key"]
        if self.fresh(meta, output, key):
            return {"status": "CACHED", "output": str(output)}
        output.parent.mkdir(parents=True, exist_ok=True)
        depfile, temporary = output.with_suffix(".d"), output.with_suffix(".tmp.o")
        command = [unit["compiler"], *unit["flags"], "-MD", "-MF", str(depfile), "-MT", "vr",
                   "-c", unit["source"], "-o", str(temporary)]
        code, text = execute(command, self.root, max(180, self.timeout))
        log = self.logs / (key + ".compile.log")
        log.write_text(text, encoding="utf-8")
        if code:
            temporary.unlink(missing_ok=True)
            return {"status": "FAIL", "log": str(log), "exitCode": code}
        dependencies = dependency_paths(depfile.read_text(encoding="utf-8"), self.root)
        temporary.replace(output)
        # Newly created outputs must replace any hashes read from a previous build.
        self.hashes.pop(str(output), None)
        write_json(meta, {"key": key, "dependencies": {p: self.file_hash(p) for p in dependencies},
                          "outputHash": self.file_hash(output)})
        return {"status": "BUILT", "output": str(output)}

    def link_target(self, target, units, compiled):
        started = time.monotonic()
        output = self.artifact(target)
        failed = [compiled[u["key"]] for u in units if compiled[u["key"]]["status"] == "FAIL"]
        if failed:
            return {"name": target.name, "status": "BLOCKED", "seconds": 0, "log": failed[0].get("log"),
                    "reason": "Source compilation failed" + (": " + failed[0]["reason"] if failed[0].get("reason") else "")}
        compiler, identity = self.compiler(target.arch)
        link = [str(self.root / p) if p.endswith(".lib") else p for p in target.link]
        dependencies = [str(u["output"]) for u in units] + [p for p in link if p.endswith(".lib")]
        # Track the SDK/CRT link inputs too; compiler version alone is insufficient.
        triple = "i686" if target.arch == "x86" else "x86_64"
        libdir = self.toolchain / (triple + "-w64-mingw32") / "lib"
        dependencies += [str(p) for p in libdir.glob("*.a")]
        key = signature([identity, link, [u["key"] for u in units]])
        meta = self.cache / "links" / (target.name + ".json")
        # Preview packages use a new directory so loaded DLLs remain untouched.
        # Keep the linked product in the cache too: an unchanged DLL can be copied
        # into that directory without invoking the linker again. The same content
        # and dependency checks apply to the package and cached copies.
        cached = self.cache / "products" / target.name / target.output if target.output else None
        restored = False
        if self.fresh(meta, output, key):
            status = "CACHED"
        elif cached and self.fresh(meta, cached, key):
            self.copy_artifact(cached, output)
            status, restored = "CACHED", True
        else:
            output.parent.mkdir(parents=True, exist_ok=True)
            temporary = output.with_name(output.stem + ".tmp" + output.suffix)
            command = [compiler, "-static", *[str(u["output"]) for u in units], *link, "-o", str(temporary)]
            code, text = execute(command, self.root, max(180, self.timeout))
            log = self.logs / (target.name + ".link.log")
            log.write_text(text, encoding="utf-8")
            if code:
                temporary.unlink(missing_ok=True)
                return {"name": target.name, "status": "FAIL", "seconds": time.monotonic() - started,
                        "log": str(log), "exitCode": code}
            temporary.replace(output)
            self.hashes.pop(str(output), None)
            write_json(meta, {"key": key, "dependencies": {p: self.file_hash(p) for p in dependencies},
                              "outputHash": self.file_hash(output)})
            status = "BUILT"
        if cached and (not cached.is_file() or self.file_hash(cached) != self.file_hash(output)):
            # Also seed older warm caches, whose valid product exists only in the
            # previous output directory. Test executables already live in cache.
            self.copy_artifact(output, cached)
        for source, name in target.assets:
            destination = output.parent / name
            destination.parent.mkdir(parents=True, exist_ok=True)
            if not destination.is_file() or self.file_hash(destination) != self.file_hash(self.root / source):
                shutil.copy2(self.root / source, destination)
                self.hashes.pop(str(destination), None)
        return {"name": target.name, "status": status, "seconds": time.monotonic() - started,
                "output": str(output), "restored": restored}

    def parallel(self, work, function):
        results = {}
        with concurrent.futures.ThreadPoolExecutor(max_workers=self.jobs) as pool:
            futures = {pool.submit(function, item): name for name, item in work.items()}
            for future in concurrent.futures.as_completed(futures):
                name = futures[future]
                try:
                    results[name] = future.result()
                except Exception as error:
                    results[name] = {"name": name, "status": "FAIL", "reason": str(error), "seconds": 0}
                if "." in name and results[name].get("name"):
                    self.say(f"[{results[name]['status']:7}] {name}")
        return results

    def build(self, targets):
        by_target = {t.name: self.units(t) for t in targets if t.sources}
        unique = {u["key"]: u for units in by_target.values() for u in units}
        compiled = self.parallel(unique, self.compile_unit)
        self.stats["objectsCached"] = sum(r["status"] == "CACHED" for r in compiled.values())
        self.stats["objectsBuilt"] = sum(r["status"] == "BUILT" for r in compiled.values())
        self.say(f"Objects: {self.stats['objectsBuilt']} compiled, {self.stats['objectsCached']} cached")
        results = self.parallel({t.name: t for t in targets if t.sources},
                                lambda t: self.link_target(t, by_target[t.name], compiled))
        self.stats["linksCached"] = sum(r["status"] == "CACHED" for r in results.values())
        self.stats["linksBuilt"] = sum(r["status"] == "BUILT" for r in results.values())
        self.stats["linksRestored"] = sum(r.get("restored", False) for r in results.values())
        return results

    def test(self, target, catalogue, builds, game_exe=None):
        started = time.monotonic()
        dependencies = {target.name, *target.needs}
        bad = [builds[n] for n in dependencies if n in builds and builds[n]["status"] in ("FAIL", "BLOCKED")]
        if bad:
            return {"name": target.name, "status": "BLOCKED", "seconds": 0,
                    "reason": "Required artifact failed to build", "log": bad[0].get("log")}
        if target.verifier:
            if target.requires_game and (not game_exe or not Path(game_exe).is_file()):
                return {"name": target.name, "status": "SKIP", "seconds": 0, "reason": "Game EXE not supplied/found"}
            import sys
            command = [sys.executable, self.root / target.verifier]
            if target.requires_game:
                command.append(Path(game_exe).resolve())
        else:
            artifact = self.artifact(target if target.sources else catalogue[target.needs[0]])
            if not artifact.is_file():
                return {"name": target.name, "status": "BLOCKED", "seconds": 0, "reason": "Artifact missing; omit --no-build"}
            fixture = self.cache / "fixtures" / target.name
            fixture.mkdir(parents=True, exist_ok=True)
            for name, relative in target.copies:
                destination = fixture / relative
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(self.artifact(catalogue[name]), destination)

            def expand(argument):
                argument = argument.replace("{fixture}", str(fixture)).replace("{pid}", str(os.getpid()))
                return re.sub(r"\{artifact:([^}]+)\}", lambda m: str(self.artifact(catalogue[m[1]])), argument)

            command = [artifact, *[expand(a) for a in target.args]]
        log = self.logs / (target.name + ".test.log")
        code, text = execute(command, self.cache / "fixtures" / target.name if not target.verifier else self.root, self.timeout)
        log.write_text(text, encoding="utf-8")
        return {"name": target.name, "status": "PASS" if code == target.expected else "FAIL",
                "seconds": time.monotonic() - started, "exitCode": code, "expectedExitCode": target.expected,
                "log": str(log)}

    def run_tests(self, selected, catalogue, builds, game_exe=None):
        function = lambda t: self.test(t, catalogue, builds, game_exe)
        results = self.parallel({t.name: t for t in selected if not t.exclusive}, function)
        # D3D devices, helper lifecycles and injected-runtime fixtures do not overlap.
        for target in selected:
            if target.exclusive:
                try:
                    results[target.name] = function(target)
                except Exception as error:
                    results[target.name] = {"name": target.name, "status": "FAIL", "seconds": 0, "reason": str(error)}
                self.say(f"[{results[target.name]['status']:7}] {target.name}")
        return results


def report(directory, summary):
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    name = time.strftime("%Y%m%d-%H%M%S") + "-" + str(os.getpid())
    # Keep old failure evidence readable after a subsequent run overwrites cache logs.
    for result in summary["builds"] + summary["tests"]:
        if result.get("log") and Path(result["log"]).is_file():
            saved_log = directory / (name + "-logs") / Path(result["log"]).name
            saved_log.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(result["log"], saved_log)
            result["log"] = str(saved_log.resolve())
    write_json(directory / (name + ".json"), summary)
    write_json(directory / "last.json", summary)
    rows = summary["builds"] + summary["tests"]
    lines = [f"VR {summary['action']}: {summary['seconds']:.2f}s; modules: {', '.join(summary['modules'])}",
             "STATUS   SECONDS  TARGET", *[f"{r['status']:8} {r.get('seconds', 0):7.2f}  {r['name']}"
             + (" — " + r["reason"] if r.get("reason") else "") for r in rows],
             json.dumps(summary["cache"]), f"Result: {'FAIL' if summary['failed'] else 'OK'}"]
    (directory / "last.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    suite = ET.Element("testsuite", name="VR", tests=str(len(summary["tests"])),
                       failures=str(sum(r["status"] in ("FAIL", "BLOCKED") for r in summary["tests"])),
                       skipped=str(sum(r["status"] == "SKIP" for r in summary["tests"])))
    for result in summary["tests"]:
        case = ET.SubElement(suite, "testcase", name=result["name"], time=f"{result.get('seconds', 0):.3f}")
        if result["status"] in ("FAIL", "BLOCKED"):
            ET.SubElement(case, "failure", message=result.get("reason", result["status"])).text = result.get("log", "")
        elif result["status"] == "SKIP":
            ET.SubElement(case, "skipped", message=result["reason"])
    ET.ElementTree(suite).write(directory / "junit.xml", encoding="utf-8", xml_declaration=True)
    return "\n".join(lines)
