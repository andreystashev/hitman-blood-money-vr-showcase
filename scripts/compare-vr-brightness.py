"""Read-only, same-view brightness comparison before the VR compositor."""
import argparse
import ctypes as C
from datetime import datetime
import importlib.util
import json
import math
from pathlib import Path
import struct
import time

spec = importlib.util.spec_from_file_location('record_vr', Path(__file__).with_name('record-vr.py'))
record = importlib.util.module_from_spec(spec)
spec.loader.exec_module(record)
LINEAR = tuple(v / 255 / 12.92 if v / 255 <= .04045 else ((v / 255 + .055) / 1.055) ** 2.4 for v in range(256))


def statistics(frame):
    # Upper middle world region: exclude the HUD and most held-weapon pixels.
    x0, x1 = int(frame.width * .2), max(1, int(frame.width * .8))
    y0, y1 = int(frame.height * .15), max(1, int(frame.height * .45))
    total = linear = clipped = count = 0
    for y in range(y0, y1, 4):
        for x in range(x0, x1, 4):
            i = (y * frame.width + x) * 4
            b, g, r = frame.pixels[i:i+3]
            total += .2126*r + .7152*g + .0722*b
            linear += .2126*LINEAR[r] + .7152*LINEAR[g] + .0722*LINEAR[b]
            clipped += min(r, g, b) >= 250
            count += 1
    return dict(roi=[x0, y0, x1, y1], samples=count,
                mean_rgb_luma=round(total/count, 4),
                mean_linear_luminance=round(linear/count, 6),
                white_clipped_percent=round(100*clipped/count, 4))


def pose_difference(a, b):
    qa, qb = a[:4], b[:4]
    na, nb = math.sqrt(sum(v*v for v in qa)), math.sqrt(sum(v*v for v in qb))
    angle = math.degrees(2*math.acos(min(1, abs(sum(x*y for x, y in zip(qa, qb))/(na*nb))))) if na and nb else 180
    distance = math.sqrt(sum((x-y)**2 for x, y in zip(a[4:], b[4:])))
    return dict(head_rotation_degrees=round(angle, 3), head_translation_meters=round(distance, 4),
                same_view=angle <= 2 and distance <= .03)


def save_bmp(path, frame):
    size = len(frame.pixels)
    with path.open('xb') as file:
        file.write(struct.pack('<2sIHHI', b'BM', 54+size, 0, 0, 54))
        file.write(struct.pack('<IiiHHIIiiII', 40, frame.width, -frame.height, 1, 32, 0, size, 0, 0, 0, 0))
        file.write(frame.pixels)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid', type=int, required=True)
    parser.add_argument('--label', choices=('empty', 'pistol', 'syringe'))
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    kernel = C.WinDLL('kernel32', use_last_error=True)
    kernel.OpenFileMappingW.argtypes = [C.c_uint32, C.c_int, C.c_wchar_p]
    kernel.OpenFileMappingW.restype = C.c_void_p
    kernel.MapViewOfFile.argtypes = [C.c_void_p, C.c_uint32, C.c_uint32, C.c_uint32, C.c_size_t]
    kernel.MapViewOfFile.restype = C.c_void_p
    kernel.UnmapViewOfFile.argtypes = kernel.CloseHandle.argtypes = [C.c_void_p]
    kernel.GetTickCount.restype = C.c_uint32
    handle = kernel.OpenFileMappingW(4, False, 'Local\\BloodMoneyVR-'+str(args.pid))
    if not handle:
        raise RuntimeError('Start the VR game and headset output first.')
    address = None
    try:
        address, layout = record.map_frames(kernel, handle, args.pid)
        folder = Path(__file__).resolve().parent
        project = folder.parent if folder.name == 'scripts' else folder
        output = args.output or project/'reports-vr'/datetime.now().strftime('brightness-%Y%m%d-%H%M%S')
        output.mkdir(parents=True, exist_ok=False)
        print('Keep the same position, head direction, lighting and post-processing settings.')
        print('No game files, settings or memory will be changed. Screenshots contain the full left eye.')
        results = []
        for label in ([args.label] if args.label else ['empty', 'pistol', 'syringe']):
            if not args.label:
                input('Equip '+label+' (empty = no held item), keep the view steady, then press Enter here: ')
            print('Return to the game now and hold your head steady; capture in 5 seconds.')
            time.sleep(5)
            deadline = time.monotonic()+10
            while True:
                base = address+128
                sequence = C.c_uint32.from_address(base).value
                frame = record.snapshot(address, 0, layout)
                meta = C.string_at(base+16, 80)
                if frame and sequence == C.c_uint32.from_address(base).value and frame.kind == 1:
                    tick = struct.unpack_from('<I', meta, 12)[0]
                    if ((kernel.GetTickCount()-tick) & 0xffffffff) < 250:
                        break
                if time.monotonic() > deadline:
                    raise RuntimeError('No fresh gameplay frame: resume a mission and enable headset output. Partial results are preserved.')
                time.sleep(.02)
            pose = list(struct.unpack_from('<7f', meta, 32))
            row = dict(label=label, frame_id=struct.unpack_from('<Q', meta, 16)[0],
                       width=frame.width, height=frame.height, fov=list(frame.fov), pose=pose, **statistics(frame))
            if results:
                row.update(pose_difference(results[0]['pose'], pose))
                row['same_projection'] = max(abs(a-b) for a, b in zip(results[0]['fov'], frame.fov)) < .0001
                row['same_view'] = row['same_view'] and row['same_projection']
                initial = results[0]['mean_linear_luminance']
                row['brightness_ratio_to_empty'] = round(row['mean_linear_luminance']/initial, 4) if initial else None
            save_bmp(output/(label+'.bmp'), frame)
            results.append(row)
            (output/'comparison.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
            print(label, 'luma=', row['mean_rgb_luma'], 'white clipped %=', row['white_clipped_percent'], 'same view=', row.get('same_view', True))
        print('Saved:', output)
        print('Head movement, scene animation or the weapon entering the sampled region can affect this comparison.')
    finally:
        if address:
            kernel.UnmapViewOfFile(address)
        kernel.CloseHandle(handle)


if __name__ == '__main__':
    try:
        main()
    except (RuntimeError, OSError, KeyboardInterrupt) as error:
        print('Brightness capture:', error)
        raise SystemExit(1)
