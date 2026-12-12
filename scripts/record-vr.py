"""Read one VRIPC v3-v7 eye; request CPU frames while recording to FFmpeg."""
import argparse
import csv
import ctypes as C
from ctypes import wintypes
from datetime import datetime
from functools import lru_cache
import json
from pathlib import Path
import msvcrt
import math
import os
from typing import NamedTuple
import secrets
import shutil
import struct
import subprocess
import tempfile
import threading
import time
import wave
import winsound

MAX_WIDTH = MAX_HEIGHT = 4096
MAX_IMAGE = MAX_WIDTH * MAX_HEIGHT * 4
EYE_SIZE = 67108992  # src/vr_ipc.hpp: alignas(64) EyeFrame, v6
MAP_SIZE = 128 + 2 * EYE_SIZE
RECORDING_SIZE = (1920, 1080)
RECORDING_SIZES = {'1080p': RECORDING_SIZE, '2160p': (3840, 2160)}
ENCODER_FLAGS = subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.BELOW_NORMAL_PRIORITY_CLASS
NVENC_ARGS = ['-c:v', 'h264_nvenc', '-preset', 'p3', '-rc', 'vbr', '-cq', '20',
              '-b:v', '0', '-rc-lookahead', '0', '-bf', '0', '-pix_fmt', 'bgra']
CPU_ARGS = ['-c:v', 'libx264', '-preset', 'superfast', '-crf', '20', '-bf', '0', '-threads', '3',
            '-pix_fmt', 'yuv420p']
HOST_RECORDING_SIZE = 128 + MAX_IMAGE
HOST_RECORDING_HEADER = (0x524d4248, 1, HOST_RECORDING_SIZE)


class IpcLayout(NamedTuple):
    width: int
    height: int
    eye_size: int

    @property
    def map_size(self):
        return 128 + 2 * self.eye_size


IPC_LAYOUTS = {3: IpcLayout(1920, 1080, 8294528),
               4: IpcLayout(1920, 1080, 8294528),
               5: IpcLayout(8192, 8192, 268435584),
               6: IpcLayout(MAX_WIDTH, MAX_HEIGHT, EYE_SIZE),
               7: IpcLayout(MAX_WIDTH, MAX_HEIGHT, EYE_SIZE)}


def ipc_layout(address, expected_pid=None):
    """Validate the immutable wire header before using version-specific offsets."""
    magic, version, size, pid = struct.unpack('<4I', C.string_at(address, 16))
    layout = IPC_LAYOUTS.get(version)
    if (magic != 0x42564D48 or layout is None or size != layout.map_size or
            (expected_pid is not None and pid != expected_pid)):
        raise RuntimeError('Unsupported VR IPC layout; check src/vr_ipc.hpp.')
    return layout


def map_frames(kernel, handle, expected_pid):
    """Require the physical section to fit its declared, supported ABI."""
    header = kernel.MapViewOfFile(handle, 4, 0, 0, 16)
    if not header:
        raise C.WinError(C.get_last_error())
    try:
        layout = ipc_layout(header, expected_pid)
    finally:
        kernel.UnmapViewOfFile(header)
    address = kernel.MapViewOfFile(handle, 4, 0, 0, layout.map_size)
    if not address:
        raise C.WinError(C.get_last_error())
    try:
        # Do not use offsets from a header that changed during remapping.
        if ipc_layout(address, expected_pid) != layout:
            raise RuntimeError('VR IPC layout changed while mapping its frames.')
    except BaseException:
        kernel.UnmapViewOfFile(address)
        raise
    return address, layout


class Frame(NamedTuple):
    width: int
    height: int
    pixels: bytes
    fov: tuple
    kind: int


