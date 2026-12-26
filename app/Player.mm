// The launcher, the show and the test exports. The audio device drives the clock.
#import <MetalKit/MetalKit.h>
#import <AudioToolbox/AudioToolbox.h>
#import <AudioUnit/AudioUnit.h>
#include <algorithm>
#include <atomic>
#include <mach/mach_time.h>
#include "Metal.hpp"
#include "MV.hpp"
#include "Layout.hpp"
#include "Menu.hpp"
extern const unsigned char bundle[] asm("section$start$__TEXT$__ctdata");

namespace {
using namespace mvx;
constexpr int perTick = rate / 100;
constexpr double lengthSeconds = double(songFrames) / rate;
std::atomic<int> cursor;
std::atomic<bool> paused;
bool hidden, muted;
// Frames that reached the display and the GPU time they took, since the counter last changed.
std::atomic<int> shownFrames, timedFrames;
std::atomic<double> gpuTime, lastShown;
AudioUnit unit;
// Song frame minus host time, in song frames. Zero while the sound stands still.
std::atomic<double> epoch;
short pcm[2 * songFrames];

double hostSeconds(uint64_t ticks) {
    static mach_timebase_info_data_t base;
    if (!base.denom) mach_timebase_info(&base);
    return double(ticks) * base.numer / base.denom * 1e-9;
}

// The song frame that is audible right now. Reading the device's own time
// between its buffers keeps the picture from stepping with them.
double heard() {
    double at = cursor.load(), e = epoch.load();
    return e ? std::clamp(e + hostSeconds(mach_absolute_time()) * rate, std::max(0., at - rate / 2), at) : at;
}

void seek(double frame) {
    epoch = 0;
    cursor = int(std::clamp(frame, 0., double(songFrames - perTick)));
}

void volume(float v) {
    AudioUnitSetParameter(unit, kHALOutputParam_Volume, kAudioUnitScope_Global, 0, muted || hidden ? 0 : v,
                          0);
}

void synth(void *) {
    render(bundle + layout::graph, pcm);
}

void setupMetal(id<MTLDevice> gpu, int w, int h) {
    ct::startMetal(gpu, w, h, (const char *)bundle + layout::metal, bundle + layout::tiles,
                   bundle + layout::models, bundle + layout::worlds, bundle + layout::show);
}

// Only advance the clock after a complete audio buffer is ready. A simultaneous
// seek wins the compare-and-exchange. This callback never allocates or waits.
OSStatus fill(void *, AudioUnitRenderActionFlags *, const AudioTimeStamp *when, UInt32, UInt32 count,
              AudioBufferList *out) {
    auto dst = static_cast<int *>(out->mBuffers[0].mData);
    int at = cursor.load();
    int n = std::min(int(count), songFrames - at);
    if (!paused && at + n <= __atomic_load_n(&available, __ATOMIC_ACQUIRE)) {
        memcpy(dst, pcm + at * 2, n * 4);
        double base = at - hostSeconds(when->mHostTime) * rate;
        if (cursor.compare_exchange_strong(at, at + n)) {
            epoch = base;
            dst += n;
            count -= n;
        }
    } else
        epoch = 0;
    memset(dst, 0, count * 4);
    return noErr;
}

void prepare() {
    AudioComponentDescription d = {kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput,
                                   kAudioUnitManufacturer_Apple};
    AudioStreamBasicDescription f = {
        rate, kAudioFormatLinearPCM, kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked, 4, 1, 4, 2,
        16};
    AURenderCallbackStruct fn = {fill, nullptr};
    if (AudioComponentInstanceNew(AudioComponentFindNext(nullptr, &d), &unit) ||
        AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f) ||
        AudioUnitSetProperty(unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &fn,
                             sizeof fn) ||
        AudioUnitInitialize(unit))
        exit(5);
}

int exportFrames(id<MTLDevice> gpu, int argc, const char **argv) {
    constexpr int w = 640, h = 360;
    setupMetal(gpu, w, h);
    auto d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                width:w
                                                               height:h
                                                            mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget;
    d.storageMode = MTLStorageModeShared;
    auto dest = [gpu newTextureWithDescriptor:d];
    static unsigned char pixels[w * h * 4];
    for (int i = 2; i < argc; i++) @autoreleasepool {
            int t = atoi(argv[i]);
            if (unsigned(t) >= songFrames / perTick) return 2;
            auto cmd = ct::render(dest, t);
            [cmd commit];
            [cmd waitUntilCompleted];
            if (cmd.status != MTLCommandBufferStatusCompleted) return 3;
            [dest getBytes:pixels bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
            if (fwrite(pixels, sizeof pixels, 1, stdout) != 1) return 4;
        }
    return 0;
}
} // namespace

@interface CTWindow : NSWindow
@end
@implementation CTWindow

- (BOOL)canBecomeKeyWindow {
    return YES;
}

