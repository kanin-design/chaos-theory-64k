#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

namespace mvx {
using U8 = uint8_t;
constexpr int rate = 44100, songFrames = 24889 * (rate / 100);
extern int available;
void render(const U8 *stream, short *out);

struct Filter {
    float f, q, low, band;
    void reset();
    void recalc(float hz, float resonance);
    float run(float input, int mode);
};

void initTables();
float osc(float phase, int wave);
float env(float t, unsigned short curve);
float noise();
float pitch(int note);

struct Machine {
    int id, tracks, cols, tick;
    const U8 *samples;
    U8 row[19], p[19];
    void *state;

    template <class T> T &get() {
        if (!state) state = calloc(1, sizeof(T));
        return *static_cast<T *>(state);
    }
};

using Processor = bool(Machine &, float *, int);
Processor drum, disto, filter, delay, comp, sweep, flange, eq, sampler;
} // namespace mvx
