#include "MV.hpp"
#include <cstdio>
#include <ctime>
#include <chrono>

int main() {
    using namespace mvx;
    using Clock = std::chrono::steady_clock;
    unsigned char graph[65536];
    auto f = fopen("build/mix.bin", "rb");
    if (!f || !fread(graph, 1, sizeof graph, f)) return 1;
    fclose(f);
    short *samples = (short *)malloc(songFrames * 4);
    auto t = Clock::now();
    auto c = clock();
    render(graph, samples);
    fprintf(stderr, "frames %d, wall %.4f, CPU %.4f\n", available,
            std::chrono::duration<double>(Clock::now() - t).count(), double(clock() - c) / CLOCKS_PER_SEC);
    return available == songFrames && fwrite(samples, 4, songFrames, stdout) == songFrames ? 0 : 2;
}