- (NSRect)constrainFrameRect:(NSRect)r toScreen:(NSScreen *)screen {
    return r;
}

@end

@interface CTView : MTKView {
  @public
    Menu menu;
    // The mode asked for, the mode on screen and how far the picture is faded out.
    bool want, playing, full;
    int shown;
    float dim, ui;
    double last, preview, counted, countedShown;
    NSRect home;
    id awake;
}
@end
@implementation CTView

- (BOOL)acceptsFirstResponder {
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)e {
    return YES;
}

- (void)windowWillClose:(NSNotification *)note {
    [NSApp terminate:nil];
}

- (void)fullScreen:(bool)on {
    if (on == full) return;
    full = on;
    auto w = self.window;
    if (on) home = w.frame;
    w.styleMask = on ? NSWindowStyleMaskBorderless : frameStyle | (playing ? NSWindowStyleMaskResizable : 0);
    if (!hidden) {
        NSApp.presentationOptions =
            on ? NSApplicationPresentationHideDock | NSApplicationPresentationHideMenuBar : 0;
        on ? [NSCursor hide] : [NSCursor unhide];
    }
    [w setFrame:on ? w.screen.frame : home display:YES];
    [w makeFirstResponder:self];
}

// Runs while the picture is black.
- (void)change {
    if (playing != want) {
        playing = want;
        if (playing) {
            int h = lineCounts[menu.pick[Lines]];
            ct::resize(h * 16 / 9, h);
            seek(chapters[menu.pick[Chapter]].start * double(perTick));
            muted = menu.pick[Sound];
            paused = false;
            awake = [[[NSProcessInfo processInfo]
                beginActivityWithOptions:NSActivityUserInitiated | NSActivityIdleDisplaySleepDisabled
                                  reason:@"Playing"] retain];
            home = self.window.frame;
            if (menu.pick[Display]) {
                self.window.styleMask |= NSWindowStyleMaskResizable;
                self.window.contentAspectRatio = NSMakeSize(16, 9);
            } else
                [self fullScreen:true];
            if (AudioOutputUnitStart(unit)) exit(6);
            counted = 0;
        } else {
            AudioOutputUnitStop(unit);
            [[NSProcessInfo processInfo] endActivity:awake];
            [awake release];
            [self fullScreen:false];
            auto w = self.window;
            w.styleMask = frameStyle;
            NSRect r = w.frame;
            r = NSMakeRect(NSMidX(r) - menuWidth / 2, NSMidY(r) - menuHeight / 2, menuWidth, menuHeight);
            [w setFrame:r display:YES];
            [w makeFirstResponder:self];
            ct::resize(1920, 1080);
        }
    }
    shown = menu.pick[Chapter];
    preview = chapters[shown].from * .01;
}

- (void)press:(Hit)hit clicks:(int)clicks {
    if (hit.group == Start || (hit.group == Chapter && clicks == 2)) want = true;
    if (hit.group < Start) menu.pick[hit.group] = hit.index;
    menu.refresh();
}

- (Hit)under:(NSEvent *)e {
    auto p = [self convertPoint:e.locationInWindow fromView:nil];
    p.y = self.bounds.size.height - p.y;
    return want || playing ? Hit{} : menu.at(p);
}

- (void)mouseDown:(NSEvent *)e {
    auto hit = [self under:e];
    if (hit.group != None)
        [self press:hit clicks:int(e.clickCount)];
    else if (!full)
        [self.window performWindowDragWithEvent:e];
}

- (void)mouseMoved:(NSEvent *)e {
    auto hit = [self under:e];
    [hit.group == None ? NSCursor.arrowCursor : NSCursor.pointingHandCursor set];
    menu.over = hit;
    menu.refresh();
}

- (void)key:(int)key {
    int step = key == 124 ? 1 : key == 123 ? -1 : 0;
    if (key == 12 || (key == 53 && !playing)) [NSApp terminate:nil];
    if (want != playing) return;
    if (key == 46) {
        muted = menu.pick[Sound] ^= 1;
    } else if (key == 8) {
        menu.pick[Counter] ^= 1;
    } else if (!playing) {
        if (key == 36 || key == 76 || key == 49) want = true;
        if (key == 3) menu.pick[Display] ^= 1;
        menu.pick[Chapter] = std::clamp(menu.pick[Chapter] + step, 0, chapterCount - 1);
    } else {
        if (key == 53) want = false;
        if (key == 3) [self fullScreen:!full];
        if (key == 15) seek(0);
        if (step) seek(heard() + step * 5 * mvx::rate);
        if (key == 49) {
            if (!paused) {
                double at = heard();
                paused = true;
                seek(at);
            } else
                paused = false;
        }
    }
    menu.refresh();
}

- (void)keyDown:(NSEvent *)e {
    [self key:e.keyCode];
}

- (void)mtkView:(MTKView *)view drawableSizeWillChange:(CGSize)size {
}

