#!/usr/bin/env python3
"""Check the finished file in an empty folder: signature, size, unpacking, sound and picture. Opens no window."""

import argparse
from hashlib import sha256
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
MIX = '1616a8e90fd5cc556a277e646bbdc347f91d540c2dd91733a142b86d0e1eb64b'
CUES = '750ccabf6d39dcb91dfca073508ac0b26e6644da40d03e8a1dd4dc589e5c7c5c'
TIMELINE = '216d1542f02b695477148c7fecf27994ea385279ba8a03f5bf241a4e43638d5d'
MOTION = 'b188b474f0b519581872fe8706b2ed81249f6dcdc0b80a6bd77fb073f6fb797a'
DENSE = '9ff28b9daceb669dbc912489b15579794eccf4db2a66e89e93aaa4d65c2f205c'
# On the development GPU, repeated runs of the reference executable produced
# exactly two BGRA variants at these instants. Particle history differs between sampling rates.
# No pixels are masked. Accept only whole-frame signatures actually observed.
MOTION_VARIANTS = {
    10725: (
        '207fbf0d52188f8388bb688dfa171ebdf085d1d3ccd3e7cb088290de5999e4fa',
        '5fe9542f4cdef12e722821b597959781b1e3d3b83fb2085364989ff175f9d573',
    ),
}
VARIANTS = {
    10725: (
        'f45d59e23bad86447495561a102afcd5791e497215411df62f63f30c98fe3895',
        '718c57f34ef88f36e455d3093fdba0cbc920478200f105c44b33b0d14bee4002',
    ),
    10760: (
        'c02964fc7d548ec424138bbf6a5018f21d71827cf09dc6533521f6db4b42eb19',
        '78c67fd0ff19592b3ba595575c9078ee6d64dd97c8d724e6f3a595f41fe24a2f',
    ),
}

TIMES = [500, 1600, 3530, 4500, 7500, 9500, 11100, 13300, 17000, 21120, 23950]
SIZE = 640 * 360 * 4


def frames(exe, ticks):
    cmd = [str(Path(exe).resolve()), '--frames', *map(str, ticks)]
    with tempfile.TemporaryDirectory() as tmp, subprocess.Popen(cmd, cwd=tmp, stdout=subprocess.PIPE) as p:
        for tick in ticks:
            pixels = p.stdout.read(SIZE)
            if len(pixels) != SIZE:
                raise RuntimeError(f'{exe} ended before {tick / 100:.2f}s')
            yield sha256(pixels).hexdigest()
        if p.stdout.read() or p.wait():
            raise RuntimeError('Metal rendering failed or emitted extra bytes')
        assert not list(Path(tmp).iterdir())


def sign(path):
    subprocess.run(['codesign', '--verify', '--strict', path], check=True)


def sweep(exe, times, expected, variants=None):
    h = sha256()
    alternates = []
    for i, frame in enumerate(frames(exe, times)):
        t = times[i]
        if variants and t in variants:
            baseline, other = variants[t]
            if frame == other:
                alternates.append(t)
                frame = baseline
        h.update(frame.encode())
    print(len(times), 'frame sweep', h.hexdigest(), 'alternate reference frames', alternates, flush=True)
    if h.hexdigest() != expected:
        raise RuntimeError('Timeline differs from the recorded Mac reference')


def verify(binary, opts):
    with tempfile.TemporaryDirectory() as tmp:
        pwd = Path(tmp)
        exe = pwd / 'chaos-theory'
        shutil.copy2(binary, exe)
        sign(exe)
        size = exe.stat().st_size
        if size >= 65536:
            raise RuntimeError(f'{size} bytes is outside the requested limit')
        print('Signed file', size, 'bytes', sha256(exe.read_bytes()).hexdigest(), flush=True)

        def capture(*args):
            return subprocess.check_output([exe, *args], cwd=pwd, timeout=180)

        unpacked = capture('--unpack')
        with tempfile.TemporaryDirectory() as inner:
            player = Path(inner) / 'ct'
            player.write_bytes(unpacked)
            player.chmod(0o755)
            sign(player)
            if subprocess.check_output([player, '--license'], cwd=pwd) != (ROOT / 'license.txt').read_bytes():
                raise RuntimeError('Source pack license mismatch')
            print('Signed inner player', sha256(unpacked).hexdigest(), flush=True)
        pcm = capture('--pcm')
        print('Stereo PCM', len(pcm) // 4, 'frames', sha256(pcm).hexdigest(), flush=True)
        if len(pcm) != 4 * 24889 * 441 or sha256(pcm).hexdigest() != MIX:
            raise RuntimeError('PCM differs from the reference mix on the development Mac')
        if opts.gpu or opts.dense:
            first = capture('--frames', *map(str, TIMES))
            print('11 cue hash', sha256(first).hexdigest(), flush=True)
            if sha256(first).hexdigest() != CUES:
                raise RuntimeError('Cue frames differ from reference')
            sweep(exe, [*range(0, 24889, 100), 24888], TIMELINE)
        if opts.dense:
            sweep(exe, range(0, 24889, 25), MOTION, MOTION_VARIANTS)
            sweep(exe, range(0, 24889, 5), DENSE, VARIANTS)
        if list(pwd.iterdir()) != [exe] or exe.read_bytes() != binary.read_bytes():
            raise RuntimeError('Test executable or its working directory changed')
        print('Verified standalone file in an empty working directory')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', nargs='?', type=Path, default=ROOT / 'chaos-theory')
    parser.add_argument('--gpu', action='store_true', help='Check 11 cues and 250 timeline samples on Metal')
    parser.add_argument(
        '--dense', action='store_true', help='Also compare 4 Hz and 20 Hz sweeps of the whole show'
    )
    opts = parser.parse_args()
    verify(opts.binary.resolve(), opts)
