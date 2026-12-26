// Geometry recipes are emitted in dependency order. Expand clones into three
// compact primitives (mesh, matrix, surface), then submit one buffer per draw.
// Original project math by Conspiracy. See license.txt.
#include "Geometry.hpp"
#ifdef CT_TRACE
#include <cstdio>
#include <arm_acle.h>

namespace ct {
unsigned sum32(const void *b, int size) {
    const u8 *p = (const u8 *)b;
    unsigned t = 0;
    while (size >= 8) {
        t = __crc32cd(t, get<uint64_t>(p));
        p += 8;
        size -= 8;
    }
    while (size-- > 0) t = __crc32cb(t, *p++);
    return t;
}
} // namespace ct
#endif
namespace ct {
Span models[40][2];

namespace {
struct TileUV {
    u8 flags, x, y;

    UV eval(UV a) const {
        float u = (a.x * x + 0.f) * (flags & 1 ? -1 : 1), v = a.y * y + 0.f;
        return (flags & 4) ? UV{v, u} : UV{u, v};
    }
};

struct Point {
    Vec pos, world, normal;
    int cached;
};

struct Face {
    int v[3];
    UV uv[3];
    Vec normal;
    bool smooth;
};

struct Shape {
    Point *points;
    Face *faces;
    int np, nf;
    Matrix matrix;
    Skin skin;
    u8 env, write, type;
    TileUV tiling;
    const u8 *args;

    void point(Vec p) { points[np++].pos = p; }

    void tri(int a, int b, int c, UV u, UV v, UV w, bool smooth = true) {
        faces[nf++] = {{a, b, c}, {u, v, w}, {}, smooth};
    }

    void quad(int a, int b, int c, int d, float x0, float y0, float x1, float y1, bool smooth = true) {
        tri(a, b, c, {x0, y0}, {x1, y0}, {x1, y1}, smooth);
        tri(a, c, d, {x0, y0}, {x1, y1}, {x0, y1}, smooth);
    }

