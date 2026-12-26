// A world contains cameras, two passes over fixed models and its emitters.
// Curves point into the compact read-only stream. Empty channels use no keys.
#include "View.hpp"

namespace ct {
Random rng;

namespace {
constexpr float pi = 3.1415f;

struct Quaternion {
    float w, x, y, z;

    Quaternion normalized() const {
        float d = sqrtf(x * x + y * y + z * z + w * w);
        if (!(d > 0)) return {1, 0, 0, 0};
        float s = 1.f / d;
        return {w * s, x * s, y * s, z * s};
    }
};

static Quaternion slerp(Quaternion a, Quaternion b, float t) {
    float theta = acosf(std::clamp(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z, -1.f, 1.f));
    float x = 1 - t, y = t;
    if (theta >= 1.f) {
        x = sinf(x * theta) / sinf(theta);
        y = sinf(y * theta) / sinf(theta);
    }
    // Interpolate the two weighted quaternions at single precision.
    {
#pragma clang fp contract(off)
        return Quaternion{a.w * x + b.w * y, a.x * x + b.x * y, a.y * x + b.y * y, a.z * x + b.z * y}
            .normalized();
    }
}

// Shared key times, with zero reserved for a missing channel. Value
// offsets fit in 16 bits. Every curve can be looked up without allocation.
const u8 *keys, *values;

struct Curve {
    u8 p;
    u16 start;

    int count() const { return keys[p] & 15; }

    float at(int i) const { return Reader{keys + p + 1 + 2 * i}.real(); }

    float value(int i) const { return Reader{values + start + 2 * i}.real(); }

    int left(float t) const {
        int i = 0;
        while (i < count() && at(i) < t) i++;
        return i - 1;
    }

    float eval(float time) const {
        int kind = keys[p] >> 4;
        if (kind == 6) {
            float a = at(0), b = at(1);
            float f = time < a   ? mix(0, value(0), time / a)
                      : time > b ? mix(value(1), 0, (time - b) / (1 - b))
                                 : mix(value(0), value(1), (time - a) / (b - a));
            float u = time / at(2) / pi;
            u -= floorf(u);
            return f * (u < .5f ? 4 * u - 1 : 1 - 4 * (u - .5f));
        }
        int i = left(time);
        if (i < 0) return value(0);
        if (i == count() - 1) return value(i);
        float t = (time - at(i)) / (at(i + 1) - at(i)), b = value(i), c = value(i + 1);
        if (kind == 1) return mix(b, c, t);
        float a = value(i ? i - 1 : 0), d = value(std::min(count() - 1, i + 2));
        if (kind == 3) {
            float t2 = t * t, t3 = t * t * t;
            float p = t3 / 6, q = (1 + 3 * t + 3 * t2 - 3 * t3) / 6, r = (4 - 6 * t2 + 3 * t3) / 6,
                  s = (1 - 3 * t + 3 * t2 - t3) / 6;
            return a * s + b * r + c * q + d * p;
        }
        float P = -a + 3 * b - 3 * c + d, Q = 2 * a - 5 * b + 4 * c - d, R = -a + c;
        return (P * t * t * t + Q * t * t + R * t + 2 * b) * .5f;
    }
};

static Quaternion orientation(Curve *c, float time) {
    int n = c->count(), i = c->left(time);
    auto key = [&](int k) { return Quaternion{c[0].value(k), c[1].value(k), c[2].value(k), c[3].value(k)}; };
    if (i < 0 || i == n - 1) return key(std::max(i, 0));
    float t = (time - c->at(i)) / (c->at(i + 1) - c->at(i));
    auto tangent = [&](int k, int side) {
        auto q = key(k);
        if (!k || k == n - 1) return slerp(q, key(k ? k - 1 : 1), 1 / 3.f);
        auto a = slerp(q, key(k - 1), -1 / 3.f), b = slerp(q, key(k + 1), 1 / 3.f);
        return slerp(q, slerp(a, b, .5f), side);
    };
    Quaternion q[] = {key(i).normalized(), tangent(i, 1).normalized(), tangent(i + 1, -1).normalized(),
                      key(i + 1).normalized()};
    for (int j = 3; j; j--)
        for (int k = 0; k < j; k++) q[k] = slerp(q[k], q[k + 1], t);
    return q[0].normalized();
}

static Matrix pose(const float *a) {
    float s = a[6], x = a[7], y = a[8], z = a[9];
    Matrix m = {{{1 - 2 * y * y - 2 * z * z, 2 * x * y + 2 * s * z, 2 * x * z - 2 * s * y, a[0]},
                 {2 * x * y - 2 * s * z, 1 - 2 * x * x - 2 * z * z, 2 * y * z + 2 * s * x, a[1]},
                 {2 * x * z + 2 * s * y, 2 * y * z - 2 * s * x, 1 - 2 * x * x - 2 * y * y, a[2]},
                 {0, 0, 0, 1}}};
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) m.m[i][k] *= a[3 + k];
    return m;
}

static Matrix rotation(Vec axis, float angle) {
    // Preserve both rounding points in the original Rodrigues construction.
#pragma clang fp contract(off)
    Matrix m = Matrix::identity();
    if (axis.x == 0 && axis.y == 0 && axis.z == 0) return m;
    Vec v = unit(axis);
    float a[] = {v.x, v.y, v.z}, c = cosf(angle), s = sinf(angle);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            float b = m.m[i][j] * c + (a[i] * a[j]) * (1 - c);
            if (i != j) b += ((i + 1) % 3 == j ? -a[3 - i - j] : a[3 - i - j]) * s;
            m.m[i][j] = b;
        }
    return m;
}

