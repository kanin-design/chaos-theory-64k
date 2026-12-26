#!/usr/bin/env python3
"""Build the signed, self-extracting Chaos Theory executable."""

from pathlib import Path
from struct import pack_into, unpack_from
import hashlib
import sys
import subprocess
from measure import sections as read_sections, spans

PAGE = 16384
LIMIT = 65535
NOTE = b'CT.Player'
CLANG = ['xcrun', 'clang', '-arch', 'arm64', '-mmacosx-version-min=13.0']


def layout(image):
    if unpack_from('<II', image) != (0xFEEDFACF, 0x0100000C):
        raise ValueError('expected an arm64 Mach-O')
    count, length = unpack_from('<II', image, 16)
    sections, segments, notes = {}, {}, {}
    at = 32
    for _ in range(count):
        kind, size = unpack_from('<II', image, at)
        assert size >= 8 and at + size <= length + 32
        if kind == 0x19:  # LC_SEGMENT_64
            name = image[at + 8 : at + 24].split(b'\0')[0].decode()
            vm, span, offset, extent = unpack_from('<QQQQ', image, at + 24)
            segments[name] = (vm, span, offset, extent, at)
            n = unpack_from('<I', image, at + 64)[0]
            for i in range(n):
                start = at + 72 + 80 * i
                label = image[start : start + 16].split(b'\0')[0].decode()
                address, size_on_disk, filepos = unpack_from('<QQI', image, start + 32)
                sections[label] = (filepos, size_on_disk, address, name)
        elif kind == 0x31:  # LC_NOTE
            name, offset, extent = unpack_from('<16sQQ', image, at + 8)
            notes[name.rstrip(b'\0')] = (offset, extent)
        at += size
    assert at == length + 32
    return sections, segments, notes


def link(folder, head, middle):
    # Reserve typed data, then write only the reserved bytes before signing.
    (folder / 'sections.s').write_text(f"""
.section __TEXT,__art,regular
.p2align 3
.globl _sectionA
_sectionA: .space {head}
.section __DATA,__ink,regular
.p2align 3
.globl _sectionB
_sectionB: .space {middle}
.section __DATA,__meta,regular
.p2align 2
.globl _parts
_parts: .space 16
""")
    subprocess.run(CLANG + ['-c', 'sections.s', '-o', 'sections.o'], cwd=folder, check=True)
    subprocess.run(
        CLANG
        + [
            '-Wl,-dead_strip,-x,-no_exported_symbols,-no_data_const,-no_adhoc_codesign',
            '-Wl,-headerpad,38,-no_function_starts,-no_data_in_code_info,-no_source_version',
            '-Wl,-no_implicit_dylibs',
            'launch.o',
            'sections.o',
            '-o',
            'linked',
        ],
        cwd=folder,
        check=True,
    )
    return bytearray((folder / 'linked').read_bytes())


def binary(folder, payload):
    # Use both mapped gaps and the last page of __LINKEDIT.
    # Measuring the last section accounts for ObjC stubs and other linker data
    # after the archive. The relative offset is ASLR-independent.
    probe, probe_segments, _ = layout(link(folder, 16, 16))

    def available(segment, capacity, base):
        used = max(p + n - base for p, n, _, s in probe.values() if s == segment)
        return (capacity - used + 16) // 16 * 16

    # Fill the unused ends of both pages first. Start a second text page
    # only once the shorter layout would overflow its link-edit segment.
    first = available('__TEXT', PAGE, 0)
    second = available('__DATA', PAGE, probe_segments['__DATA'][2])
    tail_room = PAGE - probe_segments['__LINKEDIT'][3] - 384
    if first < 16 or len(payload) > first + second + tail_room:
        first += PAGE
    if first < 16 or second < 16:
        raise ValueError('host exceeds the 64K page layout')
    first = min(first, len(payload) - 32)
    second = min(second, len(payload) - first - 16)
    tail = len(payload) - first - second
    image = link(folder, first, second)
    sections, segments, _ = layout(image)
    vm, span, start, extent, command = segments['__LINKEDIT']
    delta = vm + extent - sections['__ink'][2]
    assert start + extent == len(image)
    assert start in (2 * PAGE, 3 * PAGE)
    assert sections['__art'][1] == first and sections['__ink'][1] == second
    if tail + extent > span:
        raise ValueError(f'compress at least {tail + extent - span + 368} additional bytes')
    print('archive', len(payload), 'file overhead before signing', len(image) + tail - len(payload))
    a, b = sections['__art'][0], sections['__ink'][0]
    image[a : a + first] = payload[:first]
    image[b : b + second] = payload[first : first + second]
    pack_into('<4i', image, sections['__meta'][0], first, second, tail, delta)
    count, length = unpack_from('<II', image, 16)
    at = 32 + length
    if at + 56 > sections['__text'][0] or any(image[at : at + 56]):
        raise ValueError('missing header space for LC_NOTE and signature')
    pack_into('<II16sQQ', image, at, 0x31, 40, NOTE, len(image), tail)
    pack_into('<II', image, 16, count + 1, length + 40)
    pack_into('<Q', image, command + 48, extent + tail)
    image.extend(payload[first + second :])
    return image


