#!/usr/bin/env python3
"""Build Chaos Theory: one signed file for Apple silicon, under 65,536 bytes."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / 'tools'))
import measure
import module
import timeline
import wrap

FLAGS = (
    '-arch arm64 -mmacosx-version-min=13.0 -mcpu=apple-m1 -std=c++17 -Oz -flto -mno-outline '
    '-fvisibility=hidden -fno-exceptions -fno-rtti -fno-strict-aliasing -fwrapv '
    '-fno-unwind-tables -fno-asynchronous-unwind-tables'
).split()
LIBS = 'Cocoa Metal MetalKit CoreText QuartzCore CoreGraphics AudioToolbox AudioUnit'.split()
FRAMEWORKS = [arg for lib in LIBS for arg in ('-framework', lib)]
# Code that repeats itself packs better than code that is short or fast.
PASSES = (
    'enable-machine-outliner=never regalloc=basic disable-lsr enable-misched=false '
    'disable-machine-sink disable-branch-fold disable-peephole'
).split()
LINK = [
    '-Wl,-dead_strip,-dead_strip_dylibs,-no_exported_symbols,-no_data_const,-map,link.map',
    '-Wl,-no_implicit_dylibs,-no_function_starts,-no_data_in_code_info,-no_source_version,-objc_stubs_small',
    '-Wl,-sectcreate,__TEXT,__ctdata,assets.bin',
    *('-Wl,-mllvm,-' + p for p in PASSES),
]


def run(*args, **kw):
    subprocess.run(args, check=True, **kw)


def shader():
    """Keep the Metal include and compact the body without changing its tokens."""
    header, body = (ROOT / 'shaders/Show.metal').read_text().split('\n', 1)
    body = re.sub(r'//[^\n]*', '', body)
    token = re.compile(
        r'[A-Za-z_]\w*|(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?f?|::|<<|>>|\[\[|\]\]|'
        r'\+\+|--|>=|<=|!=|==|\+=|\*=|\|\||&&|\S'
    )
    tokens = token.findall(body)
    pieces = []
    for t in tokens:
        if pieces and re.match(r'\w', pieces[-1][-1]) and re.match(r'\w', t[0]):
            pieces.append(' ')
        pieces.append(t)
    compact = ''.join(pieces)
    if token.findall(compact) != tokens:
        raise ValueError('Metal tokens changed during compaction')
    return (header + '\n' + compact).encode() + b'\0'


def write(path, data):
    if isinstance(data, str):
        data = data.encode()
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)


def assets(out):
    """Turn the two original files into streams and named byte offsets."""
    groups, offsets = timeline.streams()
    graph, n = module.compressed()
    indices = ','.join(map(str, offsets))
    write(out / 'Textures.hpp', f'#pragma once\nstatic constexpr unsigned short textureAt[]={{{indices}}};\n')
    write(out / 'Mix.hpp', f'#pragma once\nconstexpr int graphSize={n};\n')
    data = bytearray()
    report = []
    names = ('tiles', 'models', 'worlds', 'show', 'graph', 'metal', 'notice')
    streams = (*groups, graph, shader(), (ROOT / 'license.txt').read_bytes() + b'\0')
    fields = ['#pragma once', 'namespace layout {']
    assert len(names) == len(streams)
    for label, chunk in zip(names, streams):
        start = len(data)
        fields.append(f'constexpr int {label}={start};')
        data.extend(chunk)
        report.append((label, start, len(data)))
    write(out / 'assets.bin', data)
    write(out / 'Layout.hpp', '\n'.join(fields + ['}', '']))
    return report


def opts(out):
    return FLAGS + ['-I' + str(d) for d in (out, ROOT / 'app', ROOT / 'scene', ROOT / 'sound')]


def sources():
    return [
        p
        for folder, ext in [('scene', 'cpp'), ('sound', 'cpp'), ('app', 'mm')]
        for p in sorted((ROOT / folder).glob('*.' + ext))
    ]


def compile_player(out, quick=False):
    headers = [p for d in (ROOT / 'scene', ROOT / 'sound', ROOT / 'app', out) for p in d.glob('*.hpp')]
    flags = opts(out)

    def compile(src):
        obj = out / (src.stem + '.o')
        extra = []
        if src.parent.name == 'sound':
            # Preserve the reference synth's separate roundings.
            extra = ['-ffp-contract=off']
        elif src.suffix == '.mm':
            extra = ['-fno-objc-exceptions']
        deps = [src, Path(__file__), *headers]
        if not quick or not obj.exists() or obj.stat().st_mtime_ns <= max(f.stat().st_mtime_ns for f in deps):
            run('xcrun', 'clang++', *flags, *extra, '-c', src, '-o', obj, cwd=out)
        return obj

    with ThreadPoolExecutor(max_workers=6) as pool:
        objects = list(pool.map(compile, sources()))
    exe = out / 'ct'
    run('xcrun', 'clang++', *flags, *objects, *LINK, *FRAMEWORKS, '-o', exe, cwd=out)
    run('strip', '-x', exe)
    run('codesign', '--force', '-s', '-', '-i', 'CT', '--timestamp=none', exe)
    run('codesign', '--verify', '--strict', exe)
    return exe


def build(quick=False, inner=False):
    if not __debug__:
        raise RuntimeError('Run Python without -O so all build checks stay enabled')
    out = ROOT / 'build/release'
    out.mkdir(parents=True, exist_ok=True)
    report = assets(out)
    exe = compile_player(out, quick)
    if inner:
        print('Signed player', exe, exe.stat().st_size, flush=True)
        return
    run(
        'xcrun',
        'clang',
        '-arch',
        'arm64',
        '-mcpu=apple-m1',
        '-O3',
        '-ffp-contract=off',
        '-fno-strict-aliasing',
        ROOT / 'tools/codec/encode.c',
        '-o',
        ROOT / 'build/encode',
    )
    measure.calculate(exe, report)
    player = wrap.wrap(out)

    # Replace the program only after both signatures and a byte-for-byte unpack pass.
    # A new file, because macOS remembers signatures by file.
    target = ROOT / 'chaos-theory'
    tmp = out / 'ready'
    shutil.copyfile(player, tmp)
    tmp.chmod(0o755)
    tmp.replace(target)
    print(f'Ready {target}', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--quick', action='store_true', help='Reuse unchanged object files')
    parser.add_argument('--inner', action='store_true', help='Only build the signed uncompressed player')
    args = parser.parse_args()
    build(args.quick, args.inner)
