"""Resolve project IDs, tile flags and geometry dependencies off the playback path."""

from scene import *


def models(r):
    # Positions and rotations use the high half of a little-endian float.
    assert r.at == 7119 and r.u8() == 0
    n = r.u8()
    assert n == 38
    scenes = {}
    for i in range(n):
        key, inherit = r.take(2)
        objects = []
        ids = {}

        def ref(num):
            return ids[num]

        def mat():
            f = r.u8()
            return (f, r.take(18 * bool(f & 4) + 6 * bool(f & 8)))

        def uv(flags):
            return bytes(
                (flags >> 2 & 7, *(r.u8() if flags & (1 << (24 + k)) else int(k < 2) for k in range(4)))
            )

        for a in range(r.word()):
            kind = r.u8()
            if kind in (101, 102, 103):
                objects[ref(r.word())]['mods'].append((kind, r.u8()))
                continue
            if kind == 100:
                flags = r.number()
                t = uv(flags)
                k = ref(r.word())
                transform, channel, group = r.take(3)
                m = group * 8 + ((flags >> 15) & 7) + 1
                sel = r.take(3)
                assert not sel[0]
                v = r.take(8 if transform == 1 else 6)
                objects[k]['mods'].append((100, transform, channel, m, t, v))
                continue
            oid = r.word()
            if kind == 11:
                f, m = mat()
                children = bytes(ref(r.word()) for j in range(r.u8()))
                obj = dict(kind=kind, oid=oid, f=f, m=m, kids=children)
            else:
                flags = r.number()
                f = r.u8()
                alpha = r.u8()
                m = r.take(18 * bool(f & 4) + 6 * bool(f & 8))
                t = uv(flags)
                # This project uses the original runtime's zero vertical offset for base UVs.
                t = t[:4] + b'\0'
                col = bytes(r.u8() if flags & (1 << (28 + k)) else 255 for k in range(4))
                tex = 1 + 8 * r.u8() + (flags >> 15 & 7) if flags & 0x4000 else 0
                env = 1 + 8 * r.u8() + (flags >> 19 & 7) if flags & (1 << 18) else 0
                if kind == 7:
                    f &= ~1
                    params = bytes([ref(r.word()), ref(r.word())])
                else:
                    params = r.take({0: 0, 1: 2, 2: 3, 3: 3, 4: 2, 5: 3}[kind])
                assert not flags & 1 or kind == 5, (key, kind, flags, r.at)
                obj = dict(
                    kind=kind,
                    oid=oid,
                    f=f,
                    m=m,
                    alpha=alpha,
                    uv=t,
                    c=col,
                    tex=tex,
                    env=env,
                    params=params,
                    inverted=flags >> 1 & 1,
                    z=flags >> 5 & 1,
                    shading=flags >> 22 & 3,
                    blend=(flags >> 7 & 127),
                    mods=[],
                )
            ids.setdefault(oid, len(objects))
            objects.append(obj)
        scenes[key] = (inherit, objects)
    assert r.at == 12120
    return scenes


def read():
    r = project()
    textures(r)
    return models(r)


# Output layout uses Metal blend factors and direct texture indices. No object
# lookup or editor-only selection and shading state is needed at run time.
SRC = (0, 1, 6, 7, 8, 9, 4, 5, 10)
DST = (0, 1, 2, 3, 8, 9, 4, 5)


def blend(k):
    return SRC[k & 15] | DST[k >> 4] << 4


def geometry(r):
    scenes = models(r)
    out = bytearray([len(scenes)])
    for key, (inherit, objs) in scenes.items():
        assert len(objs) <= 32 and key < 40
        out.extend([key, len(objs)])
        for o in objs:
            k = o['kind']
            flags = o['f'] & 15
            out.extend([k, flags])
            out += o['m']
            if k == 11:
                out.append(len(o['kids']))
                out += o['kids']
                continue
            assert flags & 2 and not o['inverted'] and not o['shading']
            assert o['uv'][3:] == b'\0\0'
            assert not o['uv'][0] & 2
            params = o['params']
            # Degrees are stored as 16 bits only on arcs. The fixed cylinder is capped.
            if k == 2:
                assert params == bytes([12, 12, 1])
            if k == 3:
                assert params == bytes([50, 0, 1])
            if k == 4:
                assert params[0] == params[1]
            out.extend([o['z'], o['tex'], o['env'], blend(o['blend']), o['alpha'], inherit])
            out += o['c']
            out += o['uv'][:3]
            out += params.ljust(3, b'\0')
            out.append(len(o['mods']))
            for mod in o['mods']:
                if mod[0] == 100:
                    _, op, c, tex, t, value = mod
                    assert op == 0 and c in (0, 3, 4) and t[3:] == b'\0\0'
                    assert not t[0] & 2
                    out.extend([0, c, tex])
                    out += t[:3]
                    out += value
                else:
                    out.extend([mod[0] - 100, mod[1]])
    return out


if __name__ == '__main__':
    r = project()
    textures(r)
    (ROOT / 'build/mesh.bin').write_bytes(geometry(r))