def video_rect(frame, horizontal_fov=90, output=RECORDING_SIZE):
    """Crop in projection tangent space, not in texture pixel aspect space."""
    width, height = frame.width, frame.height
    ow, oh = output
    source = (0, 0, width, height)
    if frame.kind == 1 and len(frame.fov) == 4 and all(
            math.isfinite(v) and .01 < v <= 10 for v in frame.fov):
        left, right, up, down = frame.fov
        aspect = ow / oh
        tangent = min(math.tan(math.radians(horizontal_fov) / 2),
                      left, right, up * aspect, down * aspect)
        x0 = round(width * (left - tangent) / (left + right))
        x1 = round(width * (left + tangent) / (left + right))
        y0 = round(height * (up - tangent / aspect) / (up + down))
        y1 = round(height * (up + tangent / aspect) / (up + down))
        source = (x0, y0, max(1, x1 - x0), max(1, y1 - y0))
        return source, (0, 0, ow, oh)
    # Native menus and fullscreen scopes already have ordinary image geometry.
    scale = min(ow / width, oh / height)
    dw, dh = round(width * scale), round(height * scale)
    return source, ((ow - dw) // 2, (oh - dh) // 2, dw, dh)


class BitmapInfo(C.Structure):
    _fields_ = [('size', C.c_uint32), ('width', C.c_int32), ('height', C.c_int32),
                ('planes', C.c_uint16), ('bits', C.c_uint16),
                ('compression', C.c_uint32), ('image_bytes', C.c_uint32),
                ('xppm', C.c_int32), ('yppm', C.c_int32),
                ('used', C.c_uint32), ('important', C.c_uint32)]

    @classmethod
    def bgra(cls, width, height):
        return cls(C.sizeof(cls), width, -height, 1, 32, 0, width * height * 4, 0, 0, 0, 0)


class NaturalView:
    """Native Windows resampling, without adding a Python imaging dependency."""
    def __init__(self, horizontal_fov=90, output=RECORDING_SIZE, projection=True):
        self.horizontal_fov, self.output = horizontal_fov, output
        self.projection = projection
        self.dc = self.bitmap = self.previous = None
        self.bits = C.c_void_p()
        self.gdi = g = C.WinDLL('gdi32', use_last_error=True)
        g.CreateCompatibleDC.argtypes = [C.c_void_p]
        g.CreateCompatibleDC.restype = C.c_void_p
        g.CreateDIBSection.argtypes = [C.c_void_p, C.POINTER(BitmapInfo), C.c_uint,
                                      C.POINTER(C.c_void_p), C.c_void_p, C.c_uint32]
        g.CreateDIBSection.restype = C.c_void_p
        g.SelectObject.argtypes = [C.c_void_p, C.c_void_p]
        g.SelectObject.restype = C.c_void_p
        g.DeleteObject.argtypes = g.DeleteDC.argtypes = [C.c_void_p]
        g.SetStretchBltMode.argtypes = [C.c_void_p, C.c_int]
        g.PatBlt.argtypes = [C.c_void_p] + [C.c_int] * 4 + [C.c_uint32]
        g.StretchDIBits.argtypes = ([C.c_void_p] + [C.c_int] * 8 +
                                    [C.c_void_p, C.POINTER(BitmapInfo), C.c_uint, C.c_uint32])
        self.dc = g.CreateCompatibleDC(None)
        if self.dc:
            info = BitmapInfo.bgra(*output)
            self.bitmap = g.CreateDIBSection(self.dc, C.byref(info), 0, C.byref(self.bits), None, 0)
        if not self.dc or not self.bitmap or not self.bits.value:
            self.close()
            raise RuntimeError('Cannot allocate the recording projection buffer.')
        self.previous = g.SelectObject(self.dc, self.bitmap)
        # HALFTONE can exceed a 60 Hz frame budget when downscaling a 4K eye.
        g.SetStretchBltMode(self.dc, 3)  # COLORONCOLOR

    def transform(self, frame):
        source, destination = video_rect(frame if self.projection else frame._replace(kind=0),
                                         self.horizontal_fov, self.output)
        info = BitmapInfo.bgra(frame.width, frame.height)
        ow, oh = self.output
        self.gdi.PatBlt(self.dc, 0, 0, ow, oh, 0x42)  # BLACKNESS clears letterboxing.
        result = self.gdi.StretchDIBits(self.dc, *destination, *source,
            C.cast(C.c_char_p(frame.pixels), C.c_void_p), C.byref(info), 0, 0xCC0020)
        if result in (0, -1):
            raise RuntimeError('Cannot resample the recording frame.')
        self.gdi.GdiFlush()
        return C.string_at(self.bits, ow * oh * 4)

    def close(self):
        if self.dc and self.previous:
            self.gdi.SelectObject(self.dc, self.previous)
        if self.bitmap:
            self.gdi.DeleteObject(self.bitmap)
        if self.dc:
            self.gdi.DeleteDC(self.dc)
        self.dc = self.bitmap = self.previous = None


def audio_modules():
    try:
        import soundcard
        import numpy
        return soundcard, numpy
    except ImportError as error:
        raise RuntimeError('For system audio install: python -m pip install SoundCard') from error


class SystemAudio(threading.Thread):
    """WASAPI loopback of the selected output; never records a microphone."""
    def __init__(self, path, device):
        super().__init__(daemon=True)
        self.path, self.device = path, device
        self.ready, self.stop_event = threading.Event(), threading.Event()
        self.error, self.started, self.device_name = None, 0, ''

    def run(self):
        ole = C.OleDLL('ole32')
        initialized = False
        try:
            ole.CoInitializeEx(None, 0)
            initialized = True
            sc, np = audio_modules()
            speaker = sc.get_speaker(self.device) if self.device else sc.default_speaker()
            if speaker is None:
                raise RuntimeError('No audio output device found.')
            self.device_name = speaker.name
            loopback = sc.get_microphone(speaker.id, include_loopback=True)
            with wave.open(str(self.path), 'wb') as wav:
                wav.setparams((2, 2, 48000, 0, 'NONE', 'not compressed'))
                with loopback.recorder(samplerate=48000, channels=2, blocksize=960) as recorder:
                    self.started = time.monotonic()
                    self.ready.set()
                    while not self.stop_event.is_set():
                        samples = recorder.record(numframes=4800)
                        wav.writeframesraw((np.clip(samples, -1, 1) * 32767).astype('<i2').tobytes())
        except Exception as error:
            self.error = str(error)
        finally:
            self.ready.set()
            if initialized:
                ole.CoUninitialize()

    def finish(self):
        self.stop_event.set()
        self.join(timeout=5)
        if self.is_alive() or self.error:
            raise RuntimeError(f'Audio capture failed: {self.error or "device did not stop"}; files: {self.path.parent}')


def snapshot(address, eye, layout=None, cursor=None):
    layout = layout or ipc_layout(address)
    if eye not in (0, 1):
        raise ValueError('Eye must be left (0) or right (1).')
    base = address + 128 + eye * layout.eye_size
    for _ in range(3):
        sequence = C.c_uint32.from_address(base).value
        if not sequence:
            if cursor is not None:
                cursor[0] = None
            continue
        if sequence & 1:
            continue
        gpu_aware = C.c_uint32.from_address(address + 4).value == 7
        epoch = C.c_uint32.from_address(base + 8).value
        if gpu_aware and C.c_uint32.from_address(base + 4).value != 0:
            if cursor is not None:
                cursor[0] = None
            return None
        width, height, stride, tick = struct.unpack('<4I', C.string_at(base + 16, 16))
        identity = (sequence, epoch, width, height, tick)
        if cursor is not None and cursor[0] == identity:
            return None
        if not (0 < width <= layout.width and 0 < height <= layout.height and stride == width * 4):
            return None
        fov = struct.unpack('<4f', C.string_at(base + 76, 16))
        kind = C.c_uint32.from_address(base + 92).value
        # Torn metadata can describe a width/height combination larger than
        # any committed image. Reject it before touching reserved pixel pages.
        if (sequence != C.c_uint32.from_address(base).value or
                (gpu_aware and (C.c_uint32.from_address(base + 4).value != 0 or
                                C.c_uint32.from_address(base + 8).value != epoch))):
            continue
        pixels = C.string_at(base + 96, stride * height)
        if (sequence == C.c_uint32.from_address(base).value and
                (not gpu_aware or (C.c_uint32.from_address(base + 4).value == 0 and
                                  C.c_uint32.from_address(base + 8).value == epoch))):
            if cursor is not None:
                cursor[0] = identity
            return Frame(width, height, pixels, fov, kind)
    return None


def choose_encoder(ffmpeg, preference, size, fps):
    if preference != 'cpu':
        width, height = size
        try:
            probe = subprocess.run([
                ffmpeg, '-hide_banner', '-loglevel', 'error', '-f', 'lavfi',
                '-i', f'color=size={width}x{height}:rate={fps}', '-frames:v', '1',
                *NVENC_ARGS, '-f', 'null', '-'
            ], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=8,
                creationflags=subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS)
            if probe.returncode == 0:
                return NVENC_ARGS
            failure = probe.stderr.decode(errors='replace').strip().splitlines()
            detail = failure[0] if failure else f'FFmpeg exited with {probe.returncode}'
        except subprocess.TimeoutExpired:
            detail = 'the encoder probe timed out'
        if preference == 'nvenc':
            raise RuntimeError(f'NVIDIA NVENC unavailable: {detail}')
        print(f'NVIDIA NVENC unavailable ({detail}). Using limited CPU encoding.', flush=True)
    return CPU_ARGS


@lru_cache(maxsize=4)
def frame_timing_option(ffmpeg):
    help_text = subprocess.run([ffmpeg, '-hide_banner', '-h', 'full'],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=8,
                               creationflags=subprocess.CREATE_NO_WINDOW).stdout
    return '-fps_mode' if b'-fps_mode' in help_text else '-vsync'


def record_clip(ffmpeg, output, frame, fps, seconds, read_frame, stop_requested,
                normalizer=None, audio_device='', no_audio=False, audio_factory=SystemAudio,
                capture_finished=None, video_size=RECORDING_SIZE, encoder=CPU_ARGS):
    """Always finish captured frames, including after a device/pipe failure."""
    output = Path(output).resolve()
    if output.exists():
        raise RuntimeError(f'Output already exists: {output}. Choose another filename.')
    output.parent.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix=output.stem + '-parts-', dir=output.parent))
    video, completed = work / 'video.mkv', work / 'completed.mp4'
    audio = process = None
    frames, source_frames = 0, 0
    warnings = []
    published = False
    width, height = normalizer.output if normalizer else frame[:2]
    video_width, video_height = video_size
    filters = 'setsar=1'
    if (width, height) != video_size:
        filters = (f'scale={video_width}:{video_height}:force_original_aspect_ratio=decrease,'
                   f'pad={video_width}:{video_height}:(ow-iw)/2:(oh-ih)/2,{filters}')
    log_path = output.with_suffix('.ffmpeg.log')
    with log_path.open('wb') as log:
        try:
            if not no_audio:
                audio = audio_factory(work / 'audio.wav', audio_device)
                audio.start()
                if not audio.ready.wait(timeout=10) or audio.error:
                    raise RuntimeError(f'Cannot start system audio: {audio.error or "timeout"}. Try -ListAudioDevices or select -AudioDevice.')
            process = subprocess.Popen([
                ffmpeg, '-hide_banner', '-loglevel', 'warning', '-n',
                '-use_wallclock_as_timestamps', '1',
                '-f', 'rawvideo', '-pixel_format', 'bgra', '-video_size', f'{width}x{height}',
                '-framerate', str(fps), '-i', 'pipe:0', '-an',
                frame_timing_option(ffmpeg), 'vfr', '-filter_threads', '1', '-vf', filters, *encoder, str(video)
            ], stdin=subprocess.PIPE, stderr=log, creationflags=ENCODER_FLAGS)
            print(f'Recording -> {output}\nVideo: {video_width}x{video_height}, {fps} FPS, {encoder[1]} '
                  f'(eye feed {frame.width}x{frame.height}, variable timing). '
                  f'Audio: {audio.device_name if audio else "disabled"}',
                  flush=True)
            failure = None
            try:
                # A VFR stream can hold the last image through a loading gap.
                # Sending duplicate raw images here would repeatedly saturate the
                # same pipe and encoder that caused us to fall behind.
                pixels = normalizer.transform(frame) if normalizer else frame.pixels
                started = last_write = time.monotonic()
                process.stdin.write(pixels)
                frames = source_frames = 1
                interval = 1 / fps
                next_sample = started + interval
                while True:
                    time.sleep(max(0, next_sample - time.monotonic()))
                    now = time.monotonic()
                    if stop_requested() or (seconds and now - started >= seconds):
                        if now - last_write > 2 * interval:
                            # Extend a final loading freeze to the requested stop.
                            process.stdin.write(pixels)
                            frames += 1
                        break
                    if audio and audio.error:
                        raise RuntimeError(f'Audio capture stopped: {audio.error}')
                    current = read_frame()
                    sample_until = next_sample + min(.006, .4 * interval)
                    while current is None and time.monotonic() < sample_until:
                        time.sleep(.001)
                        current = read_frame()
                    if current:
                        if not normalizer and current[:2] != (width, height):
                            warnings.append('Raw eye resolution changed; saved the clip up to that point. Use natural view for continuous recording.')
                            break
                        pixels = normalizer.transform(current) if normalizer else current.pixels
                        last_write = time.monotonic()
                        process.stdin.write(pixels)
                        frames += 1
                        source_frames += 1
                    next_sample += interval
                    now = time.monotonic()
                    if now > next_sample + interval:
                        next_sample += math.floor((now-next_sample)/interval) * interval
            except KeyboardInterrupt:
                pass
            except Exception as error:
                failure = error
            finally:
                if capture_finished:
                    capture_finished()
                if audio:
                    audio.stop_event.set()
                try:
                    process.stdin.close()
                except OSError as error:
                    failure = failure or error
                try:
                    process.wait(timeout=30)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                    failure = failure or RuntimeError('Video encoder did not finish in time')
            if not frames:
                raise RuntimeError(f'No video frames were encoded. See {log_path}') from failure
            if failure or process.returncode:
                warnings.append(f'Recording interrupted: {failure or "video encoder error"}. Preserved the playable part.')
            if audio:
                try:
                    audio.finish()
                except RuntimeError as error:
                    warnings.append(str(error))
                if audio.is_alive():
                    raise RuntimeError(f'Audio device did not release its file; captured parts preserved: {work}')
            command = [ffmpeg, '-hide_banner', '-loglevel', 'warning', '-n', '-i', str(video)]
            have_audio = False
            if audio and audio.path.exists():
                try:
                    with wave.open(str(audio.path), 'rb') as wav:
                        have_audio = wav.getnframes() > 0
                except (wave.Error, EOFError, OSError) as error:
                    warnings.append(f'Cannot read captured audio: {error}')
            if have_audio:
                command += ['-ss', str(max(0, started - audio.started)), '-i', str(audio.path),
                            '-map', '0:v:0', '-map', '1:a:0', '-c:a', 'aac', '-b:a', '192k',
                            '-af', 'apad', '-shortest']
            else:
                command += ['-map', '0:v:0', '-an']
                if audio:
                    warnings.append('Audio device supplied no samples; saved video without audio.')
            command += ['-c:v', 'copy', '-movflags', '+faststart', str(completed)]
            print('Saving gameplay MP4...', flush=True)
            result = subprocess.run(command, stderr=log, creationflags=ENCODER_FLAGS)
            log.write(f'\nRecorder: {encoder[1]}, {video_width}x{video_height} at {fps} FPS; '
                      f'{source_frames}/{frames} fresh source frames.\n'.encode('ascii'))
            if result.returncode:
                raise RuntimeError(f'Cannot finish gameplay MP4. See {log_path}; captured parts preserved: {work}')
            # Windows rename is atomic and refuses an existing destination.
            os.rename(completed, output)
            published = True
        finally:
            if audio:
                audio.stop_event.set()
                audio.join(timeout=5)
            if process and process.poll() is None:
                process.terminate()
                process.wait(timeout=10)
            # Remove only our known temporary files, after success or if nothing
            # was ever captured. Never remove recoverable data after an error.
            if published or not frames:
                for part in (video, completed, work / 'audio.wav'):
                    if part.exists() and not (audio and audio.is_alive()):
                        part.unlink()
                if not any(work.iterdir()):
                    work.rmdir()
    for warning in warnings:
        print(f'Warning: {warning}', flush=True)
    print(f'Saved: {output}\nFresh source frames: {source_frames}/{frames}.', flush=True)
    return frames, warnings


