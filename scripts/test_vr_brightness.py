"""Synthetic checks for brightness measurement and viewpoint validation."""
import importlib.util
from pathlib import Path
import struct
import sys
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('brightness', Path(__file__).with_name('compare-vr-brightness.py'))
b = importlib.util.module_from_spec(spec)
spec.loader.exec_module(b)

class Brightness(unittest.TestCase):
    def frame(self, value):
        return b.record.Frame(64, 48, bytes((value,value,value,255))*64*48, (1,1,1,1), 1)

    def test_exposure_and_clipping(self):
        dark, light, white = [b.statistics(self.frame(v)) for v in (64,128,255)]
        self.assertAlmostEqual(light['mean_rgb_luma'], 128)
        self.assertGreater(light['mean_linear_luminance'], 3*dark['mean_linear_luminance'])
        self.assertEqual(white['white_clipped_percent'], 100)
        self.assertEqual(light['white_clipped_percent'], 0)

    def test_viewpoint_rejects_movement(self):
        pose = [0,0,0,1,0,0,0]
        self.assertTrue(b.pose_difference(pose, [0,0,0,-1,0,0,0])['same_view'])
        self.assertFalse(b.pose_difference(pose, [0,0,0,1,.1,0,0])['same_view'])
        self.assertFalse(b.pose_difference(pose, [0,.1,0,.995,0,0,0])['same_view'])

    def test_bmp_keeps_pixels_and_orientation(self):
        frame = self.frame(128)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)/'frame.bmp'
            b.save_bmp(path, frame)
            data = path.read_bytes()
            self.assertEqual(data[:2], b'BM')
            self.assertEqual(struct.unpack_from('<ii', data, 18), (64,-48))
            self.assertEqual(data[54:], frame.pixels)
            with self.assertRaises(FileExistsError):
                b.save_bmp(path, frame)

if __name__ == '__main__':
    unittest.main(argv=[sys.argv[0]])
