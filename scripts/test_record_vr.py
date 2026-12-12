"""Projection geometry and the native resampler used by the video recorder."""
import ctypes as C
import importlib.util
from pathlib import Path
import struct
import sys
import unittest
from unittest import mock
import shutil
import subprocess
import tempfile
import threading
import time
import wave
import os

spec = importlib.util.spec_from_file_location('record_vr', Path(__file__).with_name('record-vr.py'))
r = importlib.util.module_from_spec(spec)
spec.loader.exec_module(r)


class MappedFrames:
    """Real reserved section: only metadata and actual image pages commit."""
    def __init__(self, version=6, name=None):
        self.layout = r.IPC_LAYOUTS[version]
        self.kernel = k = C.WinDLL('kernel32', use_last_error=True)
        k.CreateFileMappingW.argtypes = [C.c_void_p, C.c_void_p, C.c_uint32, C.c_uint32, C.c_uint32, C.c_wchar_p]
        k.CreateFileMappingW.restype = C.c_void_p
        k.MapViewOfFile.argtypes = [C.c_void_p, C.c_uint32, C.c_uint32, C.c_uint32, C.c_size_t]
        k.MapViewOfFile.restype = C.c_void_p
        k.VirtualAlloc.argtypes = [C.c_void_p, C.c_size_t, C.c_uint32, C.c_uint32]
        k.VirtualAlloc.restype = C.c_void_p
        k.UnmapViewOfFile.argtypes = k.CloseHandle.argtypes = [C.c_void_p]
        self.handle = k.CreateFileMappingW(C.c_void_p(-1), None, 4 | 0x4000000,
                                          0, self.layout.map_size, name)  # SEC_RESERVE
        assert self.handle, C.WinError(C.get_last_error())
        self.address = k.MapViewOfFile(self.handle, 0xf001f, 0, 0, 0)
        assert self.address, C.WinError(C.get_last_error())
        self.commit(self.address, 128)
        for eye in (0, 1):
            self.commit(self.base(eye), 96)
        C.memmove(self.address, struct.pack('<4I', 0x42564D48, version, self.layout.map_size, os.getpid()), 16)

    def base(self, eye):
        return self.address + 128 + eye * self.layout.eye_size

    def commit(self, address, size):
        # Windows allocation pages are 4 KiB on the supported x86/x64 targets.
        begin, end = address & ~4095, (address + size + 4095) & ~4095
        assert self.kernel.VirtualAlloc(begin, end - begin, 0x1000, 4), C.WinError(C.get_last_error())

    def publish(self, eye, width, height, color, kind=1):
        base = self.base(eye)
        self.commit(base + 96, width * height * 4)
        C.c_uint32.from_address(base).value = 1
        C.memmove(base + 16, struct.pack('<4I', width, height, width * 4, 1000), 16)
        C.memmove(base + 76, struct.pack('<4fI', 1.25, .75, 1, 1, kind), 20)
        pixels = bytes(color) * width * height
        C.memmove(base + 96, pixels, len(pixels))
        C.c_uint32.from_address(base).value = 2
        return pixels

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.kernel.UnmapViewOfFile(self.address)
        self.kernel.CloseHandle(self.handle)


def circle_frame(kind=1):
    width, height = 800, 400
    pixels = bytearray(bytes((0, 0, 0, 255)) * width * height)
    # A circle in projection space is an ellipse in the raw non-square texture.
    for y in range(150, 251):
        dx = int(100 * max(0, 1 - ((y - 200) / 50) ** 2) ** .5)
        start = (y * width + 400 - dx) * 4
        pixels[start:start + (2 * dx + 1) * 4] = bytes((0, 0, 255, 255)) * (2 * dx + 1)
    return r.Frame(width, height, bytes(pixels), (1, 1, 1, 1), kind)


