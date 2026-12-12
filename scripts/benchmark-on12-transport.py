"""Compare x86 D3D9On12 -> x64 native D3D11 GPU/CPU transport without a headset.

Build first: python scripts/vr-dev.py test --test "render.on12*"
This is an isolated experiment. It does not install a renderer, launch a game,
change VRIPC or enable GPU transport in the shipped VR hosts.
"""
import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import platform
import statistics
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parent.parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--producer', type=Path, default=ROOT / '.cache-vr/bin/render.on12-transport-gpu.x86/render.on12-transport-gpu.x86.exe')
    parser.add_argument('--consumer', type=Path, default=ROOT / '.cache-vr/bin/render.on12-consumer.x64/render.on12-consumer.x64.exe')
    parser.add_argument('--frames', type=int, default=120)
    parser.add_argument('--rounds', type=int, default=3)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    if not (2 <= args.frames <= 1000 and 1 <= args.rounds <= 10):
        parser.error('Frames must be 2..1000; rounds must be 1..10.')
    for path in (args.producer, args.consumer):
        if not path.is_file():
            parser.error(f'Build the probe first; missing {path}')
    output = args.output or ROOT / 'reports-vr' / datetime.now().strftime('on12-transport-%Y%m%d-%H%M%S-%f.json')
    if output.exists():
        parser.error(f'Output already exists: {output}')
    runs = []
    for width, height in ((96, 64), (2560, 1600), (3840, 2160)):
        for round_index in range(args.rounds):
            # Reverse order each round to reduce a fixed warmup/order bias.
            for mode in (('gpu', 'cpu') if round_index % 2 == 0 else ('cpu', 'gpu')):
                start = time.monotonic()
                process = subprocess.run([str(args.producer.resolve()), str(args.consumer.resolve()), str(width), str(height), str(args.frames), mode],
                                         capture_output=True, text=True, timeout=60)
                if process.returncode:
                    raise RuntimeError(f'{mode} {width}x{height} failed ({process.returncode}): {process.stderr.strip()}')
                records = [json.loads(line) for line in process.stdout.splitlines() if line.startswith('{')]
                if len(records) != 1:
                    raise RuntimeError('Probe did not return one structured result: ' + process.stdout)
                result = records[0]
                expected = {'producerBits': 32, 'consumerBits': 64, 'width': width, 'height': height, 'frames': args.frames,
                            'mode': mode, 'pixels': 'PASS', 'managed': 'PASS', 'adapterLuidMatched': True,
                            'cpuTransportPixelBytesPerFrame': width * height * 4 if mode == 'cpu' else 0}
                if any(result.get(key) != value for key, value in expected.items()) or result.get('validatedFullImages', 0) < 2:
                    raise RuntimeError('Probe result failed validation: ' + repr(result))
                result.update(round=round_index, wallSeconds=time.monotonic() - start)
                runs.append(result)
                print(f'{width}x{height} {mode}: producer={result["producerSubmitMeanMs"]:.3f} ms, '
                      f'consumer={result["consumerSubmitMeanMs"]:.3f} ms, full images verified={result["validatedFullImages"]}', flush=True)
    summary = []
    for width, height in ((96, 64), (2560, 1600), (3840, 2160)):
        row = {'width': width, 'height': height}
        for mode in ('gpu', 'cpu'):
            selected = [r for r in runs if (r['width'], r['height'], r['mode']) == (width, height, mode)]
            row[mode] = {field: statistics.median(r[field] for r in selected)
                         for field in ('producerSubmitMeanMs', 'consumerSubmitMeanMs')}
        summary.append(row)
    def sha(path):
        return hashlib.sha256(path.read_bytes()).hexdigest()
    evidence = {'utc': datetime.now(timezone.utc).isoformat(), 'windows': platform.platform(),
                'producerSha256': sha(args.producer), 'consumerSha256': sha(args.consumer),
                'sourceBackendForBothModes': 'D3D9On12', 'validationReadbackExcludedFromSubmitTimers': True,
                'orchestrationAndAcknowledgementWaitsExcludedFromSubmitTimers': True,
                'serializedSingleBufferProbe': True, 'gameFpsMeasured': False, 'headsetTested': False,
                'runs': runs, 'medians': summary}
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open('x', encoding='utf-8') as stream:
        json.dump(evidence, stream, indent=2)
        stream.write('\n')
    print('Evidence:', output.resolve())


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print('On12 experiment failed:', error, file=sys.stderr)
        sys.exit(1)
