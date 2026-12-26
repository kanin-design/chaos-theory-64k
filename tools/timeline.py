"""Compile the 307 events and prove which render passes need saved state."""

import struct
from scene import ROOT, project, texture_stream
from meshes import geometry
from worlds import world_stream

BLEND = {0: 0, 1: 1, 768: 2, 769: 3, 770: 4, 771: 5, 772: 8, 773: 9, 774: 6, 775: 7}
WIRE = {0: 0, 1: 21, 2: 7, 3: 6, 4: 1, 5: 19, 6: 19, 7: 12, 9: 19, 12: 90, 14: 17, 15: 26, 16: 19}


def operands(kind, p):
    if kind in (1, 5, 6, 9, 12, 15, 16):
        src, dst = struct.unpack('<II', p[8:16])
        if kind in (1, 12):
            tex = int.from_bytes(p[-4:-1], 'little') * 8 + p[-1] + 1 if p[-5] else 0
            if kind == 12:
                assert p[84:86] == bytes([1, 1]) and p[:8] == bytes([255]) * 8
            p = p[:16] + bytes([tex]) + p[16 : -5 - (kind == 12)]
        if kind == 15:
            assert p[16] in (1, 2)
        p = p[:8] + bytes([BLEND[src] | BLEND[dst] << 4]) + p[16:]
    if kind == 7:
        assert p[0] < 17 and p[1] < 12 and p[2] < 2
    if kind == 2:
        assert p[1:] == b'\0\0\0\0\x80?'
        p = p[:1]
    if kind == 3:
        assert p == bytes(5) + bytes([1])
        p = b''
    return p


def optimize(records):
    # The active set can change only on a start or one tick after an inclusive
    # end. Check each such interval once, including simultaneous transitions.
    boundaries = sorted({t for a, b, *_ in records for t in (a, b + 1) if t < 24889})
    dead = {i for i, (_, _, k, _, _) in enumerate(records) if k == 4}
    for tick in boundaries:
        active = [(i, k, p) for i, (a, b, k, _, p) in enumerate(records) if a <= tick <= b]
        depth = split = False
        for j, (index, k, p) in enumerate(active):
            if k == 3:  # explicit depth clear
                depth = split = False
            elif k == 7:  # perspective draw
                if split:
                    raise ValueError(f'Depth must survive a render pass at tick {tick}')
                depth = True
            elif k in (4, 5, 6, 9):  # an image capture ends the current pass
                split |= depth

            # Post effects 6 and 9 copy the same image immediately before
            # sampling it. Eliminate an earlier copy only if every use of the
            # event is followed by that overwrite, with no intervening draw.
            if k == 4 and index in dead:
                for _, op, args in active[j + 1 :]:
                    if op in (0, 2, 3, 14):
                        continue
                    if op not in (6, 9) or args[9] != p[0] or not args[10]:
                        dead.remove(index)
                    break
                else:
                    dead.remove(index)
    return [row for i, row in enumerate(records) if row[2] != 0 and i not in dead]


def events(r):
    assert r.at == 25387 and r.word() == 307
    records = []
    for _ in range(307):
        first, last, layer, kind = struct.unpack('<HHBB', r.take(6))
        assert first < last
        rect = r.take(16)
        args = operands(kind, r.take(WIRE[kind]))
        if kind in (6, 9) and args[8] == 1:
            # A copy blend with a full-viewport quad replaces every pixel.
            # The previous surface can be sampled directly by swapping targets.
            assert rect == struct.pack('<8h', *(0, 799, 74, 524) * 2)
        records.append((first, last, kind, rect, args))
    assert r.at == len(r.data)
    visible = optimize(records)
    assert len(visible) == 296, len(visible)
    clips = []
    times = bytearray()
    commands = bytearray()
    for first, last, kind, rect, args in visible:
        if rect not in clips:
            clips.append(rect)
        # Separate clock data so repeated durations stay adjacent.
        times += struct.pack('<HH', first, last - first)
        commands += bytes([kind, clips.index(rect), len(args)]) + args
    return bytes([len(clips)]) + b''.join(clips) + times + commands


def streams():
    r = project()
    tiles, offsets = texture_stream(r)
    return (tiles, geometry(r), world_stream(r), events(r)), offsets


if __name__ == '__main__':
    groups, _ = streams()
    for name, data in zip(['textures', 'mesh', 'world', 'timeline'], groups):
        print(name, len(data))
        (ROOT / f'build/{name}.bin').write_bytes(data)
