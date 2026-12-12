"""Extract installed original action cues; never modify game files."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile


def extract(header, archive, name):
    needle = name.encode('ascii') + b'\0'
    position = header.index(needle)
    end = position + len(needle)
    # Retail WHD keeps a name reference immediately before the audio descriptor.
    for at in range(end, min(end + 48, len(header) - 40)):
        if struct.unpack_from('<I', header, at - 4)[0] != position:
            continue
        # Sizes use different units: decoded PCM bytes, encoded bytes, samples.
        codec, rate, bits, decoded, size, channels, offset, sample_count, block, frames = struct.unpack_from('<10I', header, at)
        if codec != 0x11 or bits != 4 or channels != 1 or not 8000 <= rate <= 96000:
            continue
        if block != 1024 or frames != 2041 or offset + size > len(archive) or size % block:
            raise ValueError('Unsupported or truncated retail audio descriptor')
        if not size or decoded != sample_count * 2 or decoded > rate * 2 * 5 or sample_count > size // block * frames:
            raise ValueError('Invalid action cue length')
        fmt = struct.pack('<HHIIHHHH', codec, channels, rate, rate * block // frames, block, bits, 2, frames)
        def chunk(tag, payload):
            return tag + struct.pack('<I', len(payload)) + payload + b'\0' * (len(payload) % 2)
        body = b'WAVE' + chunk(b'fmt ', fmt) + chunk(b'fact', struct.pack('<I', decoded // 2)) + chunk(b'data', archive[offset:offset + size])
        return b'RIFF' + struct.pack('<I', len(body)) + body, sample_count
    raise ValueError('Unsupported WHD record: ' + name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True, help='Package reload-audio or interaction-audio directory')
    parser.add_argument('--ffmpeg', default=shutil.which('ffmpeg'))
    parser.add_argument('--stungun-only', action='store_true',
                        help='Extract the exact behind-attack electrical crackle to an interaction-audio directory')
    parser.add_argument('--melee-only', action='store_true', help='Extract native punch, weapon impact and blade impact')
    args = parser.parse_args()
    if args.melee_only and args.stungun_only:
        parser.error('Choose one audio family')
    if not args.ffmpeg:
        parser.error('ffmpeg is required to decode retail IMA ADPCM')
    source = args.game / 'Scenes/hideout/hideout_main'
    header = source.with_suffix('.WHD').read_bytes()
    archive = source.with_suffix('.WAV').read_bytes()
    records = {}
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='hitman-reload-') as folder:
        cues = [('stungun-crackle.wav', 'Machines/Electric_ShortCircut/Machine_El_ShortCircuit_010.wav')] if args.stungun_only else [
            ('magazine-insert.wav', 'Weapons/FireArms/Custom_Pistol/Clip_In.wav'),
            ('magazine-release.wav', 'Weapons/FireArms/Custom_Pistol/Clip_Out.wav'),
            ('cylinder-open.wav', 'Weapons/FireArms/Handgun_Snubnosed/Clip_Out.wav'),
            ('cylinder-close.wav', 'Weapons/FireArms/Handgun_Snubnosed/Clip_In.wav')]
        if args.melee_only:
            cues = [('hit-fist.wav', 'Character/Punch/Punch_Body2.wav'),
                    ('hit-weapon.wav', 'Character/Punch/Punch_Body_Weapon1.wav'),
                    ('hit-blade.wav', 'Weapons/Knives/Knife_Stab/Knife_Stab_002.wav')]
        for output, name in cues:
            packed = Path(folder) / 'source.wav'
            encoded, sample_count = extract(header, archive, name)
            packed.write_bytes(encoded)
            # Keep original timing and gain. Do not fabricate slide cuts from a
            # complete reload cue without first validating the audible boundaries.
            target = args.output / output
            subprocess.run([args.ffmpeg, '-v', 'error', '-y', '-i', str(packed),
                            '-af', f'atrim=end_sample={sample_count}', '-ar', '22050', '-c:a', 'pcm_s16le', str(target)], check=True)
            records[output] = {'source': name, 'sha256': hashlib.sha256(target.read_bytes()).hexdigest()}
    (args.output / ('melee-sources.json' if args.melee_only else 'sources.json')).write_text(json.dumps({'archive': str(source),
        'whd_sha256': hashlib.sha256(header).hexdigest(), 'wav_sha256': hashlib.sha256(archive).hexdigest(),
        'clips': records}, indent=2) + '\n', encoding='utf-8')
    print('Extracted', len(records), 'native action cue(s) to', args.output)


if __name__ == '__main__':
    main()