struct Particle {
    Vec pos, last, display, velocity;
    float angle, spin, size;
    int life, head;
};

struct Emitter {
    int life, tail, z, texture, blend, randomRotation;
    float rate;
    Color color;
    int sizeSpread;
    float radius, size, spin, spinSpread, fade, speed, cone;
    Vec direction;

    struct State {
        int used, time;
        float credit;
        Particle *p;
        Vec *history;
    } state, initial;
};

struct Node {
    int type, target;
    Curve action[2][18];
    float channel[16];
    Matrix local;
    Emitter *fx;
    float gravity;
    bool directional;
};

struct World {
    Light lights[2];
    int lightCount;
    Curve cameras[12][8];
    Node nodes[20];
    int count;
    void animate(int anim, float t, bool simulation);
    void step(int ms, bool reset);
    void render(int pass);
    void particles(Camera &cam, int action, const Matrix &);
};

World worlds[17];
Camera saved;
constexpr int limit = 2000;

static float randomFloat() {
    return rng.next() / 32767.f - .5f;
}

void World::animate(int anim, float t, bool simulation) {
    for (int i = 0; i < count; i++) {
        auto &n = nodes[i];
        auto c = n.action[anim];
        for (int k = simulation ? 4 : 0; k < 10; k++)
            if (c[k].p) n.channel[k] = c[k].eval(t);
        if (c[10].p) {
            auto q = orientation(c + 10, t);
            memcpy(n.channel + 10, &q, sizeof q);
        }
        if (!simulation && c[15].p) n.channel[15] = c[15].eval(t);
        n.local = pose(n.channel + 4);
    }
}

void World::render(int pass) {
    for (int i = 0; i < count; i++) {
        auto &n = nodes[i];
        if (n.type > 2) continue;
        push(n.local);
        if (n.type == 1) {
            Color color;
            for (int k = 0; k < 4; k++) color.ch[k] = clip(int(n.channel[k]));
            drawModel(models[n.target][pass], color, pass);
        } else {
            auto &child = worlds[n.target];
            float t = n.channel[15], frac = t - floorf(t);
            child.animate(0, frac ? frac : t, false);
            child.render(pass);
        }
        pop();
    }
}

