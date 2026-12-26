#pragma once
#include "Geometry.hpp"

namespace ct {
struct Rect {
    int x, y, w, h;
};

struct Light {
    Vec ambient, diffuse, direction;
};

struct Camera {
    Vec eye, target, up, x, y;
    float roll, fov;
};

enum Primitives { Lines = 1, Triangles = 3, Strip = 4 };

enum Depth { Off = 0, Read = 1, Write = 2 };

// The draw interface describes the operations actually present in this show.
struct Paint {
    int texture, blend, depth;
    int aux = 0, combine = 0;
};

constexpr int copyBlend = 1, addBlend = 0x11, fadeBlend = 0x54, firstCapture = 73;
extern int width, height;
void clear(int bits, Color c);
void capture(int id, int tx, int ty, bool replace = false);
void flat();
void perspective(Rect viewport, const Camera &, float aspect, const Light *, int);
void push(const Matrix &);
void pop();
void drawModel(Span, Color, int pass);
Vertex *reserve(int n);
void submit(Paint, int count, int primitive = Triangles);
void prepareWorlds(const u8 *);
void resetParticles();
void advance(int world, int animation, float t, int ms, bool reset);
void display(int world, int camera, int animation, float cameraTime, float animationTime, bool transient,
             Rect viewport, float aspect, Vec jitter, Vec targetJitter);
extern Random rng;
void startTimeline(const u8 *);
void fitTimeline();
// The part is the fraction of a tick, which keeps motion even on any display.
// Bare leaves out captions, logos and full-screen flashes for the launcher.
void show(int time, float part = 0, bool bare = false);
} // namespace ct