def open_kernel():
    kernel = C.WinDLL('kernel32', use_last_error=True)
    kernel.OpenFileMappingW.argtypes = [C.c_uint32, C.c_int, C.c_wchar_p]
    kernel.OpenFileMappingW.restype = C.c_void_p
    kernel.MapViewOfFile.argtypes = [C.c_void_p, C.c_uint32, C.c_uint32, C.c_uint32, C.c_size_t]
    kernel.MapViewOfFile.restype = C.c_void_p
    kernel.UnmapViewOfFile.argtypes = [C.c_void_p]
    kernel.CloseHandle.argtypes = [C.c_void_p]
    kernel.CreateEventW.argtypes = [C.c_void_p, C.c_int, C.c_int, C.c_wchar_p]
    kernel.CreateEventW.restype = C.c_void_p
    kernel.CreateFileMappingW.argtypes = [
        C.c_void_p, C.c_void_p, C.c_uint32, C.c_uint32, C.c_uint32, C.c_wchar_p]
    kernel.CreateFileMappingW.restype = C.c_void_p
    kernel.OpenProcess.argtypes = [C.c_uint32, C.c_int, C.c_uint32]
    kernel.OpenProcess.restype = C.c_void_p
    kernel.WaitForSingleObject.argtypes = [C.c_void_p, C.c_uint32]
    kernel.WaitForSingleObject.restype = C.c_uint32
    kernel.GetTickCount.restype = C.c_uint32
    return kernel


