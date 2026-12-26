// Fixed texture virtual machine for the nine independent aDDict2 programs.
// The input and output of a command never alias. Temporary images and the
// random sequence are local to each job. Texture indices are assigned offline.
#include "Base.hpp"
#include "Textures.hpp"
#include <dispatch/dispatch.h>
#include <arm_neon.h>

namespace ct {
using Pixel = u8 __attribute__((ext_vector_type(4)));
using Sum = u16 __attribute__((ext_vector_type(4)));

static inline Sum wide(u32 x) {
    return __builtin_convertvector(__builtin_bit_cast(Pixel, x), Sum);
}

static inline u32 narrow(Sum x) {
    return __builtin_bit_cast(u32, __builtin_convertvector(x, Pixel));
}

static inline u32 lerp8(u32 a, u32 b, int f) {
    return narrow((wide(a) * (256 - f) + wide(b) * f) >> 8);
}

constexpr u32 gray = 0x01010101u;
u32 *maps[73];

static void blend(u32 *__restrict dst, const u32 *__restrict src, int n, int mode) {
    u32 mask = (mode & 64 ? 0xffffff : 0) | (mode & 32 ? 0xff000000 : 0);
    for (int i = 0; i < n; i += 4) {
        auto a = vld1q_u8((u8 *)(dst + i)), b = vld1q_u8((u8 *)(src + i));
        switch ((mode >> 3) & 3) {
            case 1: b = vqaddq_u8(a, b); break;
            case 2: b = vqsubq_u8(a, b); break;
            case 3:
                b = vcombine_u8(vshrn_n_u16(vmull_u8(vget_low_u8(a), vget_low_u8(b)), 8),
                                vshrn_n_u16(vmull_high_u8(a, b), 8));
                break;
        }
        vst1q_u8((u8 *)(dst + i), vbslq_u8(vreinterpretq_u8_u32(vdupq_n_u32(mask)), b, a));
    }
}

static void plasma(u8 *p, int n, int power, int seed) {
    Random random{u32(seed)};
    int s = std::max(1, n >> power);
    for (int y = 0; y < n; y += s)
        for (int x = 0; x < n; x += s) p[y * n + x] = random.next();
    if (s == 1) return;
    // Horizontal knots first, then interpolate full rows vertically.
    for (int vertical = 0; vertical < 2; vertical++) {
        int step = vertical ? n : 1;
        for (int y = 0; y < n; y += vertical ? 1 : s)
            for (int x = 0; x < n; x++) {
                auto a = p + y * (vertical ? 1 : n);
                int k = x & -s;
                float v0 = a[((k - s) & (n - 1)) * step], v1 = a[k * step];
                float v2 = a[((k + s) & (n - 1)) * step], v3 = a[((k + 2 * s) & (n - 1)) * step];
                float t = float(x - k) / s, d = (v3 - v2) - (v0 - v1);
                a[x * step] = clip(int((d * t * t * t) + ((v0 - v1 - d) * t * t) + ((v2 - v0) * t) + v1));
            }
    }
}

struct Tile {
    int n;

    int at(int x, int y) const { return (x & (n - 1)) + (y & (n - 1)) * n; }

    u32 sample(const u32 *pic, float fx, float fy) const {
        // Native ARM conversion saturated negative coordinates at zero.
        // Make this rule explicit for every optimization level.
        unsigned u = unsigned(std::max(0.f, fx)), v = unsigned(std::max(0.f, fy));
        int x = u >> 8, y = v >> 8;
        auto a = lerp8(pic[at(x, y)], pic[at(x, y + 1)], v & 255);
        auto b = lerp8(pic[at(x + 1, y)], pic[at(x + 1, y + 1)], v & 255);
        return lerp8(a, b, u & 255);
    }

