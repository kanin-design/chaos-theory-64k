// Drives the launcher and the show through their own handlers, silent and without a window on screen.
#define main playerMain
#include "../app/Player.mm"
#undef main
#include <unistd.h>
#include <string>

namespace ct {
extern int height;
}

static CTView *view;
static int faults;

static void check(bool ok, const char *what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    faults += !ok;
}

// The picture and the menu over it, as the window shows them.
static void shot(const char *path) {
    int w = menuWidth * 2, h = menuHeight * 2;
    auto d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                width:w
                                                               height:h
                                                            mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget;
    d.storageMode = MTLStorageModeShared;
    auto t = [view.device newTextureWithDescriptor:d];
    double tick = view->playing ? heard() / perTick : view->preview * 100;
    auto c = ct::render(t, int(tick), 0, !view->playing);
    [c commit];
    [c waitUntilCompleted];
    auto pixels = (unsigned *)malloc(w * h * 4);
    [t getBytes:pixels bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
    auto space = CGColorSpaceCreateDeviceRGB();
    auto g = CGBitmapContextCreate(pixels, w, h, 8, w * 4, space,
                                   unsigned(kCGImageAlphaNoneSkipFirst) | kCGBitmapByteOrder32Little);
    // The system's own compositor draws the layers, over a parent that is not flipped, like the view's.
    static CALayer *world;
    static CARenderer *compositor;
    auto root = view->menu.root;
    if (!world) {
        world = [[CALayer layer] retain];
        world.frame = CGRectMake(0, 0, menuWidth, menuHeight);
        world.transform = CATransform3DMakeScale(2, 2, 1);
        world.anchorPoint = world.position = CGPointZero;
        [root removeFromSuperlayer];
        [world addSublayer:root];
        [view->menu.plate removeFromSuperlayer];
        [world addSublayer:view->menu.plate];
    }
    auto back = CGBitmapContextCreateImage(g);
    world.contents = (id)back;
    static auto queue = [view.device newCommandQueue];
    auto over = [view.device newTextureWithDescriptor:d];
    compositor = [CARenderer rendererWithMTLTexture:over options:@{kCARendererMetalCommandQueue : queue}];
    [compositor retain];
    compositor.layer = world;
    compositor.bounds = CGRectMake(0, 0, w, h);
    [CATransaction flush];
    [compositor beginFrameAtTime:CACurrentMediaTime() timeStamp:nullptr];
    [compositor addUpdateRect:compositor.bounds];
    [compositor render];
    [compositor endFrame];
    auto wait = [queue commandBuffer];
    [wait commit];
    [wait waitUntilCompleted];
    [over getBytes:pixels bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
    // It draws from the bottom up.
    for (int y = 0; y < h / 2; y++)
        std::swap_ranges(pixels + y * w, pixels + y * w + w, pixels + (h - 1 - y) * w);
    auto image = CGBitmapContextCreateImage(g);
    auto rep = [[NSBitmapImageRep alloc] initWithCGImage:image];
    [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(path)
                                                                            atomically:YES];
    free(pixels);
}

static void run(double seconds) {
    double end = CACurrentMediaTime() + seconds;
    while (CACurrentMediaTime() < end) @autoreleasepool {
            [view drawInMTKView:view];
            [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.012]];
        }
}

static void click(int group, int index, int n = 1) {
    for (int i = 0; i < view->menu.count; i++) {
        auto h = view->menu.hits[i];
        if (h.group == group && h.index == index) {
            auto found = view->menu.at(CGPointMake(CGRectGetMidX(h.box), CGRectGetMidY(h.box)));
            check(found.group == group && found.index == index, "hit area");
            [view press:found clicks:n];
        }
    }
}

// Mean brightness, 0 to 255, along each stretch that runs behind the menu.
static void flicker() {
    auto d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                width:160
                                                               height:90
                                                            mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget;
    d.storageMode = MTLStorageModeShared;
    auto t = [view.device newTextureWithDescriptor:d];
    static unsigned char p[160 * 90 * 4];
    for (auto &c : chapters) {
        double was = -1, jump = 0, lo = 255, hi = 0;
        int at = 0, jumps = 0;
        for (int k = c.from; k < c.to; k += 3) @autoreleasepool {
                auto b = ct::render(t, k, 0, true);
                [b commit];
                [b waitUntilCompleted];
                [t getBytes:p bytesPerRow:640 fromRegion:MTLRegionMake2D(0, 0, 160, 90) mipmapLevel:0];
                double m = 0;
                for (int i = 0; i < 160 * 90; i++)
                    m += .11 * p[4 * i] + .59 * p[4 * i + 1] + .3 * p[4 * i + 2];
                m /= 160 * 90;
                double j = was < 0 ? 0 : fabs(m - was);
                if (j > 8) jumps++;
                if (j > jump) jump = j, at = k;
                was = m;
                lo = std::min(lo, m);
                hi = std::max(hi, m);
            }
        printf("behind %5d-%5d  brightness %5.1f-%5.1f  largest step %5.1f at %d, %d over 8\n", c.from, c.to,
               lo, hi, jump, at, jumps);
    }
}

int main(int argc, char **argv) {
    @autoreleasepool {
        hidden = true;
        auto gpu = MTLCreateSystemDefaultDevice();
        double t0 = CACurrentMediaTime();
        dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), nullptr, synth);
        view = launch(gpu);
        view->menu.refresh();
        view.paused = YES;
        printf("launcher ready in %.0f ms\n", (CACurrentMediaTime() - t0) * 1000);
        flicker();
        run(1);
        std::string dir = argv[1];
        shot((dir + "/menu0.png").c_str());
        for (int c = 1; c < chapterCount; c++) {
            click(Chapter, c);
            run(.9);
            check(view->shown == c, "scene behind the menu");
            shot((dir + "/menu" + std::to_string(c) + ".png").c_str());
        }
        click(Lines, 2);
        click(Display, 1);
        click(Chapter, 3);
        run(.5);
        click(Start, 0);
        run(2);
        check(view->playing && ct::height == 1440, "plays at 1440 lines");
        check(fabs(heard() / mvx::rate - 88.57 - 1.75) < .3, "sound runs from the chosen scene");
        check(view->menu.root.hidden, "menu gone while playing");
        check(!view->menu.plate.hidden, "counter shows");
        printf("counter: %s\n", [[view->menu.rate.string string] UTF8String]);
        shot((dir + "/count.png").c_str());
        [view key:8];
        run(.6);
        check(view->menu.plate.hidden, "C hides the counter");
        [view key:8];
        run(1.2);
        check(!view->menu.plate.hidden, "C shows it again");
        // Frame-to-frame steps of the clock.
        double lo = 9, hi = 0, was = heard(), wall = CACurrentMediaTime();
        for (int i = 0; i < 300; i++) {
            usleep(5000);
            double a = heard(), w = CACurrentMediaTime(), e = (a - was) / mvx::rate - (w - wall);
            lo = std::min(lo, e);
            hi = std::max(hi, e);
            was = a;
            wall = w;
        }
        printf("clock error per step %.3f to %.3f ms\n", lo * 1000, hi * 1000);
        double before = heard();
        [view key:124];
        run(.3);
        check(fabs((heard() - before) / mvx::rate - 5.3) < .2, "right arrow moves five seconds");
        [view key:49];
        double p = heard();
        run(.3);
        check(paused && heard() == p, "pause holds");
        [view key:49];
        run(.3);
        check(heard() > p, "resume");
        [view key:15];
        run(.2);
        check(heard() < mvx::rate, "restart");
        [view key:3];
        run(.2);
        check(view->full && NSEqualRects(view.window.frame, view.window.screen.frame),
              "full screen covers the display");
        [view key:3];
        run(.2);
        check(!view->full && view.window.frame.size.width == menuWidth, "back to the window");
        [view key:53];
        run(1);
        check(!view->playing && view->ui == 1 && ct::height == 1080, "Esc returns to the launcher");
        click(Display, 0);
        click(Lines, 3);
        click(Chapter, 8, 2);
        run(1);
        check(view->playing && view->full && ct::height == 2160, "double click plays full screen at 4K");
        seek(songFrames - mvx::rate / 2);
        run(2);
        check(!view->playing && !view->full && view.window.frame.size.width == menuWidth,
              "the end returns to the launcher");
        check(view->menu.plate.hidden, "no counter over the launcher");
        printf("%d faults\n", faults);
        return faults;
    }
}