void World::step(int ms, bool reset) {
    for (int i = 0; i < count; i++) {
        auto &node = nodes[i];
        if (!node.fx) continue;
        Emitter &e = *node.fx;
        auto &s = e.state;
        if (reset) s.time = ms;
        Vec dir = unit(e.direction);
        for (; s.time <= ms; s.time += 25) {
            if (e.life) s.credit += e.rate;
            for (; s.credit >= 1; s.credit -= 1) {
                int k = 0;
                while (k < s.used && s.p[k].life) k++;
                if (k == limit) { // Fallback for a completely full emitter.
                    k = 0;
                    for (int j = 1; j < limit; j++)
                        if (s.p[j].life < s.p[k].life) k = j;
                }
                s.used = std::max(s.used, k + 1);
                auto &p = s.p[k];
                p.life = e.life ? e.life : 1;
                // The fixed module has zero lifetime, color and speed variance.
                // Consume their random samples to keep independent emitters in sync.
                rng.next();
                p.angle = e.randomRotation ? (randomFloat() + .5f) * 360 : 0;
                p.spin = (randomFloat() + .5f) * e.spinSpread;
                p.size = e.size * (1 + (rng.next() / 32767.f * 2 - 1) * e.sizeSpread / 255.f);
                for (int j = 0; j < 3 + !!e.color.a; j++) rng.next();
                float z = randomFloat(), y = randomFloat(), x = randomFloat();
                Vec pos = {x, y, z};
                Vec helper = {randomFloat(), randomFloat(), randomFloat()};
                float angle = randomFloat() * e.cone * pi / 180.f / 2;
                dir = rotation(cross(unit(helper), dir), angle).point(dir);
                rng.next();
                p.velocity = dir * e.speed;
                if (node.type == 3) {
                    Vec a = unit(pos) * .5f;
                    auto scale = [&]() { return (randomFloat() + .5f) * (1 - e.radius) + e.radius; };
                    pos.x = a.x * scale();
                    pos.z = a.z * scale();
                    pos.y = a.y * scale();
                }
                p.pos = node.local.point(pos);
                p.head = 0;
                if (e.tail) std::fill_n(s.history + k * 5 * e.tail, 5 * e.tail, p.pos);
            }
            for (int k = 0; k < s.used; k++) {
                auto &p = s.p[k];
                if (!p.life) continue;
                for (int j = 0; j < count; j++)
                    if (nodes[j].type == 8) {
                        auto &g = nodes[j];
                        Vec center = {g.channel[4], g.channel[5], g.channel[6]};
                        Vec f = center - p.pos;
                        float d = sqrtf(dot(f, f));
                        p.velocity = p.velocity + (g.directional ? unit(center) * (g.gravity * .01f)
                                                                 : f * (g.gravity / (d * d * d) * .01f));
                    }
                p.last = p.pos;
                p.pos = p.pos + p.velocity;
                p.angle += e.spin + p.spin;
                if (e.tail) {
                    p.head = (p.head + 1) % (5 * e.tail);
                    s.history[k * 5 * e.tail + p.head] = p.pos;
                }
                if (e.life) p.life--;
            }
        }
        float t = std::min(1.f, (ms - (s.time - 25)) / 25.f);
        for (int k = 0; k < s.used; k++) s.p[k].display = s.p[k].last + (s.p[k].pos - s.p[k].last) * t;
    }
}