def find_game_pid():
    result = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq HitmanBloodMoney.exe', '/FO', 'CSV', '/NH'],
                            capture_output=True, text=True, errors='replace',
                            creationflags=subprocess.CREATE_NO_WINDOW)
    games = [int(row[1]) for row in csv.reader(result.stdout.splitlines())
             if len(row) > 1 and row[0].casefold() == 'hitmanbloodmoney.exe' and row[1].isdigit()]
    if len(games) != 1:
        raise RuntimeError('Start one copy of Blood Money VR, or specify -GamePid.')
    return games[0]


def capture_device(folder, kernel, pid, explicit):
    if explicit:
        return explicit
    for status in (folder / 'logs' / 'camera-status.json', folder / 'camera-status.json'):
        try:
            info = json.loads(status.read_text(encoding='utf-8-sig'))
            age = (kernel.GetTickCount() - info.get('updatedTick', 0)) & 0xffffffff
        except (OSError, ValueError, TypeError, AttributeError):
            continue
        if info.get('pid') == pid and age <= 5000:
            if info.get('audioState') == 'routed' or (
                    info.get('audioState') == 'pending_audio' and info.get('audioApplied')):
                return info.get('audioDevice') or ''
            break
    return ''


def recorder_signal(kind, device):
    tones = {'start': (900, 1200), 'stop': (1200, 900), 'error': (350, 350)}[kind]
    try:
        sc, np = audio_modules()
        ole = C.OleDLL('ole32')
        ole.CoInitializeEx(None, 0)
        try:
            speaker = sc.get_speaker(device) if device else sc.default_speaker()
            segments = []
            t = np.arange(3840) / 48000
            envelope = np.minimum(1, np.minimum(t / .008, (.08 - t) / .008))
            for hz in tones:
                segments.extend((.14 * np.sin(2 * np.pi * hz * t) * envelope, np.zeros(1440)))
            samples = np.concatenate(segments)
            # SoundCard queues the last block. Keep the stream alive so the
            # endpoint can finish the cue before loopback begins.
            with speaker.player(samplerate=48000, channels=2, blocksize=960) as player:
                started = time.monotonic()
                player.play(samples)
                time.sleep(max(.05, len(samples) / 48000 - (time.monotonic() - started) + .05))
        finally:
            ole.CoUninitialize()
        return
    except Exception:
        # The optional signal must never prevent starting or saving a clip.
        pass
    try:
        for hz in tones:
            winsound.Beep(hz, 80)
    except RuntimeError:
        pass


