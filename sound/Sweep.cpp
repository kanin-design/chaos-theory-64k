#include "Tone.hpp"

namespace mvx {
struct Pool {
    Tone v[4];
};

bool sweep(Machine &m, float *b, int n) {
    auto &pool = m.get<Pool>();
    bool saw = m.id == 17;
    int prefix = saw ? 2 : 6;
    U8 *p = m.p, *e = p + prefix;
    if (!b) {
        for (int j = 0; j < prefix + 11; j++)
            if (m.row[j] != 255) p[j] = m.row[j];
        for (int t = 0; t < m.tracks; t++) {
            int note = m.row[prefix + 11 + t];
            if (!note) continue;
            Tone *pair = pool.v + 2 * t;
            int slot = pair[0].active;
            for (int j = 0; j < 2; j++) {
                Tone &v = pair[j];
                if (note == 255 || j != slot) {
                    if (v.active && !v.release) v.release = e[4] * 441;
                    continue;
                }
                float base = pitch(note);
                float second = base * exp2((e[-1] - 128) / 1536.);
                v.da = base * (.5f / rate);
                v.db = second * (.5f / rate);
                v.a = v.b = v.pos = v.level = 0;
                v.attack = v.decay = v.sustain = v.release = 0;
                v.filter.reset();
                v.active = true;
            }
        }
        return false;
    }
    int attack = e[0] * 441, decay = e[1] * 441, sustain = e[3] * 4410, release = e[4] * 441;
    float level = e[2] / 256.f;
    float mul = exp2((p[0] - 128) * double(.1f) / 12.);
    float cutoff = e[6] * (22050.f / 255), resonance = e[7] / 256.f;
    float speed = (256. / e[8]) * double(1.f / rate);
    float gain1 = p[3] * (1.f / 255), gain2 = p[4] * (1.f / 255);
    bool played = false;
    for (Tone &v : pool.v)
        if (v.active) {
            played = true;
            double da = double(v.da) * mul, db = double(v.db) * mul;
            for (int i = 0; i < 2 * n; i += 2) {
                float x;
                if (saw)
                    x = (v.s[0].run(da) + v.s[1].run(db)) * .5f;
                else {
                    float q = osc(v.a, p[1]) * gain1;
                    x = (q + double(osc(v.b, p[2])) * gain2) * .5;
                    double a = da + v.a;
                    v.a = a > 1 ? a - 1 : a;
                    v.b = db + v.b;
                    if (v.b > 1) v.b -= 1;
                }
                if (e[5]) {
                    v.filter.recalc(cutoff + double(env(v.pos, e[9] * 255)) * e[10] * 100., resonance);
                    x = v.filter.run(x, e[5]);
                }
                v.pos += speed;
                double gain;
                if (v.release) {
                    gain = double(v.release) / release * v.level;
                    if (!--v.release) {
                        v.active = false;
                        break;
                    }
                } else {
                    if (v.attack < attack)
                        v.level = double(v.attack++) / attack;
                    else if (v.decay < decay)
                        v.level = 1. - double(v.decay++) / decay * (1. - level);
                    else {
                        v.level = level;
                        if (v.sustain++ > sustain) v.release = release;
                    }
                    gain = v.level;
                }
                b[i] += gain * x;
                b[i + 1] += gain * x;
            }
        }
    return played;
}
} // namespace mvx
