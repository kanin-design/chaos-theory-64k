// The bit predictor. The encoder and decoder share this file.
//
// Each feature mask selects a history of earlier bytes. A small tagged
// table holds two counts per history. The second input describes which bit
// usually follows those counts. Six mixers learn online for each stream.
// The encoder and decoder have to do the same operations in the same order.
#include <arm_neon.h>
#include <arm_acle.h>
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long u64;
#include "masks.h"
#define MORE (50 << 12)
#define LR2 .0006f
#define KEEP .975f
#define D0 .09375f
#define W0 .03125f
#define FS 0.125f

typedef struct {
    const u16 *mask;
    float learning;
    u32 slot[1 << 22];          // tag, reserved, zero count, one count
    float32x2_t pair[NC][8192]; // decaying counts indexed by a 13-bit hash
    float32x2_t w[16384][NC];
    u8 after[65536], after1[256];
    float v[NS], vf[NC + 1][NS], vc[8192][NS], *q[3];
    u32 left, fresh;
    // state
    u32 h[NC], f[16], word, shape, last2, stm, top;
} Mem;

static void initialize(Mem *m, int part) {
    m->mask = MASK[part];
    m->learning = LR[part];
}

static inline float squash(float x) { // 1 / (1 + 2^-x), roughly
    float r = vreinterpret_f32_s32(vadd_s32(vcvt_n_s32_f32(vdup_n_f32(x), 23), vdup_n_s32(0x3f800000)))[0];
    return r / (r + 1);
}

static inline u32 hash(const u32 *f, u32 mask) {
    u32 h = __builtin_bswap32(mask);
    while (mask) {
        h = __crc32cw(h, f[__builtin_ctz(mask)]);
        mask &= mask - 1;
    }
    return h;
}

// Features of the byte at p; `code`: machine instructions, stored big-endian.
static void features(Mem *m, const u8 *p, u32 pos, int code) {
    u32 *f = m->f, c = p[-1];
    pos = (pos - 1) & 3;
    for (int k = 1; k < 8; k++) f[k] = p[k - 8];
    m->after[p[-3] | p[-2] << 8] = c;
    f[15] = m->after[p[-2] | c << 8]; // what followed the last two bytes before
    m->after1[p[-2]] = c;
    f[0] = m->after1[c]; // and the last one
    m->word = __crc32b(m->word, c);
    u32 cls = (c | 32) - 97 < 26 ? 1 : c - 46 < 12 ? 0 : c;
    m->shape = (m->shape << 8 | cls) & 0xffffff;
    // Machine instructions are four bytes. Small values delimit most
    // structured records in the scene data. No text parser is needed.
    if (code ? pos == 3 : c < 32) {
        m->last2 = (m->last2 << 8 | c) & 0xffff;
        m->shape = m->top;
        m->top = p[-4];
        m->stm = (m->stm << 8 | m->top) & 0xffffff;
        m->word = 0;
    }
    f[8] = m->word;
    f[9] = pos;
    f[10] = cls;
    f[11] = m->shape;
    f[12] = m->last2;
    f[13] = m->stm;
    f[14] = m->top;
    // Hash the byte context once. Only the leading bit history changes
    // during the next eight round trips through predict and update.
    for (int i = 0; i < NC; i++) m->h[i] = hash(f, m->mask[i] ^ 2);
}

typedef struct {
    u8 *slot[NC];
    float32x2_t *pair[NC], x[NC], *w[NS];
    float pr[NS], d[NS], p;
} Bit;

// Probability that the next bit is zero. c0: the bits of this byte so far behind a leading one.
static float predict(Mem *m, Bit *b, u32 c0) {
    m->f[1] = c0;
    m->fresh = 0;
    for (int k = 0; k < NC; k++) {
        u32 h = __crc32cw(m->h[k], c0), *s = m->slot + (h >> 10);
        if ((u8)*s != (u8)h) *s = (u8)h, m->fresh++;
        u8 *n = b->slot[k] = (u8 *)s + 2;
        float32x2_t *e = b->pair[k] = &m->pair[k][__crc32ch(0, *(u16 *)n) >> 19];
        float32x2_t l = {n[0] + D0, e[0][0] + D0}, u = {n[1] + D0, e[0][1] + D0};
        b->x[k] = vcvt_n_f32_s32(vsub_s32(vreinterpret_s32_f32(u), vreinterpret_s32_f32(l)), 23);
    }
    float sum = 0;
    m->q[0] = m->v;
    m->q[1] = m->vf[m->fresh];
    m->q[2] = m->vc[(m->f[10] << 8 | c0) & 8191];
    for (int k = 0; k < NS; k++) {
        float32x2_t *w = b->w[k] = m->w[hash(m->f, m->mask[NC + k]) >> 18];
        float32x4_t a = {}, h = {};
        for (int j = 0; j < NC; j += 4) {
            a = vfmaq_f32(a, vsubq_f32(vld1q_f32((float *)(w + j)), vdupq_n_f32(W0)),
                          vld1q_f32((float *)(b->x + j)));
            h = vfmaq_f32(h, vsubq_f32(vld1q_f32((float *)(w + j + 2)), vdupq_n_f32(W0)),
                          vld1q_f32((float *)(b->x + j + 2)));
        }
        float d = b->d[k] = vaddvq_f32(vaddq_f32(a, h));
        b->pr[k] = squash(d);
        sum = __builtin_fmaf(m->q[0][k] + m->q[1][k] + m->q[2][k] + FS, d, sum);
    }
    return b->p = squash(sum);
}

static void update(Mem *m, Bit *b, int y) {
    float32x2_t one = {y ? 0 : D0, y ? D0 : 0};
    float t = !y;
    for (int k = 0; k < NC; k++) {
        u8 *n = b->slot[k];
        if (n[y] < 255) n[y]++;
        if (n[!y] > n[!y] / 4 + 3) n[!y] = n[!y] / 4 + 3;
        *b->pair[k] = vadd_f32(vmul_n_f32(*b->pair[k], KEEP), one);
    }
    float g = (t - b->p) * LR2, rate = (float)(m->left + MORE) * m->learning;
    for (int k = 0; k < NS; k++) {
        float e = (t - b->pr[k]) * rate;
        for (int j = 0; j < NC; j += 2) {
            float *w = (float *)(b->w[k] + j);
            vst1q_f32(w, vfmaq_n_f32(vld1q_f32(w), vld1q_f32((float *)(b->x + j)), e));
        }
        for (int j = 0; j < 3; j++) m->q[j][k] = __builtin_fmaf(b->d[k], g, m->q[j][k]);
    }
}

// The part of the range that means zero.
static inline u64 split(u64 range, float p) {
    u64 b = (u64)((float)range * p);
    return b - (b >> 15);
}
