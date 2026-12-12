import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
import zipfile


spec = importlib.util.spec_from_file_location('public_stage', Path(__file__).with_name('stage-public-release.py'))
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class PublicReleaseTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='VR-private-author-path-')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.payload = self.root / 'payload'
        self.payload.mkdir()
        self.installer = self.root / 'BloodMoneyVR-0.1.8.164-Setup.exe'
        self.installer.write_bytes(b'installer binary fixture')
        self.metadata = {'version': '0.1.8.164', 'sourceCommit': 'b' * 40,
                         'privatePath': str(self.root), 'files': []}
        self.save()
        for name in ('README-RU.txt', 'README-EN.txt'):
            (self.payload / name).write_text('Public user guide', encoding='utf-8')

    def save(self):
        (self.payload / 'payload-manifest.json').write_text(json.dumps(self.metadata), encoding='utf-8')

    def test_public_archive_excludes_private_files_and_source_manifest_extras(self):
        for name in ('build-report.json', 'hands.ini', 'camera.log', 'dump.dmp', 'screen.bmp'):
            (self.payload / name).write_text('private-marker-user@example.com ' + str(self.root))
        (self.root / 'build-report.json').write_text('private adjacent report')
        record, archive = module.stage(self.installer, self.payload, self.root / 'publish')
        with zipfile.ZipFile(archive) as reader:
            self.assertEqual(set(reader.namelist()), {'BloodMoneyVR-0.1.8.164-Setup.exe',
                'BloodMoneyVR-0.1.8.164-Setup.exe.sha256', 'README-EN.txt',
                'RELEASE-NOTES.md', 'release.json'})
            for name in reader.namelist():
                self.assertNotIn(b'private-marker', reader.read(name))
                self.assertNotIn(str(self.root).encode(), reader.read(name))
        self.assertEqual(record['installerSha256'], module.hashlib.sha256(self.installer.read_bytes()).hexdigest())
        self.assertFalse((self.root / 'publish' / 'build-report.json').exists())

    def test_existing_output_or_zip_is_not_overwritten(self):
        _, archive = module.stage(self.installer, self.payload, self.root / 'publish')
        original = archive.read_bytes()
        with self.assertRaisesRegex(ValueError, 'new public output'):
            module.stage(self.installer, self.payload, self.root / 'publish')
        with self.assertRaisesRegex(ValueError, 'ZIP already exists'):
            module.stage(self.installer, self.payload, self.root / 'different-public')
        self.assertEqual(archive.read_bytes(), original)

    def test_english_alpha_has_correct_channel_and_no_russian_guide(self):
        record, archive = module.stage(self.installer, self.payload, self.root / 'publish',
                                       channel='alpha', english_only=True)
        self.assertEqual(record['channel'], 'alpha')
        self.assertTrue(archive.name.endswith('-alpha.zip'))
        with zipfile.ZipFile(archive) as reader:
            self.assertIn('README-EN.txt', reader.namelist())
            self.assertNotIn('README-RU.txt', reader.namelist())
            self.assertIn(b'alpha', reader.read('RELEASE-NOTES.md'))

    def test_invalid_identity_does_not_create_output(self):
        self.metadata['sourceCommit'] = 'C:/private/path';self.save()
        with self.assertRaisesRegex(ValueError, 'source commit'):
            module.stage(self.installer, self.payload, self.root / 'publish')
        self.assertFalse((self.root / 'publish').exists())

    def test_installer_and_payload_version_must_match(self):
        self.metadata['version'] = '0.1.8.165';self.save()
        with self.assertRaisesRegex(ValueError, 'filename'):
            module.stage(self.installer, self.payload, self.root / 'publish')
        self.assertFalse((self.root / 'publish').exists())


if __name__ == '__main__':
    unittest.main(argv=[__file__])