def red_bounds(pixels, width):
    points = [i for i in range(len(pixels) // 4) if pixels[4*i+2] > 200 and pixels[4*i] < 20]
    return max(i % width for i in points) - min(i % width for i in points) + 1, max(i // width for i in points) - min(i // width for i in points) + 1


class RecordingView(unittest.TestCase):
    def test_corrects_projection_aspect_and_preserves_menus(self):
        renderer = r.NaturalView(output=(640, 360))
        try:
            w, h = red_bounds(renderer.transform(circle_frame()), 640)
            self.assertLess(abs(w/h - 1), .04, 'projection-space circle must remain circular')
            for kind in (0, 2, 3, 4):
                menu = renderer.transform(circle_frame(kind))
                w, h = red_bounds(menu, 640)
                self.assertLess(abs(w/h - 2), .06, 'native UI/scope retain their original image aspect')
                self.assertEqual(menu[:640*20*4], bytes(640*20*4), 'previous scene pixels cannot persist in menu bars')
        finally:
            renderer.close()
            renderer.close()

    def test_optical_axis_and_fov_limits(self):
        f = r.Frame(1800, 1000, b'', (1.3, .8, 1.1, .9), 1)
        (x, y, w, h), dst = r.video_rect(f, 90)
        self.assertLess(abs((x+w/2)/1800 - 1.3/2.1), .001)
        self.assertLess(abs((y+h/2)/1000 - 1.1/2), .001)
        self.assertLessEqual(x+w, 1800)
        self.assertLessEqual(y+h, 1000)
        self.assertGreaterEqual(x, 0)
        self.assertGreaterEqual(y, 0)
        narrow = r.video_rect(f, 70)[0]
        self.assertLess(narrow[2], w)
        self.assertLess(narrow[3], h)
        invalid = f._replace(fov=(float('nan'), 1, 1, 1))
        self.assertEqual(r.video_rect(invalid)[0], (0, 0, 1800, 1000))

    def test_snapshot_carries_same_frame_projection_metadata(self):
        with MappedFrames() as mapped:
            pixels = mapped.publish(0, 8, 4, (4, 5, 6, 255))
            frame = r.snapshot(mapped.address, 0)
            self.assertEqual(frame.fov, (1.25, .75, 1, 1))
            self.assertEqual(frame.kind, 1)
            self.assertEqual(frame.pixels, pixels)
            C.c_uint32.from_address(mapped.base(0)).value = 3
            self.assertIsNone(r.snapshot(mapped.address, 0))

    def test_high_resolution_both_eyes_and_smaller_following_frame(self):
        with MappedFrames() as mapped:
            self.assertEqual(mapped.layout.map_size, 134218112)
            for eye, width, height in ((0, 2560, 1440), (1, 3840, 2160), (0, 1280, 720)):
                pixels = mapped.publish(eye, width, height, (4 + eye, 5, 6, 255), kind=2)
                frame = r.snapshot(mapped.address, eye)
                self.assertEqual((frame.width, frame.height), (width, height))
                self.assertEqual(frame.pixels, pixels)
                self.assertEqual(frame.kind, 2)
            # Invalid dimensions are rejected before touching uncommitted pages.
            C.memmove(mapped.base(1) + 16, struct.pack('<4I', 8193, 8192, 8193 * 4, 1), 16)
            self.assertIsNone(r.snapshot(mapped.address, 1))

    def test_legacy_offsets_and_incompatible_headers(self):
        for version in (3, 4, 5):
            with MappedFrames(version) as mapped:
                pixels = mapped.publish(1, 640, 480, (7, 8, 9, 255))
                address, layout = r.map_frames(mapped.kernel, mapped.handle, os.getpid())
                try:
                    self.assertEqual(r.snapshot(address, 1, layout).pixels, pixels)
                finally:
                    mapped.kernel.UnmapViewOfFile(address)
                self.assertEqual(r.ipc_layout(mapped.address, os.getpid()).eye_size,
                                 268435584 if version == 5 else 8294528)
                with self.assertRaisesRegex(RuntimeError, 'Unsupported VR IPC'):
                    r.ipc_layout(mapped.address, os.getpid() + 1)
        with MappedFrames() as mapped:
            for offset, value in ((4, 8), (8, 128), (0, 0)):
                original = C.c_uint32.from_address(mapped.address + offset).value
                C.c_uint32.from_address(mapped.address + offset).value = value
                with self.assertRaisesRegex(RuntimeError, 'Unsupported VR IPC'):
                    r.ipc_layout(mapped.address)
                C.c_uint32.from_address(mapped.address + offset).value = original

    def test_gpu_metadata_never_reads_cpu_pixels(self):
        with MappedFrames(7) as mapped:
            base = mapped.base(0)
            C.memmove(base, struct.pack('<4I', 2, 1, 1, 0), 16)
            C.memmove(base + 16, struct.pack('<4I', 3840, 2160, 3840 * 4, 1000), 16)
            # Only the metadata page is committed. Any attempted pixel copy
            # would fault; the reader must reject the GPU marker first.
            self.assertIsNone(r.snapshot(mapped.address, 0))
            pixels = mapped.publish(0, 32, 16, (12, 34, 56, 255))
            C.c_uint32.from_address(base + 4).value = 0
            C.c_uint32.from_address(base + 8).value = 2
            self.assertEqual(r.snapshot(mapped.address, 0).pixels, pixels)

    def test_torn_metadata_rejected_before_reserved_pixels_are_read(self):
        with MappedFrames() as mapped:
            mapped.publish(1, 640, 480, (7, 8, 9, 255))
            base = mapped.base(1)
            original = C.string_at
            pixel_reads = []

            def racing_read(address, size):
                if address == base + 16:
                    # A writer started midway through metadata copying. The
                    # mixed dimensions fit the ABI, but exceed committed pages.
                    C.c_uint32.from_address(base).value = 3
                    return struct.pack('<4I', 3840, 2160, 3840 * 4, 1000)
                if address == base + 96:
                    pixel_reads.append(size)
                    raise AssertionError('Reader touched reserved pixel pages')
                return original(address, size)

            with mock.patch.object(r.C, 'string_at', side_effect=racing_read):
                self.assertIsNone(r.snapshot(mapped.address, 1))
            self.assertEqual(pixel_reads, [])

    def test_transport_epoch_rejects_reused_sequence_before_pixel_read(self):
        with MappedFrames(7) as mapped:
            mapped.publish(0, 32, 16, (7, 8, 9, 255))
            base = mapped.base(0)
            original = C.string_at
            def racing_read(address, size):
                if address == base + 16:
                    C.c_uint32.from_address(base + 4).value = 1
                    C.c_uint32.from_address(base + 8).value = 2
                    return struct.pack('<4I', 3840, 2160, 3840 * 4, 1000)
                if address == base + 96:
                    raise AssertionError('GPU metadata accessed reserved CPU pixels')
                return original(address, size)
            with mock.patch.object(r.C, 'string_at', side_effect=racing_read):
                self.assertIsNone(r.snapshot(mapped.address, 0))

    def test_truncated_named_section_rejected_despite_supported_header(self):
        with MappedFrames() as mapped:
            kernel = mapped.kernel
            name = f'Local\\BloodMoneyVR-TruncatedRecorderTest-{os.getpid()}'
            handle = kernel.CreateFileMappingW(C.c_void_p(-1), None, 4, 0, 4096, name)
            self.assertTrue(handle)
            writable = kernel.MapViewOfFile(handle, 0xf001f, 0, 0, 4096)
            self.assertTrue(writable)
            try:
                C.memmove(writable, struct.pack('<4I', 0x42564D48, 6, r.MAP_SIZE, os.getpid()), 16)
                with self.assertRaises(OSError):
                    r.map_frames(kernel, handle, os.getpid())
            finally:
                kernel.UnmapViewOfFile(writable)
                kernel.CloseHandle(handle)



class FixtureAudio(threading.Thread):
    fail_finish = False
    def __init__(self, path, device):
        super().__init__(daemon=True)
        self.path, self.error, self.started, self.device_name = path, None, 0, 'synthetic stereo'
        self.ready, self.stop_event = threading.Event(), threading.Event()

    def run(self):
        self.started = time.monotonic()
        with wave.open(str(self.path), 'wb') as wav:
            wav.setparams((2, 2, 48000, 0, 'NONE', 'not compressed'))
            wav.writeframes(struct.pack('<hh', 1200, -1200) * 48000)
        self.ready.set()
        self.stop_event.wait()

    def finish(self):
        self.stop_event.set()
        self.join(2)
        if self.fail_finish:
            raise RuntimeError('synthetic audio device disconnected')


class RecordingShortcuts(unittest.TestCase):
    def test_registers_shift_without_repeat_and_releases_both_shortcuts(self):
        with mock.patch.object(r.C, 'WinDLL') as library:
            user = library.return_value
            with r.RecordingHotkeys():
                self.assertEqual(user.RegisterHotKey.call_args_list,
                                 [mock.call(None, 1, 0x4004, 0x79), mock.call(None, 2, 0x4004, 0x7a)])
            self.assertEqual(user.UnregisterHotKey.call_args_list, [mock.call(None, 1), mock.call(None, 2)])

    def test_releases_start_shortcut_if_stop_registration_fails(self):
        with mock.patch.object(r.C, 'WinDLL') as library:
            user = library.return_value
            user.RegisterHotKey.side_effect = [True, False]
            with self.assertRaisesRegex(RuntimeError, r'Shift\+F11'):
                with r.RecordingHotkeys():
                    self.fail('cannot arm a recorder that has no stop shortcut')
            user.UnregisterHotKey.assert_called_once_with(None, 1)

    def test_shift_works_without_messages_and_holding_f10_does_not_restart(self):
        with mock.patch.object(r.C, 'WinDLL') as library:
            user = library.return_value
            user.PeekMessageW.return_value = False
            pressed = {0x10, 0x79}
            user.GetAsyncKeyState.side_effect = lambda vk: 0x8000 if vk in pressed else 0
            with r.RecordingHotkeys() as hotkeys:
                self.assertEqual(list(hotkeys.events()), [1])
                self.assertEqual(list(hotkeys.events()), [])
                pressed.add(0x7a)
                self.assertEqual(list(hotkeys.events()), [2])
                pressed.remove(0x10)
                self.assertEqual(list(hotkeys.events()), [])

    def test_uses_current_game_headset_output_and_honors_explicit_device(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            status = folder / 'logs' / 'camera-status.json'
            status.parent.mkdir()
            status.write_text('{"pid": 42, "updatedTick": 2000, '
                              '"audioState": "routed", "audioDevice": "Headset"}')
            kernel = mock.Mock()
            kernel.GetTickCount.return_value = 3000
            self.assertEqual(r.capture_device(folder, kernel, 42, ''), 'Headset')
            self.assertEqual(r.capture_device(folder, kernel, 42, 'Speakers'), 'Speakers')
            self.assertEqual(r.capture_device(folder, kernel, 43, ''), '')
            kernel.GetTickCount.return_value = 9000
            self.assertEqual(r.capture_device(folder, kernel, 42, ''), '')

    def test_host_recording_ignores_old_session_and_never_claims_cpu_transport(self):
        pid = os.getpid()
        kernel = r.open_kernel()
        feed = r.HostRecording(kernel, pid, 1, 30, full_resolution=True)
        try:
            _, session, eye, fps, tick, full = struct.unpack('<6I', C.string_at(feed.address + 16, 24))
            self.assertEqual((session, eye, fps, full), (feed.session, 1, 30, feed.session))
            old = session ^ 1
            reply = (2, old, pid, tick, 0, 0, 0, 0, 0, 0, 0, 0)
            C.memmove(feed.address + 64, struct.pack('<8I4f', *reply), 48)
            self.assertFalse(feed.ready())
            pixels = bytes((10, 20, 40, 255)) * 8
            C.memmove(feed.address + 128, pixels, len(pixels))
            reply = (4, session, pid, tick, 4, 2, 16, 1, 1.25, .75, 1, 1)
            C.memmove(feed.address + 64, struct.pack('<8I4f', *reply), 48)
            self.assertTrue(feed.ready())
            self.assertEqual(feed.read(), r.Frame(4, 2, pixels, (1.25, .75, 1, 1), 1))
            self.assertIsNone(feed.read())
            kernel.OpenEventW.argtypes = [C.c_uint32, C.c_int, C.c_wchar_p]
            kernel.OpenEventW.restype = C.c_void_p
            self.assertFalse(kernel.OpenEventW(0x00100000, False, f'Local\\BloodMoneyVR-CPURecorder-{pid}'))
        finally:
            feed.close()


class EncoderSelection(unittest.TestCase):
    @mock.patch.object(r.subprocess, 'run')
    def test_auto_uses_nvenc_when_the_real_probe_succeeds(self, run):
        run.return_value = subprocess.CompletedProcess([], 0, stderr=b'')
        self.assertIs(r.choose_encoder('ffmpeg', 'auto', (3840, 2160), 60), r.NVENC_ARGS)
        self.assertIn('color=size=3840x2160:rate=60', run.call_args.args[0])

    @mock.patch.object(r.subprocess, 'run')
    def test_auto_falls_back_when_an_old_ffmpeg_cannot_start_nvenc(self, run):
        run.return_value = subprocess.CompletedProcess([], 1, stderr=b'Unsupported preset')
        self.assertIs(r.choose_encoder('ffmpeg', 'auto', (1920, 1080), 60), r.CPU_ARGS)
        with self.assertRaisesRegex(RuntimeError, 'Unsupported preset'):
            r.choose_encoder('ffmpeg', 'nvenc', (1920, 1080), 60)


@unittest.skipUnless(shutil.which('ffmpeg'), 'FFmpeg needed for real file validation')
class RecordingCompletion(unittest.TestCase):
    def clip(self, folder, read=None, stop=lambda: False, seconds=.2, audio=FixtureAudio):
        output = Path(folder) / 'gameplay.mp4'
        frame = r.Frame(64, 36, bytes((20, 40, 80, 255)) * 64 * 36, (1, 1, 1, 1), 1)
        count, warnings = r.record_clip(shutil.which('ffmpeg'), output, frame, 10, seconds,
                                      read or (lambda: frame), stop, audio_factory=audio)
        self.assertGreater(count, 0)
        result = subprocess.run([shutil.which('ffmpeg'), '-hide_banner', '-i', str(output),
            '-map', '0:v:0', '-map', '0:a:0', '-f', 'null', '-'], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors='replace'))
        self.assertRegex(result.stderr.decode(errors='replace'), r'Video:.*1920x1080',
                         'the saved gameplay stream must be Full HD, not silently reduced to 720p')
        self.assertFalse(list(Path(folder).glob('*-parts-*')), 'completed recordings leave no split video/audio')
        return output, warnings

    def test_immediate_stop_still_produces_one_playable_av_file(self):
        with tempfile.TemporaryDirectory() as folder:
            self.clip(folder, stop=lambda: True)

    def test_capture_exception_saves_frames_and_audio_instead_of_skipping_mux(self):
        def fail():
            raise RuntimeError('synthetic source disconnected')
        with tempfile.TemporaryDirectory() as folder:
            _, warnings = self.clip(folder, read=fail, seconds=0)
            self.assertTrue(any('source disconnected' in w for w in warnings))

    def test_audio_finish_error_keeps_existing_samples_and_video(self):
        class FailingAudio(FixtureAudio):
            fail_finish = True
        with tempfile.TemporaryDirectory() as folder:
            _, warnings = self.clip(folder, audio=FailingAudio)
            self.assertTrue(any('device disconnected' in w for w in warnings))

    def test_resolution_change_continues_in_natural_mode(self):
        frame = r.Frame(64, 36, bytes((20, 40, 80, 255)) * 64 * 36, (1, 1, 1, 1), 1)
        changed = r.Frame(128, 72, frame.pixels * 4, (1, 1, 1, 1), 1)
        with tempfile.TemporaryDirectory() as folder:
            renderer = r.NaturalView()
            try:
                output = Path(folder) / 'resize.mp4'
                count, warnings = r.record_clip(shutil.which('ffmpeg'), output, frame, 10, .3,
                    lambda: changed, lambda: False, renderer, no_audio=True)
                self.assertGreaterEqual(count, 3)
                self.assertFalse(warnings)
                check = subprocess.run([shutil.which('ffmpeg'), '-v', 'error', '-i', str(output),
                    '-map', '0:v:0', '-f', 'null', '-'], capture_output=True)
                self.assertEqual(check.returncode, 0, check.stderr)
            finally:
                renderer.close()

    def test_loading_stall_preserves_timeline_and_records_the_next_mission(self):
        initial = r.Frame(64, 36, bytes((20, 40, 80, 255)) * 64 * 36, (1, 1, 1, 1), 1)
        following = initial._replace(pixels=bytes((200, 20, 20, 255)) * 64 * 36)
        reads = 0
        def load():
            nonlocal reads
            reads += 1
            if reads == 1:
                time.sleep(2.3)  # Old recorder silently finalized after two seconds.
            return following
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / 'two-missions.mp4'
            began = time.monotonic()
            _, warnings = r.record_clip(shutil.which('ffmpeg'), output, initial, 10, 3.1,
                load, lambda: False, audio_factory=FixtureAudio)
            elapsed = time.monotonic() - began
            decoded = subprocess.run([shutil.which('ffmpeg'), '-v', 'error', '-i', str(output),
                '-vf', 'fps=10,scale=1:1', '-pix_fmt', 'rgb24', '-f', 'rawvideo', 'pipe:1'], capture_output=True)
            self.assertEqual(decoded.returncode, 0, decoded.stderr)
            self.assertGreater(len(decoded.stdout) // 3 / 10, 2.8,
                               'loading time must not disappear and shift all later audio')
            self.assertLess(len(decoded.stdout) // 3 / 10, elapsed + .3)
            self.assertGreater(decoded.stdout[-1], decoded.stdout[-3] + 100,
                               'the new mission after the stall must be present')
            self.assertFalse(warnings)

    def test_cli_survives_vr_shutdown_and_missing_frames_until_game_exit(self):
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            ready, go = (folder / name for name in ('ready', 'go'))
            output = folder / 'session.mp4'
            source = subprocess.Popen([sys.executable, str(Path(__file__).resolve()),
                '--producer', str(ready), str(go)], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            recorder = None
            try:
                deadline = time.monotonic() + 10
                while not ready.exists() and source.poll() is None and time.monotonic() < deadline:
                    time.sleep(.02)
                self.assertTrue(ready.exists(), 'synthetic VR producer did not start')
                recorder = subprocess.Popen([sys.executable, str(Path(r.__file__).resolve()), '--pid', str(source.pid),
                    '--eye', 'right', '--no-audio', '--view', 'raw', '--fps', '10', '--output', str(output)],
                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                # Release the fixture only once the real recorder has its first frame.
                lines = []
                started = threading.Event()
                def read_output():
                    for line in recorder.stdout:
                        lines.append(line)
                        if 'Recording ->' in line:
                            started.set()
                reader = threading.Thread(target=read_output, daemon=True)
                reader.start()
                self.assertTrue(started.wait(10), ''.join(lines))
                go.touch()
                source.wait(timeout=10)
                self.assertEqual(source.returncode, 0, source.stderr.read().decode(errors='replace'))
                self.assertEqual(recorder.wait(timeout=30), 0)
                reader.join(2)
                self.assertIn('Saved:', ''.join(lines))
                info = subprocess.run([shutil.which('ffmpeg'), '-hide_banner', '-i', str(output),
                    '-map', '0:v:0', '-f', 'null', '-'], capture_output=True)
                self.assertEqual(info.returncode, 0, info.stderr)
                self.assertRegex(info.stderr.decode(errors='replace'), r'Video:.*1920x1080')
                decoded = subprocess.run([shutil.which('ffmpeg'), '-v', 'error', '-i', str(output),
                    '-vf', 'fps=10,scale=1:1', '-pix_fmt', 'rgb24', '-f', 'rawvideo', 'pipe:1'], capture_output=True)
                self.assertEqual(decoded.returncode, 0, decoded.stderr)
                self.assertGreater(len(decoded.stdout) // 3 / 10, 2.3)
                self.assertGreater(decoded.stdout[-1], decoded.stdout[-3] + 100,
                                   'must resume after host shutdown and a resolution change')
            finally:
                for process in (source, recorder):
                    if process is not None:
                        if process.poll() is None:
                            process.kill()
                        process.wait(timeout=10)
                        if process.stderr:
                            process.stderr.close()
                        if process.stdout:
                            process.stdout.close()

    def test_existing_recording_is_never_overwritten(self):
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / 'existing.mp4'
            output.write_bytes(b'existing recording')
            with self.assertRaisesRegex(RuntimeError, 'already exists'):
                r.record_clip(shutil.which('ffmpeg'), output, None, 30, 1, None, None)
            self.assertEqual(output.read_bytes(), b'existing recording')

def producer_fixture(ready, go):
    """A real IPC mapping/process; never launches or writes to the game."""
    with MappedFrames(name=f'Local\\BloodMoneyVR-{os.getpid()}') as mapped:
        address, base = mapped.address, mapped.base(1)
        # The actual CLI consumes right-eye v5 offsets and resizes large frames.
        mapped.publish(1, 2560, 1440, (20, 40, 80, 255))
        Path(ready).touch()
        deadline = time.monotonic() + 15
        while not Path(go).exists():
            assert time.monotonic() < deadline
            time.sleep(.02)
        # Host shutdown is not game exit. Hold it through several recorder polls.
        C.c_uint32.from_address(address+20).value = 1
        time.sleep(.8)
        C.c_uint32.from_address(base).value = 1  # No complete frame during a load.
        time.sleep(.8)
        C.c_uint32.from_address(address+20).value = 0
        mapped.publish(1, 3840, 2160, (200, 20, 20, 255))
        time.sleep(1)


if __name__ == '__main__' and len(sys.argv) > 1 and sys.argv[1] == '--producer':
    producer_fixture(*sys.argv[2:])
elif __name__ == '__main__':
    unittest.main(argv=[sys.argv[0]])