void World::particles(Camera &cam, int anim, const Matrix &parent) {
    for (int i = 0; i < count; i++) {
        auto &n = nodes[i];
        if (!n.fx) continue;
        auto &e = *n.fx;
        auto &s = e.state;
        auto curves = n.action[anim];
        Paint style = {e.texture, e.blend, e.z ? Write : Read};
        push(parent);
        if (e.tail) {
            // All trails have five points. Batch their four segments in one draw.
            int num = 0;
            for (int k = 0; k < s.used; k++)
                if (s.p[k].life) num++;
            Vertex *out = reserve(num * 8);
            for (int k = 0; k < s.used; k++) {
                auto &p = s.p[k];
                if (!p.life) continue;
                float age = 1 - p.life / float(e.life);
                Vertex prev = {};
                for (int j = 0; j < 5; j++) {
                    int index = (p.head + (5 - j) * e.tail) % (5 * e.tail);
                    Vertex v = {};
                    v.p = s.history[k * 5 * e.tail + index];
                    for (int c = 0; c < 4; c++) {
                        float f = mix(e.color.ch[c], c == 3 ? 0 : 255, age) / 255.f;
                        v.tint.ch[c] = u8(((1 - j / 5.f) * f) * 255.f + .0001f);
                    }
                    if (j) {
                        *out++ = prev;
                        *out++ = v;
                    }
                    prev = v;
                }
            }
            submit(style, num * 8, Lines);
        } else {
            Vec axis = cam.target - cam.eye, forward = unit(axis);

            struct Item {
                float z;
                int k;
                Vec pos;
            };

            Item list[limit];
            int num = 0;
            for (int k = 0; k < s.used; k++)
                if (s.p[k].life) {
                    Vec v = parent.point(s.p[k].display);
                    list[num++] = {dot(forward, v - cam.eye), k, v};
                }
            // Sort translucent sprites back to front. The two entries
            // remain equivalent whenever their depths are equal.
            qsort(list, num, sizeof(Item), [](const void *a, const void *b) {
                float x = static_cast<const Item *>(a)->z, y = static_cast<const Item *>(b)->z;
                return int(x < y) - int(x > y);
            });
            Vertex *out = reserve(num * 6);
            for (int j = 0; j < num; j++) {
                auto &item = list[j];
                auto &p = s.p[item.k];
                float age = e.life ? 1 - p.life / float(e.life) : 0;
                // Depth may be negative. Keep the original 16-bit product
                // explicitly, avoiding an out-of-range floating-to-byte cast.
                int fade = e.fade ? int(std::min(1.f, item.z / e.fade) * 255.f) : 255;
                Color color;
                for (int c = 0; c < 4; c++) {
                    float f = curves[c].p ? curves[c].eval(age) : mix(e.color.ch[c], c == 3 ? 0 : 255, age);
                    color.ch[c] = uint16_t(clip(int(f)) * fade) / 255;
                }
                float size = curves[17].p ? curves[17].eval(age) : p.size;
                auto rot = rotation(axis, p.angle / 180.f * pi);
                Vec a = rot.point(cam.x * size), b = rot.point(cam.y * size);
                Vec pos = item.pos;
                out[0] = Vertex::sprite(pos + a + b, {1, 1}, color);
                out[1] = Vertex::sprite(pos - a + b, {0, 1}, color);
                out[2] = Vertex::sprite(pos - a - b, {0, 0}, color);
                out[3] = out[0];
                out[4] = out[2];
                out[5] = Vertex::sprite(pos + a - b, {1, 0}, color);
                out += 6;
            }
            submit(style, num * 6);
        }
        pop();
    }
    // The nested worlds in this particular project only contain model nodes.
}

static u32 startSeed;
} // namespace