def console_stop():
    return msvcrt.kbhit() and msvcrt.getwch() in ('\r', 'q', 'Q')


class HostRecording:
    """Request one eye from a capable compositor without switching VR transport."""
    def __init__(self, kernel, pid, eye, fps, full_resolution=False):
        self.kernel, self.eye, self.fps = kernel, eye, fps
        self.full_resolution = full_resolution
        self.session = secrets.randbits(32) or 1
        self.handle = self.address = None
        self.last_heartbeat, self.last_header = 0, None
        self.requested = self.supported = False
        self.owner = kernel.CreateEventW(None, True, False, f'Local\\BloodMoneyVR-RecordingOwner-{pid}')
        if not self.owner:
            raise C.WinError(C.get_last_error())
        if C.get_last_error() == 183:  # ERROR_ALREADY_EXISTS
            kernel.CloseHandle(self.owner)
            self.owner = None
            raise RuntimeError('Another recorder is already using this game.')
        try:
            self.handle = kernel.CreateFileMappingW(C.c_void_p(-1), None, 4, 0, HOST_RECORDING_SIZE,
                                                    f'Local\\BloodMoneyVR-Recording-{pid}')
            if not self.handle:
                raise C.WinError(C.get_last_error())
            existing = C.get_last_error() == 183
            self.address = kernel.MapViewOfFile(self.handle, 6, 0, 0, HOST_RECORDING_SIZE)
            if not self.address:
                raise C.WinError(C.get_last_error())
            header = (*HOST_RECORDING_HEADER, pid)
            if existing:
                if struct.unpack('<4I', C.string_at(self.address, 16)) != header:
                    raise RuntimeError('Incompatible host recording mapping.')
            else:
                C.memmove(self.address, struct.pack('<4I', *header), 16)
            self.requested = True
            self.refresh()
        except BaseException:
            self.close()
            raise

    def _request(self, tick):
        sequence = C.c_uint32.from_address(self.address + 16)
        before = (sequence.value + 1) | 1
        sequence.value = before
        request = struct.pack('<5I', self.session, self.eye, self.fps, tick,
                              self.session if self.full_resolution else 0)
        C.memmove(self.address + 20, request, len(request))
        sequence.value = before + 1

    def refresh(self):
        now = time.monotonic()
        if now - self.last_heartbeat >= .25:
            self._request(self.kernel.GetTickCount() or 1)
            self.last_heartbeat = now

    def _response(self):
        sequence = C.c_uint32.from_address(self.address + 64)
        before = sequence.value
        if not before or before & 1:
            return
        reply = struct.unpack('<8I4f', C.string_at(self.address + 64, 48))
        if before == sequence.value == reply[0] and reply[1] == self.session and reply[2]:
            return reply

    def ready(self):
        if not self.supported:
            self.supported = self._response() is not None
        return self.supported

    def read(self):
        reply = self._response()
        if not reply or reply == self.last_header:
            return None
        sequence, _, _, tick, width, height, stride, kind, *fov = reply
        age = (self.kernel.GetTickCount() - tick) & 0xffffffff
        if not 0 < width <= MAX_WIDTH or not 0 < height <= MAX_HEIGHT or stride != width * 4 or age > 2000:
            return None
        pixels = C.string_at(self.address + 128, stride * height)
        if C.c_uint32.from_address(self.address + 64).value != sequence:
            return None
        self.last_header = reply
        return Frame(width, height, pixels, tuple(fov), kind)

    def close(self):
        if self.address:
            if self.requested:
                self._request(0)
            self.kernel.UnmapViewOfFile(self.address)
            self.address = None
        if self.handle:
            self.kernel.CloseHandle(self.handle)
            self.handle = None
        if self.owner:
            self.kernel.CloseHandle(self.owner)
            self.owner = None


