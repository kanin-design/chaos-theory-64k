#!/usr/bin/env python3
"""Losslessly prepare a signed arm64 player and attribute compressed bytes to sections."""

import array
from pathlib import Path
import re
import struct
import subprocess
import sys


def sections(image):
    """Yield file-backed Mach-O sections in command order."""
    offset = 32
    for _ in range(struct.unpack_from('<I', image, 16)[0]):
        command, size = struct.unpack_from('<II', image, offset)
        if command == 0x19:  # LC_SEGMENT_64
            for j in range(struct.unpack_from('<I', image, offset + 64)[0]):
                at = offset + 72 + 80 * j
                name, _, _, length, file_pos = struct.unpack_from('<16s16sQQI', image, at)
                if file_pos:
                    yield name.rstrip(b'\0').decode(), file_pos, length
        offset += size


def transform(data):
    """Put opcodes first and express B/BL targets relative to the text section."""
    out = bytearray()
    for i, (word,) in enumerate(struct.iter_unpack('<I', data)):
        if word >> 26 in (5, 37):
            word = (word & 0xFC000000) | ((word + i) & 0x3FFFFFF)
        out.extend(struct.pack('>I', word))
    return bytes(out)


def spans(image):
    # The player stays signed. Its zero-filled alignment gaps need no stream
    # bytes since restore() writes the remaining spans to a zeroed buffer.
    name, offset, size = next(sections(image))
    assert name == '__text' and size % 4 == 0
    yield 0, offset
    pos = offset + size
    for match in re.compile(rb'\x00{512,}').finditer(image, pos):
        if match.start() > pos:
            yield pos, match.start()
        pos = match.end()
    if pos < len(image):
        yield pos, len(image)


def split(image):
    _, start, size = next(sections(image))
    code = transform(image[start : start + size])
    data = b''.join(image[a:b] for a, b in spans(image))
    return code + data, size


def calculate(path, assets=()):
    encoder = Path(__file__).resolve().parents[1] / 'build/encode'
    image = path.read_bytes()
    folder = path.parent
    raw, size = split(image)
    (folder / 'raw.bin').write_bytes(raw)
    packed = bytearray()
    costs = array.array('f')
    for name, chunk, code in [('code', raw[:size], size), ('data', raw[size:], 0)]:
        src = folder / (name + '.raw')
        src.write_bytes(chunk)
        part = src.with_suffix('.pack')
        bits = src.with_suffix('.bits')
        subprocess.run([encoder, src, str(code), part, bits], check=True, stdout=subprocess.DEVNULL)
        packed.extend(part.read_bytes())
        costs.frombytes(bits.read_bytes())
        if name == 'code':
            (folder / 'blocks.txt').write_text(f'{size} {len(packed)}\n')
    (folder / 'packed.bin').write_bytes(packed)
    print('packed', len(packed), 'stream', len(raw), 'inner', len(image))

    # Attribute approximate bit costs in original file order. Byte accounting
    # for the release itself always uses the final signed file length.
    sec = list(sections(image))
    start = sec[0][1]
    cost = array.array('f', [0]) * len(image)
    cost[start : start + size] = costs[:size]
    pos = size
    for a, end in spans(image):
        cost[a:end] = costs[pos : pos + end - a]
        pos += end - a
    assert pos == len(raw) == len(costs)

    def compressed(a, b):
        return round(sum(cost[a:b]) / 8)

    print('header', compressed(0, start))
    for name, offset, length in sec:
        print(name, length, compressed(offset, offset + length))
        if name == '__ctdata':
            for label, a, b in assets:
                print('  ', label, compressed(offset + a, offset + b))
    print('end', compressed(offset + length, len(cost)))


if __name__ == '__main__':
    calculate(Path(sys.argv[1]))
