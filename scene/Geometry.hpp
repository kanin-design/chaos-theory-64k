#pragma once
#include "Base.hpp"

namespace ct {
struct UV {
    float x, y;

    UV mid(UV o) const { return {(x + o.x) * .5f, (y + o.y) * .5f}; }
};

struct Vec {
    float x, y, z;

    Vec operator+(Vec v) const { return {x + v.x, y + v.y, z + v.z}; }

    Vec operator-(Vec v) const { return {x - v.x, y - v.y, z - v.z}; }

    Vec operator*(float s) const { return {x * s, y * s, z * s}; }
};

inline float dot(Vec a, Vec b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec cross(Vec a, Vec b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline Vec unit(Vec a) {
    float d = sqrtf(dot(a, a));
    return d > 0 ? a * (1 / d) : Vec{};
}

inline float mix(float a, float b, float t) {
    return a + (b - a) * t;
}

struct Matrix {
    float m[4][4];

    static Matrix identity() {
        Matrix r = {};
        for (int i = 0; i < 4; i++) r.m[i][i] = 1;
        return r;
    }

    Vec point(Vec v) const {
        auto f = [&](const float *p) { return p[0] * v.x + p[1] * v.y + p[2] * v.z + p[3]; };
        return {f(m[0]), f(m[1]), f(m[2])};
    }

    Matrix operator*(const Matrix &v) const {
        Matrix t = {};
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
                for (int k = 0; k < 4; k++) t.m[i][j] += m[i][k] * v.m[k][j];
        return t;
    }
};

struct Skin {
    Color color;
    u8 tex, blend, alpha, flags;
};

enum SkinFlags { Cull = 1, Reflect = 2, Inherit = 4 };

struct Vertex {
    Vec p;
    UV uv;

    // Geometry uses a normal. Sprites and post effects need UV2 and RGBA.
    union {
        Vec n;

        struct {
            UV uv2;
            Color tint;
        };
    };

    static Vertex sprite(Vec p, UV uv, Color color, UV aux = {}) {
        Vertex v = {};
        v.p = p;
        v.uv = uv;
        v.uv2 = aux;
        v.tint = color;
        return v;
    }
};

static_assert(sizeof(Vertex) == 32 && sizeof(Skin) == 8);

struct Span {
    int first, end;
};

extern Span models[40][2];
void buildModels(const u8 *);
void storeMesh(Skin, const Vertex *, int, const u32 *, int);
} // namespace ct
