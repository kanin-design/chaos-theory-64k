#include "MV.hpp"

namespace mvx {
static void hold(Machine &m) {
    for (int j = 0; j < m.cols; j++)
        if (m.row[j] != 255) m.p[j] = m.row[j];
}

bool disto(Machine &m, float *b, int n) {
    if (!b) {
        hold(m);
        return false;
    }
    float drive = 1. + m.p[0] / 25.5;
    float limit = m.p[1] * (1.f / 255);
    for (int i = 0; i < 2 * n; i++) b[i] = fminf(limit, fmaxf(-limit, b[i] * drive));
    return true;
}

bool filter(Machine &m, float *b, int n) {
    struct Stereo {
        Filter lr[2];
    };

    auto &lr = m.get<Stereo>().lr;
    if (!b) {
        hold(m);
        for (auto &f : lr) f.recalc(m.p[1] * (44100. / 255), m.p[2] / 255.);
        return false;
    }
    for (int i = 0; i < 2 * n; i++) b[i] = lr[i & 1].run(b[i], m.p[0]);
    return true;
}

bool comp(Machine &m, float *b, int n) {
    if (!b) {
        hold(m);
        return false;
    }
    const float threshold = m.p[0] / 255., gain = m.p[2] * (20. / 255);
    for (int i = 0; i < 2 * n; i++) {
        float x = b[i];
        double a = fabsf(x);
        if (a > threshold) a = threshold + (a - threshold) / m.p[1];
        // copysign also preserves digital silence when the input is zero.
        b[i] = copysignf(a * gain, x);
    }
    return true;
}

bool eq(Machine &m, float *b, int n) {
    struct Eq {
        Filter f[3];
        float g[3];
    };

    auto &s = m.get<Eq>();
    if (!b) {
        hold(m);
        for (int j = 0; j < 3; j++) {
            const auto p = m.p + 3 + 2 * j;
            s.f[j].recalc(p[0] * (j ? 44100.f / 255 : 2.f), p[1] * (1.f / 255));
            s.g[j] = (m.p[j] - 128) * (40.f / 254);
        }
        return false;
    }
    // The original EQ works on the interleaved stream with a shared state.
    for (int i = 0; i < 2 * n; i++) {
        float x = b[i];
        b[i] = x + double(s.f[0].run(x, 1)) * s.g[0] + double(s.f[1].run(x, 3)) * s.g[1] +
               double(s.f[2].run(x, 2)) * s.g[2];
    }
    return true;
}
} // namespace mvx