    void generate(Shape *group);
    void normals(const Matrix *transform);
    void deform(Reader &);
    void subdivide(int op, bool split);
};

constexpr float PI = 3.1415f;

static Vec circle(int i, int n) {
    float a = i / float(n) * 360.f * PI / 180.f;
    return {cosf(a) * .5f, 0, -sinf(a) * .5f};
}

void Shape::generate(Shape *group) {
    int a = args[0], b = args[1];
    switch (type) {
        case 0: {
            static constexpr signed char vertices[][3] = {
                {-1, -1, -1}, {1, -1, -1}, {1, 1, -1},  {-1, 1, -1}, {0, 0, -1}, {1, -1, 1}, {1, 1, 1},
                {1, 0, 0},    {-1, 1, 1},  {-1, -1, 1}, {0, 0, 1},   {-1, 0, 0}, {0, -1, 0}, {0, 1, 0}};
            static constexpr u8 sides[][5] = {{0, 1, 2, 3, 4},  {1, 5, 6, 2, 7},  {5, 9, 8, 6, 10},
                                              {9, 0, 3, 8, 11}, {9, 5, 1, 0, 12}, {3, 2, 6, 8, 13}};
            for (auto &v : vertices) point({v[0] * .5f, v[1] * .5f, v[2] * .5f});
            for (auto &s : sides)
                for (int i = 0; i < 4; i++) {
                    auto corner = [](int k) { return UV{float(((k + 1) & 2) != 0), float((k & 2) != 0)}; };
                    tri(s[i], s[(i + 1) & 3], s[4], corner(i), corner(i + 1), {.5f, .5f}, false);
                }
            break;
        }
        case 1: {
            point({0, -.5f, 0});
            point({0, .5f, 0});
            for (int i = 1; i < a - 1; i++) {
                float f = (i / float(a - 1) * 180 - 90) * PI / 180.f;
                for (int j = 0; j < b; j++) {
                    auto v = circle(j, b) * cosf(f);
                    v.y = sinf(f) * .5f;
                    point(v);
                }
            }
            for (int i = 0; i < a - 1; i++)
                for (int j = 0; j < b; j++) {
                    int s = (i - 1) * b + 2, x = s + j, y = s + (j + 1) % b;
                    float u = i / float(a), v = j / float(b), du = (i + 1) / float(a),
                          dv = (j + 1) / float(b);
                    if (!i)
                        tri(y + b, 0, x + b, {du, dv}, {0, dv}, {du, v});
                    else if (i == a - 2)
                        tri(x, 1, y, {u, v}, {1, dv}, {u, dv});
                    else
                        quad(x, x + b, y + b, y, u, v, du, dv);
                }
            break;
        }
        case 2:
        case 3: {
            bool cone = type == 3;
            float h = cone ? .5f : -.5f;
            point({0, h, 0});
            point({0, -h, 0});
            for (int j = 0; j <= (cone ? 0 : b); j++)
                for (int i = 0; i < a; i++) {
                    auto v = circle(i, a);
                    v.y = cone ? -.5f : -.5f + j / float(b);
                    point(v);
                }
            for (int i = 0; i < a; i++) {
                int x = i + 2, y = (i + 1) % a + 2;
                auto cap = [&](int j) {
                    Vec v = circle(j, a);
                    return UV{.5f - v.z, .5f + v.x};
                };
                if (cone) {
                    auto coord = [&](int j) {
                        Vec v = points[j].pos;
                        return UV{v.x + .5f, .5f - v.z};
                    };
                    tri(x, 0, y, coord(x), {.5f, .5f}, coord(y));
                } else {
                    tri(0, x, y, {.5f, .5f}, cap(i), cap(i + 1), false);
                    tri(x + a * b, 1, y + a * b, cap(i), {.5f, .5f}, cap(i + 1), false);
                    for (int j = 0; j < b; j++, x += a, y += a) {
                        float t = i / float(a), r = (i + 1) / float(a), v = j / float(b),
                              w = (j + 1) / float(b);
                        tri(y, x, y + a, {r, v}, {t, v}, {r, w});
                        tri(y + a, x, x + a, {r, w}, {t, v}, {t, w});
                    }
                }
            }
            break;
        }
        case 4: {
            for (int i = 0; i <= a; i++)
                for (int j = 0; j <= b; j++) point({i / float(a) - .5f, 0, j / float(b) - .5f});
            for (int i = 0; i < a; i++)
                for (int j = 0; j < b; j++) {
                    int k = i * (b + 1) + j;
                    quad(k, k + b + 1, k + b + 2, k + 1, i / float(a), j / float(b), (i + 1) / float(a),
                         (j + 1) / float(b), false);
                }
            break;
        }
        case 5:
            for (int i = -1; i <= a; i++) {
                float t = i / float(a - 1) * get<u16>(args + 1) * PI / 180.f;
                point({.5f * cosf(t), 0, .5f * sinf(t)});
            }
            break;
        case 7: {
            auto &path = group[a], &profile = group[b];
            int n = path.np - 2, m = profile.np - 2;
            int rows = n - (get<u16>(path.args + 1) == 360), cols = m - (get<u16>(profile.args + 1) == 360);
            auto pos = [](Shape &s, int i) { return s.matrix.point(s.points[i].pos); };
            for (int i = 1; i <= rows; i++) {
                Vec u = pos(path, i - 1), v = pos(path, i), w = pos(path, i + 1);
                Vec f = unit(unit(v - u) + unit(w - u)), x = cross({0, 1, 0}, f), y = cross(x, f);
                for (int j = 1; j <= cols; j++) {
                    Vec q = pos(profile, j);
                    point(x * q.x + y * q.z + v);
                }
            }
            for (int i = 0; i < m - 1; i++)
                for (int j = 0; j < n - 1; j++) {
                    int x = (i + 1) % cols, y = (j + 1) % rows * cols;
                    quad(j * cols + i, j * cols + x, y + x, y + i, i / float(m - 1), j / float(n - 1),
                         (i + 1) / float(m - 1), (j + 1) / float(n - 1));
                }
        }
    }
}

void Shape::normals(const Matrix *transform) {
    for (int i = 0; i < np; i++) {
        auto &p = points[i];
        p.normal = {};
        p.cached = -1;
        p.world = transform ? transform->point(p.pos) : p.pos;
    }
    for (int i = 0; i < nf; i++) {
        auto &f = faces[i];
        Vec a = points[f.v[0]].world;
        Vec n = cross(points[f.v[2]].world - a, points[f.v[1]].world - a);
        for (int v : f.v) points[v].normal = points[v].normal + n;
        f.normal = unit(n);
    }
    for (int i = 0; i < np; i++) points[i].normal = unit(points[i].normal);
}

void Shape::deform(Reader &r) {
    int ch = r.byte(), id = r.byte(), width = id == 17 ? 256 : 512;
    auto uv = r.read<TileUV>();
    Vec scale = {r.real(), r.real(), r.real()};

    struct Sample {
        float sum[4];
        int count;
    };

    auto weights = (Sample *)calloc(np, sizeof(Sample));
    for (int i = 0; i < nf; i++)
        for (int j = 0; j < 3; j++) {
            auto &w = weights[faces[i].v[j]];
            auto t = uv.eval(faces[i].uv[j]);
            int x = int(t.x * width) & (width - 1), y = int(t.y * width) & (width - 1);
            Color c{maps[id][y * width + x]};
            for (int k = 0; k < 4; k++) w.sum[k] += c.ch[k] / 255.f;
            w.count++;
        }
    for (int i = 0; i < np; i++) {
        auto &w = weights[i];
        for (auto &q : w.sum) q /= w.count;
        float t = ch == 4 ? (w.sum[0] + w.sum[1] + w.sum[2]) / 3 : w.sum[ch];
        auto &p = points[i].pos;
        Vec v = scale * t;
        p = {p.x * (v.x + 1), p.y * (v.y + 1), p.z * (v.z + 1)};
    }
    free(weights);
}

// Only subdivided models need adjacency. Look up each unordered edge within
// its endpoint's short ring. Both edge numbering and winding affect the
// floating point sum in the modified butterfly scheme.
struct Ring {
    int n, neighbor[16], edge[16];

