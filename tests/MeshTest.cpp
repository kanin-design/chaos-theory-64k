#include "Geometry.hpp"
#include <cstdio>
#include <chrono>
#include <ctime>

namespace ct {
void upload(int, int, const u32 *) {}

void textureCheck(int, int, int, int, int, const u32 *) {}

void storeMesh(Skin s, const Vertex *v, int n, const u32 *indices, int count) {
    extern unsigned sum32(const void *, int);

    struct Old {
        Vec p, normal;
        UV uv, aux;
        Color tint;
        u32 pad;
    };

    static Old wide[270000];
    for (int i = 0; i < count; i++) {
        auto j = indices[i];
        if (j >= n) abort();
        auto &a = v[j];
        wide[i] = {a.p, a.n, a.uv, {}, {0xffffffffu}, 0};
    }
    fprintf(stderr, "batch %d 3 %08x\n", count, sum32(wide, count * sizeof(Old)));
    fprintf(stderr, "stored %d %d\n", n, count);
}
} // namespace ct

int main(int argc, char **argv) {
    static unsigned char b[65536];
    auto read = [&](int i) {
        auto f = fopen(argv[i], "rb");
        if (!f) abort();
        auto n = fread(b, 1, sizeof(b), f);
        if (!n) abort();
        fclose(f);
    };
    read(1);
    ct::makeTextures(b);
    read(2);
    double cpu = clock();
    auto t = std::chrono::steady_clock::now();
    ct::buildModels(b);
    fprintf(stderr, "models wall %.4f cpu %.4f\n",
            std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(),
            (clock() - cpu) / CLOCKS_PER_SEC);
}
