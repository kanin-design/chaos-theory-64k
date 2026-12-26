#include "MV.hpp"

namespace mvx {
constexpr float tiny = 1.e-24f;
static float waves[6][2048];
static unsigned short envelope[2][2048];
static uint32_t rnd, pos;

static int msRand() {
    rnd = 214013 * rnd + 2531011;
    return (rnd >> 16) & 32767;
}

void seedNoise(int seed) {
    rnd = seed;
    pos = 0;
    msRand(); // MVX increments the table pointer before reading it.
}

float noise() {
    if (!(++pos & 0xfffff)) rnd = 0;
    return msRand() * (1.f / 32767);
}

void initTables() {
    rnd = 1;
    for (int i = 0; i < 2048; i++) {
        double x = i / 2048.;
        waves[0][i] = sin(x * 6.28f);
        waves[1][i] = i < 1024 ? 1 : -1;
        waves[2][i] = x - .5;
        waves[3][i] = msRand() * double(2.f / 32767) - 1.;
        waves[4][i] = .5 - fabs(2 * x - 1);
        envelope[0][i] = (1. - x * x * x) * 65535.;
        envelope[1][i] = (1. - sqrt(sqrt(x))) * 65535.;
    }
    seedNoise(0);
}

float osc(float t, int wave) {
    float x = 2048 * t;
    int i = (int)x;
    const float *tab = waves[wave];
    float a = tab[i & 2047];
    return a + (tab[(i + 1) & 2047] - a) * (x - i) + tiny;
}

float env(float t, unsigned short curve) {
    if (t >= 1) return 0;
    int i = (int)(t * 2048.f);
    unsigned a = (envelope[0][i] * (65535u - curve)) >> 16;
    unsigned b = (envelope[1][i] * unsigned(curve)) >> 16;
    return (a + b) * (1. / 65535);
}

float pitch(int n) {
    return 16.3516 * exp2(((n >> 4) * 12 + (n & 15) - 1) / 12.);
}

void Filter::reset() {
    low = band = 0;
}

void Filter::recalc(float hz, float res) {
    f = sin(3.561896664905362e-5 * hz) + tiny;
    q = 1.f - res + tiny;
}

float Filter::run(float x, int mode) {
    double l = double(low) + double(f) * band + tiny;
    double h = (double(x) + tiny) * q - l - double(q) * band + tiny;
    low = l;
    band = band + h * f + tiny;
    return mode == 1 ? low : mode == 2 ? float(h) : band;
}
} // namespace mvx
