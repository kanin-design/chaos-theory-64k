#include "View.hpp"

namespace ct {
namespace {
float part;
bool bare;

struct Clip {
    int first, last, kind;
    const u8 *bounds;
    const u8 *args;
    bool active;

    float progress(int tick) const { return std::min((tick - first + part) / float(last - first), 1.f); }
};

struct Window {
    float x, y, r, b;
};

// tools/timeline.py removes the no-op and ten redundant captures.
Clip events[296];
Window uv[6];
int tx, ty, lastTime;
Vec shake[2];

static void shakeCamera(int ms, const u8 *bytes, float t) {
    float params[4], keys[2][6];
    memcpy(params, bytes, 16);
    int step = bytes[16] * 10, base = ms - ms % step;
    float gain = mix(params[2], params[3], t);
    for (int i = 0; i < 2; i++) {
        rng.seed = base + step * i;
        for (auto &v : keys[i]) v = (rng.next() / 32767.f - .5f) * 2 * gain;
    }
    for (int i = 0; i < 2; i++) {
        auto f = [&](int j) {
            return params[i] * .1f * mix(keys[0][3 * i + j], keys[1][3 * i + j], float(ms - base) / step);
        };
        shake[i] = {f(0), f(1), f(2)};
    }
}

static Vertex vertex(float x, float y, Color c, UV a, UV b = {}) {
    return Vertex::sprite({x, y, 0}, a, c, b);
}

static void quad(Vertex *v, Vertex a, Vertex b, Vertex c, Vertex d) {
    v[0] = a;
    v[1] = b;
    v[2] = c;
    v[3] = a;
    v[4] = c;
    v[5] = d;
}

static void screen(Vertex *out, Window box, Color c, Window a, Window b) {
    quad(out, vertex(box.x, box.y, c, {a.x, a.y}, {b.x, b.y}),
         vertex(box.x, box.b, c, {a.x, a.b}, {b.x, b.b}), vertex(box.r, box.b, c, {a.r, a.b}, {b.r, b.b}),
         vertex(box.r, box.y, c, {a.r, a.y}, {b.r, b.y}));
}

// Both grid effects use the same winding. Generate shared control points
// once and submit the entire grid together.
static void distort(Window box, Color c, int blend, const u8 *p, float t, bool waves) {
    int nx = waves ? 40 : 64, ny = waves ? 40 : 48;
    int texture = waves ? p[0] : firstCapture + p[9];
    Window r = waves ? Window{} : uv[p[9]];
    r.x += .002f;
    r.y -= .002f;
    r.r -= .002f;
    r.b += .002f;
    float params[17];
    memcpy(params, p + 1, waves ? sizeof(params) : 8);
    float time = waves ? t : std::clamp(mix(params[0], params[1], t), 0.f, 1.f);
    float g = sinf(time * 3.1415f);
    g *= g;
    Vertex nodes[65][49];
    for (int i = 0; i <= nx; i++)
        for (int j = 0; j <= ny; j++) {
            float x = i / float(nx), y = j / float(ny);
            auto &v = nodes[i][j];
            if (waves) {
                float a[4];
                for (int k = 0; k < 4; k++)
                    a[k] = float(sin((i * params[1 + k] / 100.f + j * params[5 + k] / 100.f +
                                      t * params[13 + k] * params[0]) *
                                     3.1415 * params[9 + k]));
                UV u = {a[0] - a[1], a[2] - a[3]};
                v = vertex(box.x + (box.r - box.x) / 40 * i, box.y + (box.b - box.y) / 40 * j, c, u);
                v.n = unit({-u.x, -u.y, -1});
            } else {
                auto sq = [](float f) { return f * f; };
                float f = sqrtf(sq(x - .5f) + sq(y - .5f)) * 2;
                if (*p == 1) {
                    // Two separate roundings keep the transition on its texels.
                    float gain = powf(f, time * 3.5f) * g;
                    f = 1 - gain;
                } else
                    f = f > .001f ? powf(f, 1 / (4 * g + 1) - 1) : 0;
                auto coord = [&](float a, float b, float t) {
                    float m = .5f * (a + b);
                    return ((b - a) * t + a - m) * f + m;
                };
                v = vertex((box.r - box.x) * x + box.x, (box.b - box.y) * y + box.y, c,
                           {coord(r.x, r.r, x), coord(r.y, r.b, y)});
            }
        }
    int count = nx * ny * 6;
    auto out = reserve(count);
    for (int i = 0; i < nx; i++)
        for (int j = 0; j < ny; j++, out += 6)
            quad(out, nodes[i][j], nodes[i + 1][j], nodes[i + 1][j + 1], nodes[i][j + 1]);
    submit({texture, blend, Off, 0, waves ? -1 : 0}, count);
}

static void execute(const Clip &clip, int tick) {
    int k = clip.kind;
    auto p = clip.args;
    float t = clip.progress(tick);
    if (k == 2) {
        advance(*p, 0, t, tick * 10 + int(part * 10), !clip.active);
        return;
    }
    if (k == 3) {
        clear(2, {});
        return;
    }
    if (k == 14) {
        shakeCamera(tick * 10 + int(part * 10), p, t);
        return;
    }
    float coords[4];
    for (int i = 0; i < 4; i++) {
        auto b = clip.bounds + 2 * i;
        float x = mix(get<i16>(b + 8), get<i16>(b), t);
        coords[i] = i >= 2 ? x - 75.f + 1 : x;
    }
    auto x = [&](int j) { return float(int(coords[j] / 799.f * width)); };
    auto y = [&](int j) { return float(int(coords[j] / 450.f * height)); };
    Window box{x(0), y(2), x(1), y(3)};
    float w = box.r - box.x, h = box.b - box.y;
    if (k == 7) {
        Reader r{p + 3};
        float a = r.real(), b = r.real(), f = r.real(), g = r.real();
        display(p[0], p[1], p[2], mix(a, b, t), mix(f, g, t), p[11],
                {int(box.x), int(box.y), int(w) + 1, int(h)},
                (coords[1] - coords[0]) / (coords[3] - coords[2]), shake[0], shake[1]);
        return;
    }
    Window region = {box.x / (tx - 1), (box.b + 1.5f) / (ty - 1), (box.r + .2f) / (tx - 1),
                     (box.y + 1) / (ty - 1)};
    if (k == 4) {
        uv[*p] = region;
        capture(firstCapture + *p, tx, ty);
        return;
    }
    flat();
    Color color;
    for (int i = 0; i < 4; i++) {
        float value = mix(p[i], p[i + 4], t);
        if (k == 6 && i == 3) value *= .5f;
        color.ch[i] = k >= 12 ? u8(value / 255.f * 255.f + .0001f) : u8(value);
    }
    int blend = p[8];
    p += 9;
    if (k == 1) {
        if (bare && (!*p || isWords(*p))) return;
        quad(reserve(6), vertex(box.x, box.y, color, {0, 0}), vertex(box.r, box.y, color, {1, 0}),
             vertex(box.r, box.b, color, {1, 1}), vertex(box.x, box.b, color, {0, 1}));
        submit({*p, blend, Off}, 6);
        return;
    }
    if (k == 12 || k == 15) {
        distort(box, color, blend, p, t, k == 12);
        return;
    }
    int tex = firstCapture + p[0], count = p[1], zoom = p[2];
    auto &r = uv[p[0]];
    if (k == 16) {
        float x = (r.x + r.r) / 2, y = (r.y + r.b) / 2, dx = (r.r - r.x) / 2, dy = (r.b - r.y) / 2;
        Vertex *out = reserve(count * 6);
        for (int i = 0; i < count; i++) {
            float a = 1 + i / float(count) / (zoom / 25.5f);
            screen(out + 6 * i, box, color, {x - dx / a, y - dy / a, x + dx / a, y + dy / a}, {});
        }
        submit({tex, blend, Off}, count * 6);
        return;
    }
    float sx = width / 800.f * 1024 / tx, sy = height / 600.f * 1024 / tx, amount = zoom / 255.f / 100.f;
    if (k == 5) {
        float a = amount * tx / ty, ratio = w / h * ty / tx;
        for (int i = 0; i < count; i++) {
            float u = i * a * ratio * sx, v = i * a * sy;
            auto out = reserve(4);
            out[0] = vertex(box.x, box.y, color, {r.x + u, r.y - v});
            out[1] = vertex(box.x, box.b, color, {r.x + u, r.b + v});
            out[2] = vertex(box.r, box.y, color, {r.r - u, r.y - v});
            out[3] = vertex(box.r, box.b, color, {r.r - u, r.b + v});
            submit({tex, blend, Off}, 4, Strip);
            capture(tex, tx, ty);
        }
        return;
    }
    r = region;
    for (int j = 0; j < (k == 6 ? count * 2 : count + zoom); j++) {
        float z = amount * (j >> 1);
        float u = k == 6 && (j & 1) ? z : 0, v = k == 6 && !(j & 1) ? z : 0;
        capture(tex, tx, ty, blend == copyBlend);
        screen(reserve(6), box, color, {r.x + u * sx, r.y + v * sy, r.r + u * sx, r.b + v * sy},
               {r.x - u * sx, r.y - v * sy, r.r - u * sx, r.b - v * sy});
        submit({tex, blend, Off, tex, k == 6 ? 3 : j < count ? 1 : 2}, 6);
    }
}
} // namespace

void fitTimeline() {
    tx = ty = 256;
    while (tx < width) tx *= 2;
    while (ty < height) ty *= 2;
}

void startTimeline(const u8 *data) {
    fitTimeline();
    Reader r{data};
    int count = r.byte();
    const u8 *clipPool = r.p;
    r.p += 16 * count;
    Reader times = r;
    r.p += 4 * (sizeof(events) / sizeof(*events));
    for (auto &e : events) {
        e.first = times.word();
        e.last = e.first + times.word();
        e.kind = r.byte();
        e.bounds = clipPool + 16 * r.byte();
        int size = r.byte();
        e.args = r.p;
        r.p += size;
    }
}

void show(int time, float fraction, bool plain) {
    part = fraction;
    bare = plain;
    if (time < lastTime || time - lastTime > 50) {
        resetParticles();
        for (auto &e : events) {
            e.active = false;
            if (e.kind == 2 && time > e.first && time <= e.last) {
                for (int ms = e.first * 10; ms < time * 10; ms += 25)
                    advance(*e.args, 0, float(ms - e.first * 10) / ((e.last - e.first) * 10), ms,
                            ms == e.first * 10);
                e.active = true;
            }
        }
    }
    lastTime = time;
    shake[0] = shake[1] = {};
    clear(3, {0xff000000u});
    for (auto &e : events) {
        bool active = time >= e.first && time <= e.last;
        if (active) execute(e, time);
        e.active = active;
    }
}
} // namespace ct
