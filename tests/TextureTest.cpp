#include "Base.hpp"
#include <cstdio>
#include <ctime>
#include <arm_acle.h>
#include <chrono>

namespace ct {
void upload(int id, int w, const u32 *p) {}

void textureCheck(int group, int j, int op, int target, int n, const u32 *p) {
    u32 x = 0;
    for (int i = 0; i < n; i += 2) x = __crc32cd(x, get<uint64_t>((const u8 *)(p + i)));
    fprintf(stderr, "tex %d %d %d %d %d %08x\n", group, j, op, target, n, x);
}
} // namespace ct

int main(int argc, char **argv) {
    auto f = fopen(argv[1], "rb");
    if (!f) return 1;
    unsigned char buf[65536];
    auto n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (n == 0) return 2;
    double cpu = clock();
    auto s = std::chrono::steady_clock::now();
    ct::makeTextures(buf);
    auto dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - s);
    fprintf(stderr, "textures wall %.4f cpu %.4f\n", dt.count(), (clock() - cpu) / CLOCKS_PER_SEC);
}
