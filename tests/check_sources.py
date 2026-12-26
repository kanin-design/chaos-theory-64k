#!/usr/bin/env python3
"""Run after ./build.py. Checks the build's data, textures, meshes, scenes and sound. Needs no GPU."""

import argparse
from hashlib import sha256
from pathlib import Path
import subprocess as sp
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import build

# Recorded with the first Mac port. Textures compare by slot, instruction,
# opcode, destination and pixel CRC.
TEX = '8faafb8c27ae49e2be59be8c07e241d1f9f6eb59c992b95c9e327fa4fb0b70d6'
BATCH = '7734785db266df1894b022c1105cc23469de8a8df51e852bded9a75af4a25307'
ORDER = 'b93f27ed547d790419aa0686d470c6a8f2ad49e51bf78bba820f7b074652a887'
AUDIO = '1616a8e90fd5cc556a277e646bbdc347f91d540c2dd91733a142b86d0e1eb64b'
FRAMEWORKS = ['-framework', 'CoreFoundation', '-framework', 'CoreText', '-framework', 'CoreGraphics']


def check_rows(log, tag, count, digest):
    rows = [x.split()[1:] for x in log.splitlines() if x.startswith(tag + ' ')]
    if tag == 'tex':
        # Groups run independently and can finish in any order.
        rows = sorted(x[:4] + [x[5]] for x in rows)
    h = sha256('\n'.join(' '.join(x) for x in rows).encode()).hexdigest()
    if len(rows) != count or h != digest:
        raise RuntimeError(f'{tag} records differ from reference ({len(rows)}, {h})')
    print(f'Matched {len(rows)} {tag} records', flush=True)


def check(work, sanitize):
    out = work / 'build/release'
    out.mkdir(parents=True)
    chunks = build.assets(out)
    for f in ('assets.bin', 'Mix.hpp', 'Textures.hpp', 'Layout.hpp'):
        if (out / f).read_bytes() != (ROOT / 'build/release' / f).read_bytes():
            raise RuntimeError(f'{f} changed since the last build')
    data = (out / 'assets.bin').read_bytes()
    streams = {name: data[start:end] for name, start, end in chunks}
    for name in ('tiles', 'models', 'graph'):
        filename = 'mix' if name == 'graph' else name
        (work / 'build' / (filename + '.bin')).write_bytes(streams[name])
    print('Regenerated the embedded data and headers', flush=True)

    def host(name, sources, flags, frameworks=()):
        exe = work / name
        sp.run(
            [
                'xcrun',
                'clang++',
                *build.opts(out),
                *flags,
                *sources,
                ROOT / 'tests' / (name + 'Test.cpp'),
                *frameworks,
                '-o',
                exe,
            ],
            check=True,
            cwd=work,
        )
        return exe

    textures = [ROOT / 'scene/Textures.cpp', ROOT / 'app/Type.mm']
    tex = host('Texture', textures, ['-DCT_TRACE'], FRAMEWORKS)
    log = sp.check_output([tex, 'build/tiles.bin'], cwd=work, stderr=sp.STDOUT, text=True)
    check_rows(log, 'tex', 215, TEX)
    mesh = host('Mesh', textures + [ROOT / 'scene/Models.cpp'], ['-DCT_TRACE'], FRAMEWORKS)
    log = sp.check_output(
        [mesh, 'build/tiles.bin', 'build/models.bin'], cwd=work, stderr=sp.STDOUT, text=True
    )
    check_rows(log, 'batch', 67, BATCH)
    check_rows(log, 'order', 6172, ORDER)

    flags = (
        [
            '-O1',
            '-fno-lto',
            '-fsanitize=address,undefined,float-cast-overflow',
            '-fno-sanitize-recover=all',
            '-fno-omit-frame-pointer',
        ]
        if sanitize
        else []
    )
    scene = host('Scene', sorted((ROOT / 'scene').glob('*.cpp')) + [ROOT / 'app/Type.mm'], flags, FRAMEWORKS)
    sp.run([scene, '1' if sanitize else '25'], cwd=work, check=True)
    music = host('Audio', sorted((ROOT / 'sound').glob('*.cpp')), flags + ['-ffp-contract=off'])
    pcm = sp.check_output([music], cwd=work)
    if len(pcm) != 10976049 * 4 or sha256(pcm).hexdigest() != AUDIO:
        raise RuntimeError(f'PCM mismatch {len(pcm)} bytes, {sha256(pcm).hexdigest()}')
    print('Matched all 10,976,049 stereo frames', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        '--sanitize',
        action='store_true',
        help='Walk every centisecond and run the entire mix under ASan and UBSan',
    )
    opts = parser.parse_args()
    if not (ROOT / 'build/release/assets.bin').exists():
        parser.error('Run ./build.py first')
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder), opts.sanitize)
