#define main playerMain
#include "../app/Player.mm"
#undef main
#include <stdio.h>

int main(int argc, char **argv) {
    @autoreleasepool {
        const char *opt[] = {"ct", "--license", nullptr};
        freopen("/dev/null", "wb", stdout);
        playerMain(2, opt);
        int w = argc > 1 ? atoi(argv[1]) : 640, h = w * 9 / 16;
        int stride = argc > 2 ? atoi(argv[2]) : 25;
        auto gpu = MTLCreateSystemDefaultDevice();
        double started = CACurrentMediaTime();
        setupMetal(gpu, w, h);
        fprintf(stderr, "loaded %.5f\n", CACurrentMediaTime() - started);
        auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                       width:w
                                                                      height:h
                                                                   mipmapped:NO];
        desc.usage = MTLTextureUsageRenderTarget;
        auto target = [gpu newTextureWithDescriptor:desc];
        for (int r = 0; r < 2; r++) {
            for (int tick = 0; tick < 24889; tick += stride) @autoreleasepool {
                    double t = CACurrentMediaTime();
                    auto cmd = ct::render(target, tick);
                    double enc = CACurrentMediaTime();
                    [cmd commit];
                    [cmd waitUntilCompleted];
                    double done = CACurrentMediaTime();
                    if (cmd.status != MTLCommandBufferStatusCompleted) return 3;
                    fprintf(stderr, "%d %d %.3f %.3f %.3f %.3f\n", r, tick, 1000 * (done - t),
                            1000 * (enc - t), 1000 * (done - enc),
                            1000 * (cmd.GPUEndTime - cmd.GPUStartTime));
                }
        }
    }
}
