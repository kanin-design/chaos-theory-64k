#pragma once
#include "MV.hpp"

namespace mvx {
// MVX Sweep-B and BandSaw use the same pair of stealable voices per track,
// envelopes and state variable filter. BandSaw keeps its oscillators running
// over retriggers, while Sweep-B resets the two wavetable phases.
struct Saw {
    float phase, step, period, harmonics, rolloff, edge, previous, out;
    float run(double delta);
};

struct Tone {
    float a, b, da, db, pos, level;
    int attack, decay, sustain, release;
    bool active;
    Filter filter;
    Saw s[2];
};
} // namespace mvx
