#!/usr/bin/env python3
"""Pack the downloads for a release into build/release-VERSION. Run build.py first.

chaos-theory               the program, as it is
chaos-theory-VERSION.zip   the program with a readme and the licenses
Chaos-Theory-VERSION-app.zip   a Mac app around the same player, unpacked
"""
import argparse
from pathlib import Path
import plistlib
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
PROGRAM = ROOT / 'chaos-theory'
PLAYER = ROOT / 'build/release/ct'
LICENSES = [ROOT / 'license.txt', ROOT / 'sound/COPYING.LGPLv2.1']
README = """CHAOS THEORY
Conspiracy, 2006
Unofficial Mac port, {version}

{size:,} bytes. Needs a Mac with Apple silicon.


RUN

Double-click chaos-theory, or start it in Terminal:

    ./chaos-theory

The first time, macOS blocks it because it is not notarized. Click Done, then
open System Settings, Privacy & Security, and click Open Anyway.


KEYS

Space         pause
Left, Right   skip 5 seconds
F             full screen or window
M             sound
C             FPS counter
R             restart
Esc           back to the launcher
Q             quit


SOURCE AND LICENSE

https://github.com/kanin-design/chaos-theory-64k

Chaos Theory was made by Conspiracy, who are not involved in this port. It is
free of charge under the terms in license.txt. The GSM decoder is adapted from
FFmpeg code by Reimar Doeffinger, under COPYING.LGPLv2.1.
"""


def run(*args):
    subprocess.run(args, check=True)


def zipped(folder, target):
    # Keeps the executable bit and leaves out this Mac's file attributes.
    run('ditto', '-c', '-k', '--norsrc', '--noextattr', '--noqtn', '--keepParent', folder, target)


def icon(target):
    folder = target.with_suffix('.iconset')
    folder.mkdir()
    for size in (16, 32, 128, 256, 512):
        for scale in (1, 2):
            name = f'icon_{size}x{size}' + '@2x' * (scale == 2) + '.png'
            n = str(size * scale)
            subprocess.run(
                ['sips', '-z', n, n, ROOT / 'app/icon.png', '--out', folder / name],
                check=True,
                stdout=subprocess.DEVNULL,
            )
    run('iconutil', '-c', 'icns', folder, '-o', target)
    shutil.rmtree(folder)


def app(folder, version):
    bundle = folder / 'Chaos Theory.app'
    contents = bundle / 'Contents'
    (contents / 'MacOS').mkdir(parents=True)
    (contents / 'Resources').mkdir()
    shutil.copyfile(PLAYER, contents / 'MacOS/Chaos Theory')
    (contents / 'MacOS/Chaos Theory').chmod(0o755)
    for path in LICENSES:
        shutil.copyfile(path, contents / 'Resources' / path.name)
    icon(contents / 'Resources/icon.icns')
    info = {
        'CFBundleDevelopmentRegion': 'en',
        'CFBundleExecutable': 'Chaos Theory',
        'CFBundleIconFile': 'icon',
        'CFBundleIdentifier': 'io.github.kanin-design.chaos-theory-64k',
        'CFBundleInfoDictionaryVersion': '6.0',
        'CFBundleName': 'Chaos Theory',
        'CFBundlePackageType': 'APPL',
        'CFBundleShortVersionString': version,
        'CFBundleVersion': version,
        'LSApplicationCategoryType': 'public.app-category.entertainment',
        'LSMinimumSystemVersion': '13.0',
        'NSHighResolutionCapable': True,
        'NSHumanReadableCopyright': 'Chaos Theory by Conspiracy, 2006. Unofficial port, free of charge.',
    }
    (contents / 'Info.plist').write_bytes(plistlib.dumps(info))
    run('codesign', '--force', '-s', '-', '--timestamp=none', bundle)
    run('codesign', '--verify', '--strict', '--deep', bundle)
    return bundle


def release(version):
    out = ROOT / f'build/release-{version}'
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    shutil.copy(PROGRAM, out / PROGRAM.name)

    folder = out / f'chaos-theory-{version}'
    folder.mkdir()
    shutil.copy(PROGRAM, folder)
    for path in LICENSES:
        shutil.copyfile(path, folder / path.name)
    size = PROGRAM.stat().st_size
    (folder / 'readme.txt').write_text(README.format(version=version, size=size))
    zipped(folder, out / f'chaos-theory-{version}.zip')

    bundle = app(out, version)
    zipped(bundle, out / f'Chaos-Theory-{version}-app.zip')
    shutil.rmtree(folder)
    shutil.rmtree(bundle)
    for path in sorted(out.iterdir()):
        print(f'{path.stat().st_size:>9,}  {path}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('version')
    release(parser.parse_args().version)
