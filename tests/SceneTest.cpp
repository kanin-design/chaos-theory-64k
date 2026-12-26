// Metal-independent capacity and bounds checks, including direct seeks.
#include "View.hpp"
#include "Layout.hpp"
#include <cstdio>
#include <cassert>

namespace ct {
int width = 1280, height = 720;
static Vertex scratch[270000];
static int pushes, meshes;
static long draws, vertices;
static bool seen[79];

void upload(int id, int w, const u32 *) {
    assert(id > 0 && id < 73 && !seen[id]);
    seen[id] = true;
}

void storeMesh(Skin s, const Vertex *v, int n, const u32 *ix, int count) {
    assert(n > 0 && n <= 270000 && count <= 270000 && meshes++ < 67);
    for (int i = 0; i < count; i++) assert(ix[i] < unsigned(n));
}

void clear(int, Color) {}

void capture(int id, int, int, bool) {
    assert(id >= 73 && id < 79);
    seen[id] = true;
}

void flat() {
    assert(!pushes);
}

void perspective(Rect viewport, const Camera &c, float aspect, const Light *, int n) {
    assert(n <= 2 && !pushes && c.fov > 0 && aspect > 0 && std::isfinite(aspect));
}

void push(const Matrix &) {
    assert(++pushes < 4);
}

void pop() {
    assert(--pushes >= 0);
}

void drawModel(Span s, Color, int) {
    assert(s.first >= 0 && s.end <= meshes);
    draws += s.end - s.first;
}

Vertex *reserve(int n) {
    assert(n >= 0 && n <= 270000);
    return scratch;
}

void submit(Paint p, int n, int) {
    assert(p.blend >= 0 && p.blend < 256 && p.texture >= 0 && p.texture < 79 && p.aux >= 0 && p.aux < 79);
    draws++;
    vertices += n;
}
} // namespace ct

int main(int argc, char **argv) {
    using namespace ct;
    static u8 data[65536];
    FILE *f = fopen("build/release/assets.bin", "rb");
    assert(f);
    size_t size = fread(data, 1, sizeof data, f);
    fclose(f);
    assert(size > layout::notice && size < sizeof data);
    makeTextures(data + layout::tiles);
    buildModels(data + layout::models);
    assert(meshes == 67);
    prepareWorlds(data + layout::worlds);
    assert(rng.seed == 0x27ab48ed);
    startTimeline(data + layout::show);
    int step = argc > 1 ? atoi(argv[1]) : 5;
    assert(step > 0);
    for (int i = 0; i < 24889; i += step) {
        show(i);
        assert(!pushes);
    }
    for (int i : {24888, 0, 18303, 199, 10800, 10800, 7100, 15222, 24350, 0, 24888}) {
        show(i);
        assert(!pushes);
    }
    printf("Scene walk passed with %d meshes, %ld draws and %ld generated vertices\n", meshes, draws,
           vertices);
}
