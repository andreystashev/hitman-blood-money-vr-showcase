"""Regression tests for cache correctness, failure isolation and module selection.

Uses a real C++ compiler on tiny fixtures; no game, GPU or headset required.
"""
import contextlib
import io
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest import mock

from vr_build.cli import closure, select, source_dependencies
from vr_build.engine import Runner, cache_lock, dependency_paths, digest, report
from vr_build.targets import Target, catalogue


class NativeRunner(Runner):
    def compiler(self, arch, c=False):
        if os.name == "nt":
            return super().compiler(arch, c)
        compiler = shutil.which("g++")
        if not compiler:
            raise unittest.SkipTest("g++ required for portable workflow fixtures")
        return compiler, digest(compiler)


class WorkflowTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="vr-workflow-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        # Space in an include path exercises make dependency escaping in practice.
        (self.root / "with space").mkdir()
        self.header = self.root / "with space/value.hpp"
        self.header.write_text("#define VALUE 1\n")
        (self.root / "fixture.cpp").write_text('#include "with space/value.hpp"\nint main(){return VALUE==1?0:1;}\n')
        self.target = Target("fixture.x86", ("Camera",), ("fixture.cpp",), test=True)
        self.toolchain = os.environ.get("VR_TOOLCHAIN", str(self.root / "toolchain"))

    def runner(self, output="dist", **kw):
        return NativeRunner(self.root, self.root / "cache", self.root / output, self.toolchain, jobs=2, **kw)

    def build(self, runner, targets=None):
        with contextlib.redirect_stdout(io.StringIO()):
            return runner.build(targets or [self.target])

    def test_reuse_and_header_invalidation_even_with_preserved_mtime(self):
        first = self.runner()
        self.assertEqual(self.build(first)[self.target.name]["status"], "BUILT")
        second = self.runner()
        self.assertEqual(self.build(second)[self.target.name]["status"], "CACHED")
        self.assertEqual(second.stats["objectsBuilt"], 0)
        old = self.header.stat()
        self.header.write_text("#define VALUE 2\n")
        os.utime(self.header, ns=(old.st_atime_ns, old.st_mtime_ns))
        third = self.runner()
        self.assertEqual(self.build(third)[self.target.name]["status"], "BUILT")
        result = third.test(self.target, {self.target.name: self.target}, {})
        self.assertEqual(result["status"], "FAIL")

    def test_flags_and_corrupted_output_invalidate_cache(self):
        self.build(self.runner())
        changed = Target("fixture.x86", ("Camera",), ("fixture.cpp",), test=True, flags=("-DNEW_OPTION",))
        runner = self.runner()
        self.build(runner, [changed])
        self.assertEqual(runner.stats["objectsBuilt"], 1)
        runner.artifact(changed).write_bytes(b"corrupted")
        repaired = self.runner()
        self.assertEqual(self.build(repaired, [changed])[changed.name]["status"], "BUILT")
        self.assertEqual(repaired.stats["objectsBuilt"], 0)

    def test_package_artifact_restored_to_new_output_with_assets(self):
        (self.root / "asset.bin").write_bytes(b"runtime asset")
        product = Target("product", ("Camera",), ("fixture.cpp",), output="Fixture.exe",
                         assets=(("asset.bin", "runtime.bin"),))
        first = self.runner()
        self.assertEqual(self.build(first, [product])[product.name]["status"], "BUILT")
        original_hash = digest(first.artifact(product))
        # A new preview must not depend on the previous package still existing.
        shutil.rmtree(first.output)
        second = self.runner(output="preview with space")
        result = self.build(second, [product])[product.name]
        self.assertEqual(result["status"], "CACHED")
        self.assertTrue(result["restored"])
        self.assertEqual(second.stats["objectsBuilt"], 0)
        self.assertEqual(second.stats["linksBuilt"], 0)
        self.assertEqual(second.stats["linksRestored"], 1)
        self.assertEqual(digest(second.artifact(product)), original_hash)
        self.assertEqual((second.output / "runtime.bin").read_bytes(), b"runtime asset")
        self.assertEqual(second.test(product, {product.name: product}, {})["status"], "PASS")

    def test_package_restore_rejects_changed_dependencies_and_honors_force(self):
        product = Target("product", ("Camera",), ("fixture.cpp",), output="Fixture.exe")
        self.build(self.runner(), [product])
        old = self.header.stat()
        self.header.write_text("#define VALUE 2\n")
        os.utime(self.header, ns=(old.st_atime_ns, old.st_mtime_ns))
        changed = self.runner(output="changed-preview")
        result = self.build(changed, [product])[product.name]
        self.assertEqual(result["status"], "BUILT")
        self.assertFalse(result["restored"])
        self.assertEqual(changed.stats["objectsBuilt"], 1)
        self.assertEqual(changed.test(product, {product.name: product}, {})["status"], "FAIL")
        forced = self.runner(output="forced-preview", force=True)
        result = self.build(forced, [product])[product.name]
        self.assertEqual(result["status"], "BUILT")
        self.assertFalse(result["restored"])
        self.assertEqual(forced.stats["objectsBuilt"], 1)
        self.assertEqual(forced.stats["linksBuilt"], 1)

    def test_corrupted_cached_package_artifact_is_relinked(self):
        product = Target("product", ("Camera",), ("fixture.cpp",), output="Fixture.exe")
        first = self.runner()
        self.build(first, [product])
        cached = first.cache / "products" / product.name / product.output
        cached.write_bytes(b"corrupted")
        second = self.runner(output="fresh-preview")
        result = self.build(second, [product])[product.name]
        self.assertEqual(result["status"], "BUILT")
        self.assertEqual(second.stats["objectsBuilt"], 0)
        self.assertEqual(second.stats["linksBuilt"], 1)
        self.assertEqual(digest(cached), digest(second.artifact(product)))
        self.assertEqual(second.test(product, {product.name: product}, {})["status"], "PASS")

    def test_existing_warm_package_seeds_new_artifact_cache(self):
        product = Target("product", ("Camera",), ("fixture.cpp",), output="Fixture.exe")
        first = self.runner()
        self.build(first, [product])
        cached = first.cache / "products" / product.name / product.output
        cached.unlink()
        second = self.runner()
        self.assertEqual(self.build(second, [product])[product.name]["status"], "CACHED")
        self.assertEqual(second.stats["linksBuilt"], 0)
        self.assertEqual(digest(cached), digest(second.artifact(product)))
        third = self.runner(output="fresh-preview")
        self.assertTrue(self.build(third, [product])[product.name]["restored"])

    def test_unchanged_objects_are_shared_between_targets(self):
        other = Target("other.x86", ("Hands",), ("fixture.cpp",), test=True)
        runner = self.runner()
        self.build(runner, [self.target, other])
        self.assertEqual(runner.stats["objectsBuilt"], 1)
        self.assertEqual(runner.stats["linksBuilt"], 2)

    def test_shared_cache_does_not_reuse_another_worktrees_source(self):
        original = self.runner()
        self.build(original)
        other_root = self.root / "other-worktree"
        (other_root / "with space").mkdir(parents=True)
        (other_root / "fixture.cpp").write_text((self.root / "fixture.cpp").read_text())
        (other_root / "with space/value.hpp").write_text("#define VALUE 2\n")
        other = NativeRunner(other_root, self.root / "cache", other_root / "dist", self.toolchain, jobs=2)
        self.build(other)
        self.assertEqual(other.stats["objectsBuilt"], 1)
        self.assertEqual(other.test(self.target, {self.target.name: self.target}, {})["status"], "FAIL")

    def test_one_broken_source_does_not_block_independent_test(self):
        (self.root / "broken.cpp").write_text("this is not C++\n")
        broken = Target("broken.x86", ("Reload",), ("broken.cpp",), test=True)
        runner = self.runner()
        builds = self.build(runner, [broken, self.target])
        self.assertEqual(builds[broken.name]["status"], "BLOCKED")
        targets = {t.name: t for t in (broken, self.target)}
        with contextlib.redirect_stdout(io.StringIO()):
            tests = runner.run_tests([broken, self.target], targets, builds)
        self.assertEqual(tests[broken.name]["status"], "BLOCKED")
        self.assertEqual(tests[self.target.name]["status"], "PASS")
        summary = {"action": "test", "modules": ["Full"], "seconds": 1, "builds": list(builds.values()),
                   "tests": list(tests.values()), "cache": runner.stats, "failed": True}
        report(self.root / "reports", summary)
        saved = json.loads((self.root / "reports/last.json").read_text())
        self.assertTrue(saved["failed"])
        self.assertEqual({r["status"] for r in saved["tests"]}, {"PASS", "BLOCKED"})

    def test_cache_lock_rejects_concurrent_writer_and_releases(self):
        with cache_lock(self.root / "cache"):
            with self.assertRaises(RuntimeError):
                with cache_lock(self.root / "cache"):
                    pass
        with cache_lock(self.root / "cache"):
            pass

    def test_changed_header_selects_only_dependent_test(self):
        (self.root / "other.cpp").write_text("int main(){return 0;}\n")
        other = Target("hands.x86", ("Hands",), ("other.cpp",), test=True)
        targets = {t.name: t for t in (self.target, other)}
        names, tests = select(targets, "test", ["Full"], changes={"with space/value.hpp"}, root=self.root)
        self.assertEqual(names, {self.target.name})
        self.assertEqual(tests, names)
        self.assertIn(self.header.resolve(), source_dependencies(self.target, self.root))

    def test_changed_submodule_gitlink_selects_dependent_test(self):
        (self.root / "other.cpp").write_text("int main(){return 0;}\n")
        other = Target("hands.x86", ("Hands",), ("other.cpp",), test=True)
        targets = {t.name: t for t in (self.target, other)}
        names, tests = select(targets, "test", ["Full"], changes={"with space"}, root=self.root)
        self.assertEqual(names, {self.target.name})
        self.assertEqual(tests, names)

    def test_changed_selection_reads_shared_graph_once_and_refreshes_next_call(self):
        twin = Target("fixture.x64", ("Camera",), ("fixture.cpp",), arch="x64", test=True)
        targets = {t.name: t for t in (self.target, twin)}
        original_read = Path.read_text
        reads = []

        def count_read(path, *args, **kw):
            reads.append(path)
            return original_read(path, *args, **kw)

        with mock.patch.object(Path, "read_text", count_read):
            names, tests = select(targets, "test", ["Full"], changes={"with space/value.hpp"}, root=self.root)
        self.assertEqual(tests, set(targets))
        self.assertEqual(names, tests)
        self.assertEqual(reads.count((self.root / "fixture.cpp").resolve()), 1)
        self.assertEqual(reads.count(self.header.resolve()), 1)
        (self.root / "new.hpp").write_text("#define NEW_VALUE 1\n")
        self.header.write_text('#include "../new.hpp"\n#define VALUE 1\n')
        names, _ = select(targets, "test", ["Full"], changes={"new.hpp"}, root=self.root)
        self.assertEqual(names, set(targets))

    def test_dependency_cache_keeps_include_search_paths_separate(self):
        (self.root / "policy.cpp").write_text('#include "policy.hpp"\nint main(){return POLICY;}\n')
        for directory in ("camera", "hands"):
            (self.root / directory).mkdir()
            (self.root / directory / "policy.hpp").write_text("#define POLICY 0\n")
        camera = Target("camera.x86", ("Camera",), ("policy.cpp",), includes=("camera",), test=True)
        hands = Target("hands.x86", ("Hands",), ("policy.cpp",), includes=("hands",), test=True)
        targets = {t.name: t for t in (camera, hands)}
        names, tests = select(targets, "test", ["Full"], changes={"camera/policy.hpp"}, root=self.root)
        self.assertEqual(names, {camera.name})
        self.assertEqual(tests, names)

    def test_single_reload_test_omits_unrelated_packages(self):
        targets = catalogue()
        names, tests = select(targets, "test", ["Full"], ["reload.game"])
        self.assertEqual(names, {"reload.game.x86"})
        self.assertEqual(tests, names)
        names, _ = select(targets, "test", ["Full"], ["integration.camera-export"])
        self.assertIn("camera.dll", names)
        self.assertNotIn("hands.dll", names)
        self.assertEqual(closure({"controls.helper.x86"}, targets), {"controls.helper.x86", "touch.input"})

    def test_python_verifier_only_needs_game_when_declared(self):
        runner = self.runner()
        (self.root / 'standalone.py').write_text('import sys\nassert len(sys.argv) == 1\n')
        standalone = Target('standalone', ('Settings',), test=True, verifier='standalone.py')
        self.assertEqual(runner.test(standalone, {}, {})['status'], 'PASS')
        (self.root / 'native.py').write_text('import sys\nassert len(sys.argv) == 2\n')
        native = Target('native', ('Settings',), test=True, verifier='native.py', requires_game=True)
        self.assertEqual(runner.test(native, {}, {})['status'], 'SKIP')
        self.assertEqual(runner.test(native, {}, {}, self.root / 'native.py')['status'], 'PASS')

    def test_catalogue_covers_every_existing_cpp_test(self):
        root = Path(__file__).resolve().parents[1]
        sources = {str(p) for t in catalogue().values() for p in source_dependencies(t, root)}
        for directory in ("src", "hands/src", "interaction/src", "reload/src"):
            for path in (root / directory).glob("*test.cpp"):
                self.assertIn(str(path.resolve()), sources, path.name)


if __name__ == "__main__":
    unittest.main(verbosity=2)