    void execute(int op, const u8 *p, int bytes, u32 *src, u32 *out, u32 *tmp, u32 **layers) const;
};

void Tile::execute(int op, const u8 *p, int bytes, u32 *src, u32 *out, u32 *tmp, u32 **layers) const {
    int area = n * n, half = n / 2, z = n / 256;
    auto red = [](u32 x) { return int(x & 255); };
    auto scale = [=](int x) { return x * z; };
    switch (op) {
        case 0: {
            float s = 255.f / p[0];
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) {
                    int a = x - half, b = y - half;
                    out[y * n + x] = gray * clip(int(255 - 255 * s * sqrtf(float(a * a + b * b)) / half));
                }
            break;
        }
        case 2: {
            // The map operator in this project samples at integer texel centres.
            auto a = (u8 *)layers[p[0]] + p[1], b = (u8 *)layers[p[3]] + p[4];
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) {
                    int i = x + y * n;
                    out[i] = src[at(x + ((a[i * 4] * p[2] * n) >> 16), y + ((b[i * 4] * p[5] * n) >> 16))];
                }
            break;
        }
        case 3: {
            int s = scale(p[1]);
            u32 *last = src;
            for (int k = *p; k > 0; k--) {
                auto next = (k & 1) ? out : tmp;
                // Eight bytes at once. The source wraps on each axis.
                for (int y = 0; y < n; y++)
                    for (int x = 0; x < n; x += 2) {
                        auto v = [&](int i, int j) { return vld1_u8((u8 *)(last + at(i, j))); };
                        auto a = vaddl_u8(v(x + s, y), v(x - s, y)), b = vaddl_u8(v(x, y + s), v(x, y - s));
                        vst1_u8((u8 *)(next + y * n + x), vshrn_n_u16(vaddq_u16(a, b), 2));
                    }
                last = next;
            }
            break;
        }
        case 4: {
            int u[256], v[256];
            for (int i = 0; i < 256; i++) {
                float f = i / 256.f * 2 * 3.14f;
                u[i] = int(cosf(f) * n);
                v[i] = int(sinf(f) * n);
            }
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) {
                    int i = x + y * n, b = red(layers[*p][i]), count = p[2];
                    int dx = u[b], dy = v[b];
                    Sum sum = {};
                    for (int k = 0; k < count; k++)
                        sum += wide(src[at(x + ((dx * k) >> 8), y + ((dy * k) >> 8))]);
                    out[i] = narrow(sum / u16(count));
                }
            break;
        }
        case 5: letters(out, n, p); break;
        case 6:
        case 7: {
            auto a = (u8 *)tmp, b = a + area;
            memset(b, 0, area);
            if (op == 6) {
                plasma(b, n, *p, p[1]);
            } else
                for (int power = p[0]; power <= p[1]; power++) {
                    plasma(a, n, power, p[3] + power);
                    int diff = p[1] - p[0];
                    float t = float(power - p[0]) / diff - .5f;
                    u8 factor = int((255 / (diff + 1)) * ((p[2] - 128) * t / 127.f + .5f) * 2);
                    for (int i = 0; i < area; i++) b[i] += a[i] * factor >> 8;
                }
            for (int i = 0; i < area; i++) out[i] = b[i] * gray;
            break;
        }
        case 9:
        case 10:
        case 29: {
            for (int i = 0; i < area; i++) {
                int d = op == 9 ? red(layers[*p][i]) : *p;
                for (int k = 0; k < 4; k++) {
                    int a = ((u8 *)src)[i * 4 + k];
                    int b = op == 29 ? (a - 128) * d / 128 + 128
                                     : (d > 128 ? a + (((255 - a) * (d - 128)) >> 7) : a * d >> 7);
                    ((u8 *)out)[i * 4 + k] = clip(b);
                }
            }
            break;
        }
        case 11: memcpy(out, layers[*p], area * 4); break;
        case 12:
        case 26: {
            int count = op == 12 ? p[0] : 2 * p[0], dots[512][2];
            Random rnd{p[op == 12 ? 2 : 1]};
            for (int i = 0; i < count; i++)
                for (auto &a : dots[i]) a = scale(u8(rnd.next()));
            float f = p[1] * 5.f * 2.f / n;
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) {
                    int best = INT32_MAX, cell = 0;
                    for (int i = 0; i < count; i++) {
                        int dx = half - ((x + dots[i][0]) & (n - 1)),
                            dy = half - ((y + dots[i][1]) & (n - 1));
                        int d = dx * dx + dy * dy;
                        // Crystallize breaks ties on integer distance, in insertion order.
                        if (d < best) {
                            cell = i;
                            if (op == 26) {
                                int r = int(sqrtf(d));
                                d = r * r;
                            }
                            best = d;
                        }
                    }
                    if (op == 12)
                        out[x + y * n] = gray * clip(int(sqrtf(best) * f));
                    else {
                        int a = n - ((dots[cell][0] + half) & (n - 1)),
                            b = n - ((dots[cell][1] + half) & (n - 1));
                        // The original treats the right edge as the next row.
                        // The extra row in this layer was opaque black.
                        int pos = a + n * b;
                        out[x + y * n] = pos < area ? src[pos] : 0xff000000u;
                    }
                }
            break;
        }
        case 13:
        case 32: {
            float angle = op == 13 ? ((*p - 127) * 16.f) * (3.14f / 180.f) : p[5] * (2 * 3.1415f) / 256.f;
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) {
                    int a = x - (op == 13 ? half : scale(*p)), b = y - (op == 13 ? half : scale(p[1]));
                    float t = angle;
                    if (op == 13) {
                        float r = std::min(1.f, sqrtf(float(a * a + b * b)) / half),
                              w = cosf(r * 3.1415f / 2);
                        t *= w * w;
                    }
                    float c = cosf(t), s = sinf(t);
                    float u = a * c + b * s + half, v = -a * s + b * c + half;
                    if (op == 32) {
                        u *= p[2];
                        v *= p[3];
                    }
                    out[y * n + x] = sample(src, u * 256, v * 256);
                }
            break;
        }
        case 16:
            for (int i = 0; i < area; i++) out[i] = lerp8(src[i], layers[*p][i], red(layers[p[1]][i]));
            break;
        case 22:
            for (int i = 0; i < area; i++) out[i] = ~src[i];
            break;
        case 23: {
            auto h = layers[*p];
            float a = ((p[2] - 127) * n / 256.f) * n / 256.f;
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) {
                    int i = y * n + x, q = red(h[i]);
                    float u = x + ((q - red(h[at(x + 1, y)])) * a) / 32;
                    float v = y + ((q - red(h[at(x, y + 1)])) * a) / 32;
                    out[i] = sample(src, u * 256, v * 256);
                }
            break;
        }
        case 25:
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) out[x + n * y] = src[at(x + scale(*p), y + scale(p[1]))];
            break;
        case 28: {
            int a = scale(*p), b = scale(*p + p[1]);
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) {
                    int u = x - half, v = y - half;
                    float d = sqrtf(float(u * u + v * v));
                    int c = d > a && d < b     ? 255
                            : fabsf(d - a) < z ? int(255. - fabs(double(d - a)) * 255 / z)
                            : fabsf(d - b) < z ? int(255. - fabs(double(d - b)) * 255 / z)
                                               : 0;
                    out[at(x - z, y - z)] = gray * ((c * 255) >> 8);
                }
            break;
        }
        case 31:
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) {
                    int u = x * 256 / n;
                    out[x + y * n] = lerp8(lerp8(get<u32>(p), get<u32>(p + 4), u),
                                           lerp8(get<u32>(p + 8), get<u32>(p + 12), u), y * 256 / n);
                }
            break;
        case 33: {
            int w = scale(p[2] + 1), h = scale(p[3] + 1), r = (u8(std::min(w, h) / 2) * p[4]) / 255;
            memset(out, 0, area * 4);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    int dx = r - 1 - std::min(x, w - 1 - x), dy = r - 1 - std::min(y, h - 1 - y);
                    int c = 255;
                    if (dx >= 0 && dy >= 0) {
                        float d = sqrtf(float(dx * dx + dy * dy));
                        c = clip(int(255. - std::max(0., double(d - r)) * 255 / z)) * 255 >> 8;
                    }
                    out[at(x + scale(*p), y + scale(p[1]))] = c * gray;
                }
            break;
        }
        case 35: {
            unsigned i = 0;
            for (auto cur = p + 8; cur < p + bytes;) {
                int value = *cur++, run = (value == 0 || value == 7) ? *cur++ : 1;
                u32 color = 0xff000000u | (gray * p[value]);
                while (run--) {
                    out[(i >> 8) + (i & 255) * 256] = color;
                    i++;
                }
            }
            break;
        }
    }
}