void prepareWorlds(const u8 *data) {
    // tools/worlds.py verifies these fixed lengths before any object is linked.
    constexpr int curveCount = 488, keyBytes = 192, valueBytes = 1920;
    Reader links{data};
    keys = data + curveCount;
    values = keys + keyBytes;
    int valueOffset = 0;
    auto curve = [&](Curve &c) {
        c.p = links.byte();
        c.start = valueOffset;
        valueOffset += 2 * c.count();
    };
    Reader r{values + valueBytes};
    // Final seed of group 0 as evaluated by the original sequential importer.
    rng.seed = 0x07323f41u;
    auto vec = [&]() { return Vec{r.real(), r.real(), r.real()}; };
    auto rgb = [&]() { return Vec{r.byte() / 255.f, r.byte() / 255.f, r.byte() / 255.f}; };
    for (auto &world : worlds) {
        world.lightCount = r.byte();
        int cams = r.byte();
        world.count = r.byte();
        int actions = r.byte();
        for (int j = 0; j < world.lightCount; j++) world.lights[j] = {rgb(), rgb(), vec()};
        for (int j = 0; j < cams; j++)
            for (auto &c : world.cameras[r.byte()]) curve(c);
        for (int j = 0; j < world.count; j++) {
            Node &n = world.nodes[j];
            n.type = r.byte();
            n.target = r.byte();
            for (int k = 0; k < 4; k++) n.channel[k] = 255;
            for (int k = 4; k < 14; k++) n.channel[k] = r.real();
            n.local = pose(n.channel + 4);
            if (n.type == 3 || n.type == 4) {
                n.fx = (Emitter *)calloc(1, sizeof(Emitter));
                auto &e = *n.fx;
                e.life = r.byte();
                e.tail = r.byte();
                e.z = r.byte();
                e.texture = r.byte();
                e.blend = r.byte();
                e.randomRotation = r.byte();
                e.rate = r.real();
                e.color = r.read<Color>();
                e.sizeSpread = r.byte();
                e.radius = r.real();
                e.size = r.real();
                e.spin = r.real();
                e.spinSpread = r.real();
                e.fade = r.real();
                e.speed = r.real();
                e.cone = r.real();
                e.direction = vec();
                e.state.credit = e.rate;
                e.state.p = (Particle *)calloc(limit, sizeof(Particle));
                if (e.tail) e.state.history = (Vec *)calloc(limit * 5 * e.tail, sizeof(Vec));
            } else if (n.type == 8) {
                n.gravity = r.real();
                n.directional = r.real() == 1;
            }
            for (int a = 0; a < actions; a++) {
                for (int k = r.byte(); k != 255; k = r.byte()) curve(n.action[a][k]);
            }
        }
        world.step(0, false);
        for (int i = 0; i < world.count; i++) {
            auto e = world.nodes[i].fx;
            if (!e) continue;
            e->initial = e->state;
            int n = e->state.used;
            e->initial.p = (Particle *)malloc(n * sizeof(Particle));
            memcpy(e->initial.p, e->state.p, n * sizeof(Particle));
            if (e->tail) {
                size_t size = n * 5 * e->tail * sizeof(Vec);
                e->initial.history = (Vec *)malloc(size);
                memcpy(e->initial.history, e->state.history, size);
            }
        }
    }
    startSeed = rng.seed;
#ifdef CT_TRACE
    if (rng.seed != 0x27ab48ed) abort();
#endif
}

void resetParticles() {
    rng.seed = startSeed;
    for (auto &w : worlds)
        for (int j = 0; j < w.count; j++) {
            auto e = w.nodes[j].fx;
            if (!e) continue;
            auto &s = e->state, &v = e->initial;
            s.credit = v.credit;
            s.time = v.time;
            s.used = v.used;
            memcpy(s.p, v.p, v.used * sizeof(Particle));
            if (e->tail) memcpy(s.history, v.history, v.used * 5 * e->tail * sizeof(Vec));
        }
}

void advance(int world, int anim, float time, int ms, bool reset) {
    auto &w = worlds[world];
    w.animate(anim, time, true);
    w.step(ms, reset);
}

void display(int world, int camera, int animation, float ct, float t, bool transient, Rect rect, float aspect,
             Vec jitter, Vec targetJitter) {
    auto &w = worlds[world];
    auto curve = w.cameras[camera];
    Camera c = saved;
    if (curve[0].p) {
        float v[8];
        for (int i = 0; i < 8; i++) v[i] = curve[i].eval(ct);
        c.eye = Vec{v[0], v[1], v[2]} + jitter;
        c.target = Vec{v[3], v[4], v[5]} + targetJitter;
        c.roll = v[6];
        c.fov = v[7];
        if (!transient) saved = c;
    }
    Vec d = unit(c.target - c.eye);
    c.up = rotation(d, c.roll * 360.f / 255.f * pi / 180.f).point({0, 1, 0});
    c.x = unit(cross(d, c.up));
    c.y = unit(cross(d, c.x));
    w.animate(animation, t, false);
    perspective(rect, c, aspect, w.lights, w.lightCount);
    w.render(1);
    w.render(0);
    w.particles(c, animation, Matrix::identity());
}
} // namespace ct
