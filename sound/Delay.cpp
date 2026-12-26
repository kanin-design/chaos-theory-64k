#include "MV.hpp"

namespace mvx {
static constexpr int span = rate * 2;
static constexpr float tiny = 1.e-24f;

struct Line {
    float z[span];
    int pos;
};

bool delay(Machine &m, float *b, int n) {
    // Six fixed stereo lines. The two center controls in this version of
    // MVX are stored in the file but not read by its renderer.
    struct Pair {
        Line lr[2];
    };

    auto &s = m.get<Pair>();
    if (!b) {
        memcpy(m.p, m.row, 10);
        return true;
    }
    for (int j = 0; j < 2; j++) {
        auto &line = s.lr[j];
        const U8 *p = m.p + j;
        double dry = p[0] / 255., wet = p[2] / 255., feedback = p[8] / 255.;
        int end = p[4] * 340;
        for (int k = j; k < n * 2; k += 2) {
            float &old = line.z[line.pos];
            float x = b[k];
            b[k] = x * dry + old * wet + tiny;
            old = float(x + feedback * old) + tiny;
            if (++line.pos >= end) line.pos = 0;
        }
    }
    return true;
}

bool flange(Machine &m, float *b, int n) {
    struct State {
        Line line;
        int phase;
    };

    auto &s = m.get<State>();
    if (!b) {
        memcpy(m.p, m.row, 3);
        return true;
    }
    auto &line = s.line;
    float speed = m.p[0] * (0.2463992156862745 / rate);
    for (int i = 0; i < 2 * n; i += 2) {
        double d = m.p[1] * (sin(double(speed) * s.phase++) + 1.);
        float f = d - int(d);
        int a = int(line.pos + double(span) - d) % span;
        double y = (1. - f) * line.z[a] + double(f) * line.z[a ? a - 1 : span - 1] + tiny;
        line.z[line.pos] = b[i];
        if (++line.pos == span) line.pos = 0;
        // Every flange uses the additive mode in this project.
        b[i] += y;
        b[i + 1] += y;
    }
    return true;
}
} // namespace mvx