- (void)drawInMTKView:(MTKView *)view {
    @autoreleasepool {
        double now = CACurrentMediaTime();
        float dt = std::min(now - last, .05);
        last = now;
        double at = heard();
        if (playing && cursor.load() >= mvx::songFrames && at >= mvx::songFrames - perTick) want = false;
        bool change = want != playing;
        if (!playing && !change) {
            preview += dt;
            change = shown != menu.pick[Chapter] || preview * 100 >= chapters[shown].to;
        }
        dim = std::clamp(dim + (change ? 6 : -3) * dt, 0.f, 1.f);
        ui = std::clamp(ui + (want || playing ? -6 : 3) * dt, 0.f, 1.f);
        if (change && dim == 1) {
            [self change];
            at = cursor.load();
        }
        if (playing) volume(1 - dim);
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        menu.fade(dim, ui);
        // Twice a second. The first reading covers a whole interval.
        if (now - counted >= .5) {
            int n = shownFrames.exchange(0), m = timedFrames.exchange(0);
            double g = gpuTime.exchange(0), latest = lastShown, span = latest - countedShown;
            countedShown = latest;
            bool fresh = counted && playing;
            counted = playing ? now : 0;
            if (fresh)
                menu.measure(n ? int(n / span + .5) : 0, m ? g / m * 1000 : 0, lineCounts[menu.pick[Lines]],
                             self.bounds.size);
            menu.plate.hidden = menu.pick[Counter] || !fresh;
        }
        if (menu.pick[Counter] || !playing) menu.plate.hidden = YES;
        [CATransaction commit];
        auto d = view.currentDrawable;
        if (!d) return;
        double tick = playing ? at / perTick : preview * 100;
        auto cmd = ct::render(d.texture, int(tick), tick - int(tick), !playing);
        [d addPresentedHandler:^(id<MTLDrawable> frame) {
            if (frame.presentedTime) {
                lastShown = frame.presentedTime;
                ++shownFrames;
            }
        }];
        [cmd addCompletedHandler:^(id<MTLCommandBuffer> done) {
            double t = gpuTime.load(), add = done.GPUEndTime - done.GPUStartTime;
            while (!gpuTime.compare_exchange_weak(t, t + add));
            ++timedFrames;
        }];
        [cmd presentDrawable:d];
        [cmd commit];
    }
}

@end

namespace {
CTView *launch(id<MTLDevice> gpu) {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:hidden ? NSApplicationActivationPolicyAccessory
                                      : NSApplicationActivationPolicyRegular];
    prepare();
    setupMetal(gpu, 768, 432);
    NSRect rect = NSMakeRect(0, 0, menuWidth, menuHeight);
    auto window = [[CTWindow alloc] initWithContentRect:rect
                                              styleMask:frameStyle
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
    window.title = @"Chaos Theory";
    window.titleVisibility = NSWindowTitleHidden;
    window.titlebarAppearsTransparent = YES;
    window.backgroundColor = NSColor.blackColor;
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    window.acceptsMouseMovedEvents = YES;
    auto view = [[CTView alloc] initWithFrame:rect device:gpu];
    view.preferredFramesPerSecond = 60;
    view.delegate = (id)view;
    window.delegate = (id)view;
    window.contentView = view;
    view->menu.build(view.layer, window.backingScaleFactor, gpu);
    ct::resize(1920, 1080);
    view->dim = 1;
    view->shown = -1;
    [window center];
    [window makeFirstResponder:view];
    return view;
}
} // namespace

int main(int argc, const char **argv) {
    @autoreleasepool {
        auto option = [&](const char *s) {
            for (int i = 1; i < argc; i++)
                if (!strcmp(argv[i], s)) return i;
            return 0;
        };
        auto value = [&](const char *s) {
            int i = option(s);
            return i && i + 1 < argc ? atof(argv[i + 1]) : -1.;
        };
        if (option("--license")) {
            fputs((const char *)bundle + layout::notice, stdout);
            return 0;
        }
        if (option("--pcm")) {
            synth(nullptr);
            return fwrite(pcm, 4, mvx::songFrames, stdout) != mvx::songFrames;
        }
        auto gpu = MTLCreateSystemDefaultDevice();
        if (!gpu) return 3;
        if (option("--frames") == 1) return exportFrames(gpu, argc, argv);
        dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), nullptr, synth);
        auto view = launch(gpu);
        auto &pick = view->menu.pick;
        for (int i = 0; i < 4; i++)
            if (value("--lines") == lineCounts[i]) pick[Lines] = i;
        if (option("--window")) pick[Display] = 1;
        if (option("--mute")) pick[Sound] = 1;
        if (option("--no-fps")) pick[Counter] = 1;
        double start = value("--start");
        if (start >= 0 || option("--play")) {
            view->want = true;
            [view change];
            seek(start * mvx::rate);
        }
        view->menu.refresh();
        [view.window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        [NSApp run];
    }
    return 0;
}
