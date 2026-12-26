#include "MV.hpp"

namespace mvx {
void gsm(const U8 *, int, short *);

namespace {
struct Sample {
    short *pcm;
    int len;
};

struct Voice {
    Sample *sample;
    float pos, step, amp;
    bool on;
};

struct Bank {
    Sample slot[4];
    Voice voices[4];
};
} // namespace

bool sampler(Machine &m, float *b, int n) {
    Bank &s = m.get<Bank>();
    if (!b) {
        if (!m.tick) {
            const U8 *p = m.samples;
            for (auto &a : s.slot) {
                int blocks = *p++;
                a.len = blocks * 320;
                a.pcm = (short *)calloc(a.len + 1, 2);
                gsm(p, blocks, a.pcm);
                p += blocks * 65;
            }
        }
        for (int t = 0; t < m.tracks; t++) {
            auto row = m.row + t * 5;
            int note = row[0];
            if (!note) continue;
            Voice *pair = s.voices + t * 2;
            if (note == 255) {
                pair[0].on = pair[1].on = false;
                continue;
            }
            auto &v = pair[pair[0].on];
            int slot = row[1];
            if (slot >= 4) {
                v.on = false;
                continue;
            }
            Sample &a = s.slot[slot];
            v = {&a, 0, float(double(pitch(note)) / pitch(65) * (8000. / rate)),
                 float(row[2] ? row[2] : 128) / 128, true};
        }
        return false;
    }
    bool played = false;
    for (auto &v : s.voices)
        if (v.on) {
            played = true;
            Sample &a = *v.sample;
            for (int i = 0; i < n * 2; i += 2) {
                double x = a.pcm[int(v.pos)] * double(1.f / 32767) * v.amp;
                b[i] += x;
                b[i + 1] += x;
                v.pos += v.step;
                if (v.pos > a.len) {
                    v.on = false;
                    break;
                }
            }
        }
    return played;
}
} // namespace mvx
