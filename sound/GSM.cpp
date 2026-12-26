/*
 * GSM 06.10 WAV49 decoder. Adapted from FFmpeg's gsmdec_template.c and
 * gsmdec_data.c, Copyright 2010 Reimar Döffinger. LGPL-2.1-or-later.
 * See COPYING.LGPLv2.1. Modified for the four mono MVX sample streams.
 * This version computes the inverse quantizer instead of storing a 1 KiB
 * table and uses one short-term filter at the four interpolation points.
 */
#include <stdint.h>
#include <string.h>

namespace mvx {
namespace {
static inline int mult(int a, int b) {
    return ((int32_t)((uint32_t)a * (uint32_t)b + (1u << 14))) >> 15;
}

static inline int clip(int x) {
    return x < -32768 ? -32768 : x > 32767 ? 32767 : x;
}

struct Bits {
    const uint8_t *p;
    int bit;

    int take(int n) {
        int v = 0;
        for (int i = 0; i < n; i++, bit++) v |= ((p[bit >> 3] >> (bit & 7)) & 1) << i;
        return v;
    }
};

struct History {
    int16_t ref[280];
    int mem[9], lar[2][8], bank, msr;
};

static int reflection(int x) {
    int a = x < 0 ? -x : x;
    if (a < 11059)
        a <<= 1;
    else if (a < 20070)
        a += 11059;
    else
        a = (a >> 2) + 26112;
    return x < 0 ? -a : a;
}

static void frame(History &c, Bits &bits, int16_t *out) {
    static const int16_t coef[] = {13107, 13107, 13107, 13107, 19223, 17476, 31454, 29708};
    static const int16_t bias[] = {-32768, -32768, -20480, -11264, -8380, -4608, -3414, -1808};
    static const uint16_t gain[] = {3277, 11469, 21299, 32767};
    int *a = c.lar[c.bank], *z = c.lar[c.bank ^ 1];
    c.bank ^= 1;
    for (int i = 0; i < 8; i++) a[i] = mult((bits.take(6 - i / 2) << 10) + bias[i], coef[i]) * 2;
    int16_t *ref = c.ref + 120;
    for (int part = 0; part < 4; part++) {
        int lag = bits.take(7);
        if (lag < 40) lag = 40;
        if (lag > 120) lag = 120;
        int g = gain[bits.take(2)], grid = bits.take(2);
        for (int i = 0; i < 40; i++) ref[i] = mult(g, ref[i - lag]);
        int m = bits.take(6);
        int scale = m < 16 ? 4 * (m + 1) : ((m % 8 + 9) << ((m >> 3) + 1));
        for (int i = 0; i < 13; i++) {
            int n = bits.take(3);
            int sample = (2 * n - 7) * scale + (m >= 48 && n < 2) - (m >= 56 && n > 5);
            ref[grid + 3 * i] += sample;
        }
        ref += 40;
    }
    int r[8], pos = 0;
    static const uint8_t end[] = {13, 27, 40, 160};
    for (int part = 0; part < 4; part++) {
        for (int i = 0; i < 8; i++) {
            int x = a[i], y = z[i], v = (x >> 1) + (y >> 1);
            if (part == 0) v = (y >> 1) + (y >> 2) + (x >> 2);
            if (part == 2) v = (x >> 1) + (x >> 2) + (y >> 2);
            if (part == 3) v = x;
            r[i] = reflection(v);
        }
        for (; pos < end[part]; pos++) {
            int sample = c.ref[120 + pos];
            for (int i = 7; i >= 0; i--) {
                sample -= mult(r[i], c.mem[i]);
                c.mem[i + 1] = c.mem[i] + mult(r[i], sample);
            }
            c.mem[0] = sample;
            c.msr = clip(int16_t(sample) + mult(c.msr, 28180));
            out[pos] = clip(c.msr * 2) & ~7;
        }
    }
    memcpy(c.ref, c.ref + 160, 120 * sizeof(int16_t));
}
} // namespace

void gsm(const unsigned char *src, int nBlocks, short *dst) {
    History history{};
    Bits bits{src, 0};
    for (int i = 0; i < 2 * nBlocks; i++) frame(history, bits, dst + 160 * i);
}
} // namespace mvx