def record_session(ffmpeg, args, kernel, folder, pid, audio_device, stop, about_to_record=None):
    handle = kernel.OpenFileMappingW(4, False, f'Local\\BloodMoneyVR-{pid}')
    if not handle:
        raise RuntimeError('VR frames unavailable. Start the VR mod and headset output first.')
    address = None
    normalizer = None
    game = None
    recording = None
    lease = None

    def release_recording():
        nonlocal lease
        if recording:
            recording.close()
        if lease:
            kernel.CloseHandle(lease)
            lease = None

    try:
        address, layout = map_frames(kernel, handle, pid)
        game = kernel.OpenProcess(0x00100000, False, pid)  # SYNCHRONIZE only
        if not game:
            raise C.WinError(C.get_last_error())
        eye = 0 if args.eye == 'left' else 1
        recording = HostRecording(kernel, pid, eye, args.fps, args.resolution == '2160p')
        def stop_requested():
            # IPC shutdown stops headset output, not the recording session.
            # Menus, loading screens and an F9 host restart are recoverable.
            result = kernel.WaitForSingleObject(game, 0)
            if result == 0xffffffff:
                raise C.WinError(C.get_last_error())
            return result == 0 or stop()

        cpu_frame = [None]

        def read_frame():
            nonlocal lease
            recording.refresh()
            if lease and recording.ready():
                kernel.CloseHandle(lease)
                lease = None
                print('VR host recording channel ready.', flush=True)
            return snapshot(address, eye, layout, cpu_frame) or recording.read()

        print('Waiting for VR frames.', flush=True)
        frame = None
        deadline = time.monotonic() + 30
        host_deadline = time.monotonic() + 1.25
        while frame is None:
            if stop_requested():
                print('Recording cancelled.')
                return
            now = time.monotonic()
            if now >= host_deadline and not lease and not recording.ready():
                lease = kernel.CreateEventW(None, True, False, f'Local\\BloodMoneyVR-CPURecorder-{pid}')
                if not lease:
                    raise C.WinError(C.get_last_error())
                print('Waiting for a legacy CPU frame source.', flush=True)
            if lease or recording.ready():
                frame = read_frame()
            else:
                recording.refresh()
            if now > deadline:
                raise RuntimeError('No eye frames within 30 seconds. Enable headset output.')
            time.sleep(.01)
        # Both views keep one encoder size across mission/menu resolution changes.
        normalizer = NaturalView(args.horizontal_fov, output=RECORDING_SIZES[args.resolution],
                                 projection=args.view == 'natural')
        output = args.output or folder / 'recordings' / (
            datetime.now().strftime('BloodMoney-%Y%m%d-%H%M%S-%f-') + f'{pid}-{args.eye}-{args.view}.mp4')
        if about_to_record:
            about_to_record()
        record_clip(ffmpeg, output, frame, args.fps, args.seconds,
                    read_frame, stop_requested, normalizer, audio_device, args.no_audio,
                    capture_finished=release_recording, video_size=RECORDING_SIZES[args.resolution],
                    encoder=args.encoder_args)
    finally:
        release_recording()
        if normalizer:
            normalizer.close()
        if address:
            kernel.UnmapViewOfFile(address)
        kernel.CloseHandle(handle)
        if game:
            kernel.CloseHandle(game)