static void job(void *context, size_t key) {
    const u8 *p = (const u8 *)context + textureAt[key];
    Tile tile{256 * int(*p++)};
    int count = *p++, n = tile.n * tile.n;
    u32 *memory = (u32 *)calloc(10 * n, 4), *layers[8];
    for (int i = 0; i < 8; i++) layers[i] = memory + i * n;
    std::fill_n(memory, 8 * n, 0xff000000u);
    for (int j = 0; j < count; ++j) {
        int op = *p++, flags = *p++, slot = flags & 7, bytes = *p++;
        if (op == 35) bytes += *p++ << 8;
        u32 *dst = layers[slot];
        if (op == 30) {
            int id = *p;
            upload(id, tile.n, dst);
            if (p[1]) {
                maps[id] = (u32 *)malloc(n * 4);
                memcpy(maps[id], dst, n * 4);
            }
        } else {
            u32 *out = memory + 8 * n;
            tile.execute(op, p, bytes, dst, out, out + n, layers);
            blend(dst, out, n, flags);
        }
#ifdef CT_TRACE
        extern void textureCheck(int, int, int, int, int, const u32 *);
        textureCheck(key, j, op, slot, n, dst);
#endif
        p += bytes;
    }
    free(memory);
}

void makeTextures(const u8 *program) {
    dispatch_apply_f(9, DISPATCH_APPLY_AUTO, (void *)program, job);
}
} // namespace ct