def wrap(folder):
    folder = Path(folder).resolve()
    subprocess.run(['codesign', '--verify', '--strict', folder / 'ct'], check=True)
    inner = (folder / 'ct').read_bytes()
    name, offset, size = next(read_sections(inner))
    assert name == '__text'
    packed = (folder / 'packed.bin').read_bytes()
    ranges = list(spans(inner))
    pieces = ','.join('{%d,%d}' % (a, b - a) for a, b in ranges)
    with (folder / 'sizes.h').open('w') as f:
        f.write(f'#define RAW {len(inner)}\n#define TEXT {size}\n')
        f.write(f'#define OFFSET {offset}\n#define PACKED {len(packed)}\n')
        f.write(f'#define STREAM {size + sum(b-a for a, b in ranges)}\n')
        f.write('static const unsigned pieces[][2]={' + pieces + '};\n')
        first, split = map(int, (folder / 'blocks.txt').read_text().split())
        assert first == size and 0 < split < len(packed) and split % 4 == 0
        f.write(f'#define FIRST {first}\n#define SPLIT {split}\n')
    src = Path(__file__).resolve().parent / 'codec/launch.c'
    subprocess.run(
        CLANG
        + [
            '-mcpu=apple-m1',
            '-Oz',
            '-ffp-contract=off',
            '-fno-unwind-tables',
            '-fno-asynchronous-unwind-tables',
            '-fno-strict-aliasing',
            '-I.',
            '-c',
            src,
            '-o',
            'launch.o',
        ],
        cwd=folder,
        check=True,
    )
    exe = folder / 'chaos-theory'
    exe.write_bytes(binary(folder, packed))
    exe.chmod(0o755)
    subprocess.run(['codesign', '--force', '-s', '-', '-i', 'CT64', '--timestamp=none', exe], check=True)
    subprocess.run(['codesign', '--verify', '--strict', exe], check=True)
    data = exe.read_bytes()
    print('Signed executable', len(data), 'bytes,', 65536 - len(data), 'free', flush=True)
    secs, segments, notes = layout(data)
    a, b = secs['__art'][0], secs['__ink'][0]
    first, second, tail, delta = unpack_from('<4i', data, secs['__meta'][0])
    c, last = notes[NOTE]
    vm, _, base, _, _ = segments['__LINKEDIT']
    assert secs['__ink'][2] + delta == vm + c - base and last == tail
    assert data[a : a + first] + data[b : b + second] + data[c : c + tail] == packed
    if len(data) > LIMIT:
        raise ValueError('complete executable exceeds 64 KiB')
    raw = subprocess.check_output([exe, '--unpack'])
    if raw != inner:
        (folder / 'mismatch.bin').write_bytes(raw)
        raise RuntimeError('archive did not extract the exact signed player')
    print('Verified both signatures and lossless archive. SHA-256', hashlib.sha256(data).hexdigest())
    return exe


if __name__ == '__main__':
    wrap(sys.argv[1])
