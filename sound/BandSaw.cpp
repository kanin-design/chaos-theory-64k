#include "Tone.hpp"

namespace mvx {
float Saw::run(double delta) {
    if (phase >= 1 || !step) {
        if (phase >= 1) phase -= 1;
        step = delta;
        period = 1. / delta;
        double half = .5 / delta;
        harmonics = floor(half) + 1;
        rolloff = exp2(-1. / float(half));
        edge = pow(double(rolloff), double(harmonics));
    }
    double x = phase * double(float(2 * M_PI));
    float c = cos(x);
    double a = x * harmonics;
    phase += step;
    double h = 1 - edge * cos(a) - rolloff * (c - edge * cos(a - x));
    double d = h / ((1 + double(rolloff) * (rolloff - 2. * c)) * period) - step;
    constexpr float pole = .999371878f;
    out = (d + previous) * .5 + double(pole) * out;
    previous = d;
    return out;
}
} // namespace mvx