class RecordingHotkeys:
    """Own the two system-wide shortcuts on the recorder's main thread."""
    keys = {1: 0x79, 2: 0x7a}  # F10, F11
    message_id = 0x0312  # WM_HOTKEY

    def __init__(self):
        self.user = C.WinDLL('user32', use_last_error=True)
        self.user.RegisterHotKey.argtypes = [wintypes.HWND, C.c_int, C.c_uint, C.c_uint]
        self.user.UnregisterHotKey.argtypes = [wintypes.HWND, C.c_int]
        self.user.PeekMessageW.argtypes = [C.POINTER(wintypes.MSG), wintypes.HWND, C.c_uint, C.c_uint, C.c_uint]
        self.user.GetAsyncKeyState.argtypes = [C.c_int]
        self.user.GetAsyncKeyState.restype = C.c_short
        self.registered = []
        self.held = set()
        self.last = {}

    def __enter__(self):
        for action, key in self.keys.items():
            if not self.user.RegisterHotKey(None, action, 0x4004, key):  # SHIFT | NOREPEAT
                error = C.WinError(C.get_last_error())
                self.__exit__()
                raise RuntimeError(f'Cannot register Shift+F{action + 9}: {error}') from error
            self.registered.append(action)
        return self

    def __exit__(self, *_):
        for action in self.registered:
            self.user.UnregisterHotKey(None, action)
        self.registered.clear()

    def events(self):
        message = wintypes.MSG()
        pending = []
        while self.user.PeekMessageW(C.byref(message), None, self.message_id, self.message_id, 1):
            if message.wParam in self.keys:
                pending.append(message.wParam)
        # Exclusive fullscreen can consume the shortcut message. Check just
        # these chords as well, and count held keys only once.
        def down(vk):
            return self.user.GetAsyncKeyState(vk) & 0x8000

        shift_only = down(0x10) and not any(down(vk) for vk in (0x11, 0x12, 0x5b, 0x5c))
        held = {action for action, key in self.keys.items() if down(key)}
        if shift_only:
            pending.extend(sorted(held - self.held))
        self.held = held
        now = time.monotonic()
        for action in pending:
            if action not in self.last or now - self.last[action] >= .15:
                self.last[action] = now
                yield action


