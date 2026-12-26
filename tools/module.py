"""Compile the embedded module into independent, topologically ordered mix paths."""

import struct
from pathlib import Path

widths = bytes.fromhex(
    '05000e03 02000a01 03000a00 03001101 03000900 05020101 01010300 01010300 05000d01 0005'
)


def parse(p):
    assert p[:4] == b'MVM\0'
    bpm, tpb, nrows, num = struct.unpack_from('<BBIB', p, 4)
    ids, order = p[11 : 11 + num], p[11 + num : 11 + 2 * num]
    i = 11 + 2 * num
    n = p[i]
    i += 1
    routes = [tuple(p[k : k + 3]) for k in range(i, i + n * 3, 3)]
    i += 3 * n
    master = struct.unpack_from('<H', p, i)[0]
    i += 2
    masterdata = p[i : i + 3 * master]
    i += 3 * master
    machines = [None]
    for idx, tag in enumerate(ids[1:], 1):
        start, stop, rows, tracks = struct.unpack_from('<HHHB', p, i)
        i += 7
        samples = []
        if tag == 18:
            count = p[i]
            i += 1
            for _ in range(count):
                slot, packed, pcm = struct.unpack_from('<BII', p, i)
                samples.append((slot, packed, pcm, p[i + 9 : i + 29], p[i + 29 : i + 29 + packed]))
                i += 29 + packed
        cols = widths[tag * 2] + tracks * widths[tag * 2 + 1]
        machines.append((tag, start, stop, rows, tracks, cols, samples, p[i : i + cols * rows]))
        i += cols * rows
    assert i == len(p)
    return (bpm, tpb, nrows, masterdata, order, routes, machines)


import hashlib, itertools
from collections import Counter

root = Path(__file__).resolve().parents[1]


# No resampling or retracking. Compile the existing graph and keep the module's
# column data and WAV49 blocks in their original numeric representation.
def compile_graph():
    raw = (root / 'original/music.mvm').read_bytes()
    if hashlib.sha256(raw).hexdigest() != 'f6e3a96000d55cba60feb6d0d39ce4c78e3ad937ef586c610330c6eef6f6ffed':
        raise ValueError('original/music.mvm has changed')
    bpm, tpb, rows, master, order, links, machines = parse(raw)
    assert (bpm, tpb, rows, master) == (130, 6, 3264, bytes([255, 6, 130]))
    assert len(machines) == 38 and sorted(order) == list(range(38))

    def inputs(node):
        # A destination receives contributions in graph execution order.
        return sorted([(src, g) for src, d, g in links if d == node], key=lambda e: order.index(e[0]))

    assert inputs(0) == [(7, 255), (37, 255)] and machines[7][0] == 6
    groups = inputs(7) + [(37, 255)]
    assert len(groups) == 8
    taken = {0, 7}
    buf = bytearray(machines[7][-1])
    assert len(buf) == 3
    for final, gain in groups:

        def visit(i):
            assert order.index(i) < order.index(final) or i == final
            if i in family:
                return
            family.add(i)
            for s, _ in inputs(i):
                visit(s)

        family = set()
        visit(final)
        assert not taken.intersection(family) and len(family) <= 10
        taken.update(family)
        sequence = [i for i in order if i in family]
        assert sequence[-1] == final
        pending = Counter(i for i, d, _ in links if d in family)
        bus = {}
        buf.extend([len(sequence), gain])
        for i in sequence:
            tag, start, stop, count, tracks, cols, samples, pattern = machines[i]
            sources = inputs(i)
            assert len(sources) <= 2 and count in (1, rows) and cols <= 19
            assert (tag in (1, 7, 17, 18)) == (not sources)
            assert tag in (1, 2, 4, 5, 6, 7, 8, 9, 17, 18)
            # The compact filter has only the three modes used by this module.
            if tag in (4, 7, 17):
                column = {4: 0, 7: 11, 17: 7}[tag]
                modes = pattern[column * count : (column + 1) * count]
                assert modes[0] in (1, 2, 3) and set(modes) <= {1, 2, 3, 255}
            assert tag != 1 or final == 37  # keep the single noise generator on one path
            ports = []
            for s, g in sources:
                ports.extend([bus[s], g])
                pending[s] -= 1
            # Forward unity-gain chains in place, otherwise use a free buffer.
            if sources and not pending[sources[0][0]]:
                slot = ports[0]
            else:
                busy = {bus[k] for k in bus if pending[k] or any(k == a for a, _ in sources)}
                slot = min(set(range(1, 5)) - busy)
            bus[i] = slot
            assert all(order.index(src) < order.index(i) for src, _ in sources)
            buf.extend([tag + 128 * (count > 1), tracks, cols, slot] + ports + [0] * (4 - len(ports)))
            if count > 1:
                buf.extend(struct.pack('<HH', start, stop))
            else:
                assert (start, stop) == (0, 65535)
            if tag == 18:
                assert len(samples) == 4
                for j, (slot, packed, pcm, wav, data) in enumerate(samples):
                    assert j == slot and packed % 65 == 0 and len(data) == packed
                    assert pcm == packed // 65 * 640 and struct.unpack_from('<I', wav, 4)[0] == 8000
                    buf.append(packed // 65)
                    buf.extend(data)
            buf.extend(pattern)
    assert len(taken) == 38
    return bytes(buf)


def compressed():
    data = compile_graph()
    out = bytearray()
    for value, run in itertools.groupby(data):
        n = sum(1 for _ in run)
        if value in (0, 255):
            while n > 0:
                out.extend((value, min(n, 255)))
                n -= 255
        else:
            out.extend(bytes([value]) * n)
    cursor = iter(out)
    assert b''.join(bytes([v]) * (next(cursor) if v in (0, 255) else 1) for v in cursor) == data
    return bytes(out), len(data)


if __name__ == '__main__':
    b, n = compressed()
    (root / 'build/mix.bin').write_bytes(b)
    (root / 'build/Mix.hpp').write_text(f'#pragma once\nconstexpr int graphSize={n};\n')
    print('Graph:', n, 'bytes,', len(b), 'after RLE')
