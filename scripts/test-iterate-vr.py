"""Safety and impact selection for the runnable iteration path (no game needed)."""
import importlib.util
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch, Mock
import json
import contextlib
import io

from vr_build.engine import digest
from vr_build.targets import Target

spec = importlib.util.spec_from_file_location('iterate', Path(__file__).with_name('iterate-vr.py'))
iterate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(iterate)


class IterationTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='vr-iteration-')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name).resolve()
        (self.root / 'scope.hpp').write_text('#define SCOPE 1\n')
        (self.root / 'hands.cpp').write_text('#include "scope.hpp"\n')
        (self.root / 'scope_test.cpp').write_text('#include "scope.hpp"\n')
        (self.root / 'camera.cpp').write_text('')
        self.targets = {t.name: t for t in (
            Target('hands.dll', ('Hands',), ('hands.cpp',), output='Hands.dll'),
            Target('camera.dll', ('Camera',), ('camera.cpp',), output='Camera.dll'),
            Target('scope.x86', ('Weapons',), ('scope_test.cpp',), test=True),
            Target('camera.x86', ('Camera',), ('camera.cpp',), test=True),
            Target('installer', ('Launchers',), ('camera.cpp',), output='Installer.exe'),
        )}

    def select(self, changes, patterns=()):
        return iterate.iteration_selection(self.targets, changes,
            {'Hands.dll', 'Camera.dll'}, patterns, root=self.root)

    def test_scope_fix_selects_hands_and_regression_only(self):
        names, tests, products = self.select({'scope.hpp'})
        self.assertEqual(names, {'hands.dll', 'scope.x86'})
        self.assertEqual(tests, {'scope.x86'})
        self.assertEqual(products, {'hands.dll'})

    def test_additional_test_never_removes_affected_tests_or_dll(self):
        names, tests, products = self.select({'scope.hpp'}, ['camera'])
        self.assertEqual(tests, {'camera.x86', 'scope.x86'})
        self.assertIn('hands.dll', products)

    def test_documentation_change_needs_no_binary_build(self):
        self.assertEqual(self.select({'README.md'}), (set(), set(), set()))

    def test_legacy_package_without_desktop_launcher_builds_it(self):
        names, tests, products = iterate.iteration_selection(self.targets, {'README.md'},
            {'Hands.dll', 'Camera.dll', 'Launch-BloodMoney-VR.cmd'}, root=self.root)
        self.assertEqual(names, {'installed.launcher', 'installed.launcher-test.x86'})
        self.assertEqual(tests, {'installed.launcher-test.x86'})
        self.assertEqual(products, {'installed.launcher'})

    def test_infrastructure_still_runs_broad_checks_but_no_installer(self):
        names, tests, products = self.select({'scripts/vr_build/engine.py'})
        self.assertEqual(tests, {'scope.x86', 'camera.x86'})
        self.assertNotIn('installer', names)
        self.assertEqual(products, {'hands.dll', 'camera.dll'})

    def package(self):
        names = ['Launch-BloodMoney-VR.cmd', 'reload-audio/insert.wav', 'hands.ini']
        for name in names:
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b'base payload')
        return {'files': [{'file': n, 'sha256': digest(self.root / n)} for n in names]}

    def test_manifest_payload_allows_changed_user_ini_and_ignores_logs(self):
        manifest = self.package()
        (self.root / 'hands.ini').write_bytes(b'personal tuning')
        (self.root / 'camera.log').write_bytes(b'runtime')
        files = iterate.package_files(self.root, manifest)
        self.assertEqual(len(files), 3)
        self.assertEqual(files['hands.ini'].read_bytes(), b'personal tuning')
        self.assertNotIn('camera.log', files)

    def test_modified_payload_rejected(self):
        manifest = self.package()
        (self.root / 'reload-audio/insert.wav').write_bytes(b'corrupt')
        with self.assertRaisesRegex(ValueError, 'hash mismatch'):
            iterate.package_files(self.root, manifest)

    def test_path_outside_base_rejected(self):
        with self.assertRaisesRegex(ValueError, 'Invalid base package path'):
            iterate.package_files(self.root, {'files': [{'file': '../outside', 'sha256': 'bad'}]})

    def test_previous_dirty_fix_is_not_retested_when_its_contents_match(self):
        manifest = {'sourceCommit': 'baseline', 'sources': [
            {'file': 'hands.cpp', 'sha256': digest(self.root / 'hands.cpp')},
            {'file': 'camera.cpp', 'sha256': 'previous content hash'}]}
        with patch.object(iterate, 'changed_files', return_value={'hands.cpp'}):
            self.assertEqual(iterate.source_delta(self.root, manifest), {'camera.cpp'})

    def run_pipeline(self, selection, runner=None):
        base = self.root / 'base'
        base.mkdir()
        (base / 'Launch-BloodMoney-VR.cmd').write_bytes(b'launcher')
        (base / 'hands.ini').write_bytes(b'my tuning')
        manifest = {'sourceCommit': 'baseline', 'version': 'base', 'files': [
            {'file': n, 'sha256': digest(base / n)} for n in ['Launch-BloodMoney-VR.cmd', 'hands.ini']]}
        # PowerShell writes BOM JSON: same input form as real packages.
        (base / 'build-manifest.json').write_text(json.dumps(manifest), encoding='utf-8-sig')
        output = self.root / 'preview'
        def command(args, **kwargs):
            if args[0] == 'powershell':
                (output / 'build-manifest.json').write_text(json.dumps({'files': manifest['files']}), encoding='utf-8-sig')
            return Mock(returncode=0)
        with patch.object(iterate, 'ROOT', self.root), \
             patch.object(iterate.subprocess, 'run', side_effect=command), \
             patch.object(iterate, 'source_delta', return_value={'scope.hpp'}), \
             patch.object(iterate, 'catalogue', return_value=self.targets), \
             patch.object(iterate, 'iteration_selection', return_value=selection), \
             patch.object(iterate, 'toolchain_path', return_value=self.root), \
             patch.object(iterate, 'Runner', return_value=runner), contextlib.redirect_stdout(io.StringIO()):
            result = iterate.main(['--base', str(base), '--output', str(output)])
        return result, output

    def test_successful_preview_keeps_ini_and_records_base_provenance(self):
        result, output = self.run_pipeline((set(), set(), set()))
        self.assertEqual(result, 0)
        self.assertEqual((output / 'hands.ini').read_bytes(), b'my tuning')
        manifest = json.loads((output / 'build-manifest.json').read_text())
        self.assertEqual(len(manifest['files']), 2)
        self.assertEqual(manifest['iteration']['baseSourceCommit'], 'baseline')
        self.assertFalse((output / 'camera.log').exists())

    def test_failed_check_never_creates_runnable_preview(self):
        runner = Mock(stats={})
        runner.build.return_value = {'scope.x86': {'name': 'scope.x86', 'status': 'CACHED', 'seconds': 0}}
        runner.run_tests.return_value = {'scope.x86': {'name': 'scope.x86', 'status': 'FAIL', 'seconds': 0}}
        result, output = self.run_pipeline(({'scope.x86'}, {'scope.x86'}, set()), runner)
        self.assertEqual(result, 1)
        self.assertFalse(output.exists())


if __name__ == '__main__':
    unittest.main(verbosity=2)