def run_hotkeys(ffmpeg, args, kernel, folder):
    stop = threading.Event()
    worker = None

    def capture():
        device = args.audio_device
        try:
            pid = args.pid or find_game_pid()
            device = capture_device(folder, kernel, pid, device)
            record_session(ffmpeg, args, kernel, folder, pid, device, stop.is_set,
                           about_to_record=lambda: recorder_signal('start', device))
        except (OSError, RuntimeError) as error:
            print(f'Recording failed: {error}', flush=True)
            recorder_signal('error', device)
        else:
            recorder_signal('stop', device)
        print('Ready for Shift+F10.', flush=True)

    with RecordingHotkeys() as hotkeys:
        print('Shift+F10: record. Shift+F11: stop and save. Q / Ctrl+C: exit recorder.', flush=True)
        try:
            while not console_stop():
                for action in hotkeys.events():
                    active = worker is not None and worker.is_alive()
                    if action == 1 and not active:
                        stop.clear()
                        worker = threading.Thread(target=capture)
                        worker.start()
                    elif action == 2 and active and not stop.is_set():
                        print('Shift+F11 received. Finishing the recording.', flush=True)
                        stop.set()
                time.sleep(.02)
        except KeyboardInterrupt:
            pass
        finally:
            stop.set()
            if worker:
                worker.join()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid', type=int)
    parser.add_argument('--hotkeys', action='store_true')
    parser.add_argument('--eye', choices=('left', 'right'), default='left')
    parser.add_argument('--fps', type=int, choices=range(1, 61), default=60)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--resolution', choices=RECORDING_SIZES, default='1080p')
    parser.add_argument('--encoder', choices=('auto', 'cpu', 'nvenc'))
    parser.add_argument('--ffmpeg', type=Path)
    parser.add_argument('--view', choices=('natural', 'raw'), default='natural')
    parser.add_argument('--horizontal-fov', type=float, default=90)
    parser.add_argument('--seconds', type=float, default=0)
    parser.add_argument('--audio-device', default='')
    parser.add_argument('--list-audio-devices', action='store_true')
    parser.add_argument('--no-audio', action='store_true')
    args = parser.parse_args()
    if not 50 <= args.horizontal_fov <= 120:
        parser.error('--horizontal-fov must be between 50 and 120 degrees')
    if args.list_audio_devices:
        sc, _ = audio_modules()
        for device in sc.all_speakers():
            print(device.name)
        return
    if not args.pid and not args.hotkeys:
        parser.error('--pid is required for immediate recording')
    folder = Path(__file__).resolve().parent
    if folder.name == 'scripts':
        folder = folder.parent
    local = Path(os.environ.get('LOCALAPPDATA', folder)) / 'BloodMoneyVR-Tools' / 'ffmpeg.exe'
    ffmpeg = str(args.ffmpeg) if args.ffmpeg else str(local) if local.is_file() else shutil.which('ffmpeg')
    if not ffmpeg:
        raise RuntimeError('Install FFmpeg and add it to PATH.')
    preference = args.encoder or ('auto' if args.resolution == '2160p' else 'cpu')
    args.encoder_args = choose_encoder(ffmpeg, preference, RECORDING_SIZES[args.resolution], args.fps)
    if args.hotkeys or not args.no_audio:
        # SoundCard initializes COM during import. Import on main before
        # starting session threads, which initialize their own COM apartment.
        try:
            audio_modules()
        except RuntimeError:
            if not args.no_audio:
                raise
    kernel = open_kernel()
    if args.hotkeys:
        run_hotkeys(ffmpeg, args, kernel, folder)
    else:
        print('Enter / Q / Ctrl+C stops recording.', flush=True)
        device = capture_device(folder, kernel, args.pid, args.audio_device)
        record_session(ffmpeg, args, kernel, folder, args.pid, device, console_stop)


if __name__ == '__main__':
    try:
        main()
    except (OSError, RuntimeError) as error:
        print(f'Recording failed: {error}')
        raise SystemExit(1)
