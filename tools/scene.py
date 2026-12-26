"""Build the fixed intro's typed streams. Input is the original project file."""

from pathlib import Path
import struct, hashlib, itertools, subprocess

ROOT = Path(__file__).resolve().parents[1]


class Input:
    def __init__(self, b, at=0):
        self.data, self.at = b, at

    def take(self, n):
        i = self.at
        self.at += n
        if self.at > len(self.data):
            raise ValueError('truncated project')
        return self.data[i : self.at]

    def u8(self):
        return self.take(1)[0]

    def word(self):
        return int.from_bytes(self.take(2), 'little')

    def number(self):
        return int.from_bytes(self.take(4), 'little')


def textures(r):
    nbytes = {
        0: 1,
        2: 6,
        3: 2,
        4: 3,
        6: 2,
        7: 4,
        9: 2,
        10: 1,
        11: 1,
        12: 3,
        13: 1,
        16: 3,
        22: 0,
        23: 3,
        25: 2,
        26: 2,
        28: 4,
        29: 1,
        30: 2,
        31: 16,
        32: 6,
        33: 5,
    }
    jobs = {}
    for _ in range(r.u8()):
        size, count, key = r.take(3)
        ops = []
        for j in range(count):
            k, layer, mode = r.take(3)
            if k == 35:
                p = r.take(r.number())
            elif k == 5:
                p = r.take(7)
                p += r.take(r.data.index(0, r.at) + 1 - r.at)
            else:
                p = r.take(nbytes[k])
            ops.append((k, layer, mode, p))
        jobs[key] = (32 << size, ops)
    assert r.at == 7119 and set(jobs) == set(range(9))
    return jobs


def project():
    b = (ROOT / 'original/ct.min').read_bytes()
    if hashlib.sha256(b).hexdigest() != '9c3865b409612f8e2ca1ff0132054ffcb1137eb8084e6ba594dd1c3b63745e4e':
        raise ValueError('original/ct.min has changed')
    return Input(b)


def indexed_art(p):
    exe = ROOT / 'build/art'
    exe.parent.mkdir(exist_ok=True)
    src = ROOT / 'tools/UnpackArt.cpp'
    if not exe.exists() or exe.stat().st_mtime < src.stat().st_mtime:
        subprocess.run(
            [
                'xcrun',
                'clang++',
                '-std=c++17',
                src,
                '-framework',
                'CoreFoundation',
                '-framework',
                'CoreGraphics',
                '-framework',
                'ImageIO',
                '-o',
                exe,
            ],
            check=True,
        )
    source = subprocess.check_output([exe], input=p)
    # Column-major runs use the repetition between glyph scanlines.
    source = b''.join(source[x::256] for x in range(256))
    pal = bytes(sorted(set(source)))
    assert len(pal) == 8 and len(source) == 65536
    result = bytearray(pal)
    for v, it in itertools.groupby(source):
        n = sum(1 for _ in it)
        v = pal.index(v)
        if v in (0, 7):
            while n > 255:
                result.extend([v, 255])
                n -= 255
            result.extend([v, n])
        else:
            result.extend([v] * n)
    it = iter(result[8:])
    assert b''.join(pal[v : v + 1] * (next(it) if v in (0, 7) else 1) for v in it) == source
    return result


def texture_stream(r):
    # Precompute independent jobs. Mode, output channel mask and destination
    # layer use one byte. The instruction size includes the four image blobs.
    jobs = textures(r)
    offsets = []
    stream = bytearray()
    for key in range(9):
        w, ops = jobs[key]
        assert w in (256, 512)
        offsets.append(len(stream))
        stream.extend([w >> 8, len(ops)])
        for op, layer, mode, p in ops:
            if op == 5:
                assert w == 512 and p[:3] == bytes([20, 5, 5]) and p[4] == 0 and p[5] in (0, 10)
                p = bytes([p[3], p[5], p[6]]) + p[7:]
            if op == 35:
                assert w == 256 and p.startswith(b'GIF89a')
                p = indexed_art(p)
            if op == 30:
                p = bytes([key * 8 + 1 + p[0], p[1]])
            if op in [4, 9, 23]:
                assert p[1] == 0
            if op == 16:
                assert p[2] == 0
            if op == 32:
                assert p[4] == 0
            if op == 28:
                assert p[2:] == b'\x7f\x7f'
            flags = layer | ((mode >> 4) << 3) | ((mode & 15) >> 3) << 5 | (bool(mode & 7) << 6)
            assert mode & 7 in (0, 7)
            assert len(p) < 256 or op == 35
            stream.extend([op, flags])
            if op == 35:
                stream.extend(struct.pack('<H', len(p)))
            else:
                stream.append(len(p))
            stream.extend(p)
    return bytes(stream), offsets


def write_texture(folder):
    stream, offsets = texture_stream(project())
    folder.mkdir(parents=True, exist_ok=True)
    (folder / 'Textures.hpp').write_text(
        '#pragma once\nstatic constexpr unsigned short textureAt[]={' + ','.join(map(str, offsets)) + '};\n'
    )
    (folder / 'textures.bin').write_bytes(stream)


if __name__ == '__main__':
    write_texture(ROOT / 'build')
