"""Compile world hierarchies and animation banks for the fixed scene."""

from meshes import *
from collections import Counter


def worlds(r):
    assert r.at == 12120
    result = {}

    def curve(short=False):
        count, kind = r.take(2)
        pts = [(r.word(), r.u8() if short else r.word()) for _ in range(count)]
        return (kind, tuple(pts)) if pts else None

    for i in range(r.u8()):
        key = r.word()
        fog = r.take(8) if r.u8() else None
        lights = []
        if r.u8():
            for j in range(r.u8()):
                idx, kind = r.take(2)
                rgb = r.take(6)
                pos = r.take(8)
                atten = r.take(6) if any(pos[6:]) else None
                cutoff = r.word()
                spot = None if cutoff == 0x4334 else r.take(8)
                lights.append((idx, kind, rgb, pos, atten, cutoff, spot))
        cam, cap = r.take(2)
        cameras = {}
        for j in range(cam):
            cid = r.u8()
            cameras[cid] = [curve() for _ in range(8)]
        anim, cap = r.take(2)
        nodes = []
        for j in range(r.word()):
            oid, parent, ty, target, flags = struct.unpack('<HhBbI', r.take(10))
            tex = 1 + 8 * r.u8() + ((flags >> 16) & 7) if flags & 32768 else 0
            pose = [
                r.word() if flags & (1 << min(6, k)) else (0x3F80 if k in (3, 4, 5, 6) else 0)
                for k in range(10)
            ]
            emitter = ty in (3, 4, 5)
            fx = r.take(46 if emitter else 4 if ty >= 6 else 0)
            actions = []
            for _ in range(anim):
                size = [curve(), curve()] if emitter else [None, None]
                curves = [curve(k == 14) for k in range(16)]
                actions.append(curves + size)
            nodes.append(
                dict(
                    oid=oid,
                    parent=parent,
                    ty=ty,
                    target=target,
                    flags=flags,
                    tex=tex,
                    pose=pose,
                    fx=fx,
                    actions=actions,
                )
            )
        ids = r.take(anim)
        result[key] = (fog, lights, cameras, nodes, ids)
    assert r.at == 25387, r.at
    return result


def read_worlds():
    r = project()
    textures(r)
    models(r)
    return worlds(r)


if __name__ == '__main__':
    seen = Counter()
    tracks = Counter()
    types = Counter()
    for k, (fog, lights, cam, nodes, ids) in read_worlds().items():
        print(
            k,
            'fog',
            int(bool(fog)),
            'lights',
            [(l[0], l[1], l[-2]) for l in lights],
            'cam',
            list(cam),
            'anim',
            list(ids),
            'nodes',
            Counter(o['ty'] for o in nodes),
        )
        for o in nodes:
            if o['fx']:
                print(' fx', k, o['ty'], o['tex'], hex(o['flags']), o['fx'][:11].hex(), o['fx'][-1])
            for curves in o['actions']:
                for j, c in enumerate(curves):
                    if c:
                        tracks[j, c[0]] += 1
                        if 10 <= j <= 13:
                            types[len(c[1])] += 1
                        seen[c] += 1
        for a in cam.values():
            seen.update(a)
    print('curves', len(seen), sum(seen.values()), 'quat keys', types, tracks)


def world_stream(r):
    scene = worlds(r)
    out = bytearray()
    assert set(scene) == set(range(17))
    # 488 curves reuse just 29 combinations of interpolation and key times.
    # Keep the exact 16-bit source values. Reserve offset zero for no curve.
    bank = bytearray([0])
    offsets = {}
    links = bytearray()
    values = bytearray()

    def curve(c):
        mode, keys = c
        assert mode in (0, 1, 3, 4, 6) and 1 <= len(keys) <= 15
        entry = bytes([len(keys) + (mode << 4)]) + b''.join(struct.pack('<H', t) for t, y in keys)
        if entry not in offsets:
            offsets[entry] = len(bank)
            bank.extend(entry)
        links.append(offsets[entry])
        values.extend(b''.join(struct.pack('<H', y) for t, y in keys))

    for group in range(17):
        fog, lights, cameras, nodes, ids = scene[group]
        assert (
            not fog
            and len(lights) <= 2
            and list(ids) == list(range(len(ids)))
            and 1 <= len(ids) <= 2
            and len(nodes) <= 20
        )
        out.extend([len(lights), len(cameras), len(nodes), len(ids)])
        for j, (idx, kind, rgb, pos, atten, cut, spot) in enumerate(lights):
            assert idx == j and not kind and pos[-2:] == b'\0\0' and not atten and cut == 0x4334 and not spot
            out += rgb + pos[:6]
        for key, a in cameras.items():
            assert key < 12
            out.append(key)
            for c in a:
                curve(c)
        for node in nodes:
            ty, flags = node['ty'], node['flags']
            assert node['parent'] == -1 and ty in (1, 2, 3, 4, 8)
            out.extend([ty, node['target'] & 255])
            out += struct.pack('<10H', *node['pose'])
            fx = node['fx']
            if ty in (3, 4):
                age, variance, rate, limit, fixed, z, alpha = struct.unpack('<4H3B', fx[:11])
                assert limit == 2000 and not variance and not fixed and not alpha
                assert ((flags >> 19) & 3) in (1, 2) and ((flags >> 19) & 1) == (not node['tex'])
                assert fx[15] == fx[35] == fx[36] == 0
                assert fx[16:20] == bytes([255, 255, 255, 0])
                tail = ((flags >> 26) & 15) + 1 if (flags >> 19) & 1 else 0
                if tail:
                    assert ((flags >> 22) & 15) == 4
                assert age < 256
                out.extend([age, tail, z, node['tex'], blend((flags >> 8) & 127), fx[45]])
                out += fx[4:6] + fx[11:15] + fx[20:21] + fx[21:23] + fx[25:35] + fx[37:45]
            elif ty == 8:
                out += fx
            for a in node['actions']:
                if a[10]:
                    assert all([q[0] for q in c[1]] == [q[0] for q in a[10][1]] for c in a[10:14])
                assert not a[14] or a[14] == (0, ((0, 0),))
                assert not a[16]
                for i, c in enumerate(a):
                    if c and i != 14:
                        out.append(i)
                        curve(c)
                out.append(255)
    assert len(offsets) == 29 and (len(links), len(bank), len(values)) == (488, 192, 1920)
    return bytes(links + bank + values + out)
