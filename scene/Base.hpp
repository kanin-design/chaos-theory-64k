#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <cstdlib>

namespace ct {
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using i16 = int16_t;

template <class T> inline T get(const u8 *p) {
    T v;
    memcpy(&v, p, sizeof(v));
    return v;
}

struct Reader {
    const u8 *p;

    template <class T> T read() {
        auto v = get<T>(p);
        p += sizeof(T);
        return v;
    }

    int byte() { return *p++; }

    int word() { return read<u16>(); }

    float real() {
        u32 b = u32(word()) << 16;
        float f;
        memcpy(&f, &b, 4);
        return f;
    }
};

struct Random {
    u32 seed;

    int next() {
        seed = 214013u * seed + 2531011u;
        return (seed >> 16) & 32767;
    }
};

union Color {
    u32 word;
    u8 ch[4];

    struct {
        u8 r, g, b, a;
    };
};

constexpr int material(int group, int slot) {
    return 1 + group * 8 + slot;
}

inline u8 clip(int x) {
    return u8(std::clamp(x, 0, 255));
}

void makeTextures(const u8 *program);
void upload(int id, int w, const u32 *pixels);
extern u32 *maps[73];

// The four logos and the captions.
constexpr bool isWords(int id) {
    return (id >= 33 && id <= 36) || id == 47 || (id >= 49 && id <= 72);
}

void letters(u32 *, int, const u8 *);

} // namespace ct
