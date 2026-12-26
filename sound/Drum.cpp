#include "MV.hpp"

namespace mvx {
struct Perc {
    float level, phase, pitchTime, pitchSpeed, time, speed;
};

static float step(int x) {
    return (256. / rate) / x;
}

bool drum(Machine &m, float *b, int n) {
    struct Kit {
        Perc kick, snare, hat;
        float mix;
    };

    auto &s = m.get<Kit>();
    auto &a = s.kick, &c = s.hat, &d = s.snare;
    auto p = m.p;
    if (!b) {
        for (int i = 0; i < 17; i++)
            if (m.row[i] != 255) p[i] = m.row[i];
        return false;
    }
    if (p[14]) a = {p[14] / 255.f, 0, 0, step(p[2]), 0, step(p[4])};
    if (p[15]) {
        d = {p[15] / 255.f, 0, 0, step(p[8]), 0, step(p[10])};
        s.mix = p[7] / 256.f;
    }
    if (p[16]) c = {p[16] / 255.f, 0, 0, 0, 0, step(p[12])};
    p[14] = p[15] = p[16] = 0;
    float fa = 0, fb = 0;
    bool touched = false;
    for (int i = 0; i < n; i++) {
        if (!(i & 7)) {
            fa = (p[1] + double(env(a.pitchTime, p[3] << 8)) * (p[1] - p[0])) * 21.5;
            fb = double(env(d.pitchTime, p[9] << 8)) * p[6] * 21.5;
        }
        float kick = 0, hat = 0;
        double snare = 0;
        if (a.time < 1) {
            kick = double(osc(a.phase, 0)) * env(a.time, p[5] << 8) * a.level;
            touched = true;
        }
        if (c.time < 1) {
            hat = double(noise() * 2 - 1) * env(c.time, p[13] << 8) * c.level;
            touched = true;
        }
        if (d.time < 1) {
            float x = (1. - s.mix) * (noise() * 2 - 1) + double(s.mix) * osc(d.phase, 0);
            snare = double(x) * env(d.time, p[11] << 8) * d.level;
            touched = true;
        }
        b[2 * i] = b[2 * i + 1] = snare + hat + kick;
        a.pitchTime += a.pitchSpeed;
        a.time += a.speed;
        a.phase += fa * (.5 / rate);
        d.pitchTime += d.pitchSpeed;
        d.time += d.speed;
        d.phase += fb * (.5 / rate);
        c.time += c.speed;
    }
    return touched;
}
} // namespace mvx