    int find(int v) const {
        int i = 0;
        while (i < n && neighbor[i] != v) ++i;
        return i;
    }

    void add(int v, int e) {
#ifdef CT_TRACE
        if (n == 16) abort();
#endif
        neighbor[n] = v;
        edge[n++] = e;
    }
};

static float weights[17][16];

static void initWeights() {
    for (int n = 3; n <= 16; n++)
        for (int j = 0; j < n; j++) {
            float w = (.25f + cosf(2 * PI * j / n) + .5f * cosf(4 * PI * j / n)) / n;
            if (n == 3) w = (j ? -1.f : 5.f) / 12;
            if (n == 4) w = j == 0 ? .375f : j == 2 ? -.125f : 0;
            if (n == 6) w = j == 0 ? .5f : j == 3 ? 0 : (j & 1 ? .0625f : -.0625f);
            weights[n][j] = w;
        }
}

void Shape::subdivide(int op, bool split) {
    struct Edge {
        int a, b;
    };

    struct Sides {
        int ab, ac, bc;
    };

    auto rings = (Ring *)calloc(np, sizeof(Ring));
    auto edges = (Edge *)malloc(3 * nf * sizeof(Edge));
    auto sides = (Sides *)malloc(nf * sizeof(Sides));
    int total = 0;
    auto link = [&](int a, int b) {
        auto &r = rings[a];
        int k = r.find(b);
        if (k < r.n) return r.edge[k];
        edges[total] = {std::min(a, b), std::max(a, b)};
        r.add(b, total);
        rings[b].add(a, total);
        return total++;
    };
    for (int i = 0; i < nf; i++) {
        int j = split ? ((i % 4 == 3) ? nf / 4 - 1 - i / 4 : nf / 4 + (i / 4) * 3 + i % 4) : i;
        auto v = faces[j].v;
        sides[j] = {link(v[0], v[1]), link(v[0], v[2]), link(v[1], v[2])};
    }
    if (op == 3) {
        for (int i = 0; i < np; i++) {
            auto &r = rings[i];
            Vec a = points[i].pos * 2;
            for (int k = 0; k < r.n; k++) a = a + points[r.neighbor[k]].pos;
            points[i].world = a * (1.f / (r.n + 2));
        }
        for (int i = 0; i < np; i++) points[i].pos = points[i].world;
    } else {
        if (op == 2) {
            normals(nullptr);
            for (int i = 0; i < np; i++) {
                auto &r = rings[i];
                Vec normal = points[i].normal;
                auto tangent = [&](int k) {
                    Vec a = points[r.neighbor[k]].pos - points[i].pos;
                    return unit(a - normal * dot(a, normal));
                };
                Vec ref = tangent(0);
                float angle[16] = {};
                for (int k = 1; k < r.n; k++) {
                    Vec v = tangent(k);
                    float a = acosf(std::clamp(dot(v, ref), -1.f, 1.f)) * 180.f / PI;
                    angle[k] = dot(cross(v, ref), normal) < 0 ? 360 - a : a;
                }
                for (int k = 0; k < r.n; k++) {
                    int next = k;
                    for (int h = k + 1; h < r.n; h++)
                        if (angle[h] <= angle[next]) next = h;
                    std::swap(angle[k], angle[next]);
                    std::swap(r.neighbor[k], r.neighbor[next]);
                }
            }
        }
        for (int j = total - 1; j >= 0; j--) {
            auto [a, b] = edges[j];
            Vec q = {};
            if (op == 1)
                q = (points[a].pos + points[b].pos) * .5f;
            else {
                auto add = [&](int i, int other) {
                    auto &r = rings[i];
                    int start = r.find(other);
                    for (int k = 0; k < r.n; k++) {
                        int v = r.neighbor[(k + start) % r.n];
                        q = q + points[v].pos * weights[r.n][k];
                    }
                    if (r.n != 6) q = q + points[i].pos * .75f;
                };
                bool x = rings[a].n == 6, y = rings[b].n == 6;
                if (!x || y) add(a, b);
                if (!y || x) add(b, a);
                if (!x && !y) q = q * .5f;
            }
            point(q);
        }
        for (int i = nf - 1; i >= 0; i--) {
            Face &f = faces[i];
            auto s = sides[i];
            int d = np - 1 - s.ab, e = np - 1 - s.ac, g = np - 1 - s.bc;
            auto u = f.uv[0], v = f.uv[1], w = f.uv[2], a = u.mid(v), b = u.mid(w), c = v.mid(w);
            bool smooth = op == 2 || f.smooth;
            tri(f.v[0], d, e, u, a, b, smooth);
            tri(f.v[1], g, d, v, c, a, smooth);
            tri(f.v[2], e, g, w, b, c, smooth);
            f = {{d, g, e}, {a, c, b}, {}, smooth};
        }
    }
    free(rings);
    free(edges);
    free(sides);
}

struct Instance {
    Shape *obj;
    Matrix placement;
    int key, ordinal;
    bool reflect;
};

static void expand(Shape *group, Shape &s, const Matrix &placement, Instance *list, int &n) {
    if (s.type == 11) {
        for (int i = 0; i < s.args[0]; i++) {
            Shape &child = group[s.args[i + 1]];
            expand(group, child, placement * child.matrix, list, n);
        }
    } else {
        for (int e = 0; e <= int(s.env != 0); e++) {
            int k = (!s.write << 8) | (e << 7) | s.skin.tex;
            list[n] = {&s, placement, k, n, bool(e)};
            ++n;
        }
    }
}

static int compare(const void *p, const void *q) {
    const auto &a = *(const Instance *)p, &b = *(const Instance *)q;
    // The reference sorter uses the cull flag when material keys tie.
    // These ties matter for transparent clones and the feedback passes.
    return a.key != b.key ? a.key - b.key : int(a.obj->skin.flags & Cull);
}

struct Workspace {
    Shape group[32];
    Point points[12000];
    Face faces[24000];
    Instance instances[5300];
    Vertex vertices[270000];
    u32 indices[270000];
};
} // namespace

void buildModels(const u8 *stream) {
    Reader r{stream};
    auto *scratch = (Workspace *)calloc(1, sizeof(Workspace));
    initWeights();
    int total = 0;
    UV lastUV = {};
    for (int model = r.byte(); model > 0; model--) {
        int id = r.byte(), count = r.byte();
        auto group = scratch->group;
        auto list = scratch->instances;
        auto points = scratch->points;
        auto faces = scratch->faces;
        int n = 0;
        for (int k = 0; k < count; k++) {
            auto &s = group[k];
            s = {};
            s.type = r.byte();
            int flags = r.byte();
            s.matrix = Matrix::identity();
            for (int col = 0; col < 4; col++)
                if (flags & (col < 3 ? 4 : 8))
                    for (int row = 0; row < 3; row++) s.matrix.m[row][col] = r.real();
            if (s.type == 11) {
                s.args = r.p;
                r.p += 1 + *r.p;
            } else {
                s.write = r.byte();
                s.skin.tex = r.byte();
                s.env = r.byte();
                s.skin.blend = r.byte();
                s.skin.alpha = r.byte();
                s.skin.flags = (flags & Cull) | (r.byte() * Inherit);
                s.skin.color = r.read<Color>();
                s.tiling = r.read<TileUV>();
                s.args = r.p;
                r.p += 3;
                s.points = points;
                s.faces = faces;
                s.generate(group);
                bool split = false;
                for (int j = r.byte(); j > 0; j--) {
                    int mod = r.byte();
                    if (!mod)
                        s.deform(r);
                    else
                        for (int times = r.byte(); times > 0; times--) {
                            s.subdivide(mod, split);
                            split = true;
                        }
                }
                points += s.np;
                faces += s.nf;
                for (int j = 0; j < s.nf; j++)
                    for (auto &t : s.faces[j].uv) t = s.tiling.eval(t);
            }
            expand(group, s, s.matrix, list, n);
        }
        qsort(list, n, sizeof(Instance), compare);
        for (int pass = 1, i = 0; pass >= 0; pass--) {
            auto &range = models[id][pass];
            range.first = total;
            Skin prev = {};
            int size = 0, count = 0;
            auto flush = [&]() {
                if (size) {
                    storeMesh(prev, scratch->vertices, size, scratch->indices, count);
                    ++total;
                    size = count = 0;
                }
            };
            for (; i < n && list[i].obj->write == pass; i++) {
                auto &inst = list[i];
                auto &s = *inst.obj;
                Skin look = s.skin;
                if (look.flags & Inherit) look.color.word = 0;
                if (inst.reflect) {
                    look.tex = s.env;
                    look.flags |= Reflect;
                    look.blend = 0x11;
                }
                if (memcmp(&prev, &look, sizeof(Skin))) {
                    flush();
                    prev = look;
                }
                s.normals(&inst.placement);
#ifdef CT_TRACE
                auto matrixSum = sum32(&inst.placement, 64);
                fprintf(stderr, "order %d %d %d %d %08x\n", id, i, inst.ordinal, int(inst.reflect),
                        matrixSum);
                unsigned sums[5] = {};
                for (int j = 0; j < s.np; j++) {
                    auto &v = s.points[j];
                    sums[0] ^= sum32(&v.pos, 12);
                    sums[1] ^= sum32(&v.world, 12);
                    sums[2] ^= sum32(&v.normal, 12);
                }
                for (int j = 0; j < s.nf; j++) {
                    auto &f = s.faces[j];
                    sums[3] ^= sum32(&f.uv, 24);
                    sums[4] ^= sum32(&f.normal, 12);
                }
                fprintf(stderr, "stats %d %d %d %d %08x %08x %08x %08x %08x\n", id, i, s.np, s.nf, sums[0],
                        sums[1], sums[2], sums[3], sums[4]);
#endif
                for (int j = 0; j < s.nf; j++) {
                    auto &f = s.faces[j];
                    for (int k = 0; k < 3; k++) {
                        auto &v = s.points[f.v[k]];
                        if (s.skin.tex) lastUV = f.uv[k];
                        // Reuse a point only if its normal and UV also match.
                        // This keeps hard edges, texture seams and draw order.
                        Vertex a = {v.world, lastUV, {f.smooth ? v.normal : f.normal}};
                        if (v.cached < 0 || memcmp(&a, &scratch->vertices[v.cached], sizeof a)) {
                            v.cached = size;
                            scratch->vertices[size++] = a;
                        }
                        scratch->indices[count++] = v.cached;
                    }
                }
            }
            flush();
            range.end = total;
        }
    }
    free(scratch);
    for (auto &m : maps) free(m);
}
} // namespace ct
