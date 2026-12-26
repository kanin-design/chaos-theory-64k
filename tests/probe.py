#!/usr/bin/env python3
"""Build and run a test program from the player's own objects. Run build.py first.

Profile WIDTH STEP   GPU time per frame, last column
Launcher FOLDER      drives every control, silent and without a window, and writes stills
"""

from pathlib import Path
import argparse
import subprocess
import sys

BASE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BASE))
import build


def make(name):
    out = BASE / 'build/release'
    objects = [out / (x.stem + '.o') for x in build.sources() if x.stem != 'Player']
    executable = out / name.lower()
    build.run(
        'xcrun',
        'clang++',
        *build.opts(out),
        BASE / f'tests/{name}.mm',
        *objects,
        '-Wl,-sectcreate,__TEXT,__ctdata,assets.bin',
        *build.FRAMEWORKS,
        '-o',
        executable,
        cwd=out,
    )
    return executable


if __name__ == '__main__':
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument('host', choices=['Profile', 'Launcher'])
    parser.add_argument('--build', action='store_true', help='Link without running the probe')
    opts, args = parser.parse_known_args()
    exe = make(opts.host)
    if not opts.build:
        if opts.host == 'Launcher' and args:
            Path(args[0]).mkdir(exist_ok=True)
        subprocess.run([exe, *args], check=True, timeout=120)
