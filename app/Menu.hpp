// The launcher: settings and nine places to start from, laid over the running show.
#pragma once
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#include "Metal.hpp"

namespace {
constexpr int menuWidth = 1120, menuHeight = 630, margin = 56;
constexpr auto frameStyle = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                            NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskFullSizeContentView;

// In hundredths of a second: where the part starts, a stretch without strobes to
// run behind the menu (tests/Launcher.mm measures them) and the still on the strip.
struct {
    int start, from, to, still;
} constexpr chapters[] = {
    {0, 200, 975, 3400},          {3811, 4000, 6700, 5750},     {6761, 7000, 7405, 8200},
    {8857, 9765, 10185, 9000},    {10822, 11310, 11555, 11000}, {12792, 13286, 13526, 12900},
    {14754, 14800, 15700, 15400}, {15730, 15760, 16715, 16000}, {19682, 19700, 20030, 19700},
};

constexpr int chapterCount = sizeof(chapters) / sizeof(*chapters);
constexpr int lineCounts[] = {720, 1080, 1440, 2160};

enum Group { Lines, Display, Sound, Counter, Chapter, Start, None };

struct Hit {
    CGRect box;
    int group = None, index = 0;
};

struct Menu {
    CALayer *root, *veil, *panel, *lines[5], *stills[chapterCount], *button, *plate;
    CATextLayer *options[4][4], *times[chapterCount], *go, *rate;
    Hit hits[24], over;
    int count = 0, pick[6] = {1, 0, 0, 0, 0, 0};

    static id tone(float white, float alpha = 1) {
        return (id)[NSColor colorWithSRGBRed:white green:white blue:white alpha:alpha].CGColor;
    }

    // Trebuchet, like the captions of the show.
    static NSAttributedString *text(NSString *s, float size, float kern, bool bold, NSColor *color) {
        auto font = [NSFont fontWithName:bold ? @"TrebuchetMS-Bold" : @"TrebuchetMS" size:size];
        return
            [[[NSAttributedString alloc] initWithString:s
                                             attributes:@{
                                                 NSFontAttributeName : font ?: [NSFont systemFontOfSize:size],
                                                 NSKernAttributeName : @(kern),
                                                 NSForegroundColorAttributeName : color
                                             }] autorelease];
    }

    CATextLayer *label(NSString *s, float x, float y, float size, float kern, bool bold, float alpha = 1) {
        auto t = [CATextLayer layer];
        t.contentsScale = root.contentsScale;
        // New text appears at once instead of fading over the old.
        t.actions = @{@"contents" : NSNull.null};
        t.string = text(s, size, kern, bold, NSColor.whiteColor);
        CGSize z = t.preferredFrameSize;
        t.frame = CGRectMake(x, y, ceil(z.width), ceil(z.height));
        t.opacity = alpha;
        [panel addSublayer:t];
        return t;
    }

    CALayer *box(CGRect r, id color, CALayer *in) {
        auto l = [CALayer layer];
        l.frame = r;
        l.backgroundColor = (CGColorRef)color;
        [in addSublayer:l];
        return l;
    }

    void shade(CGRect r, CGPoint to, float alpha) {
        auto g = [CAGradientLayer layer];
        g.frame = r;
        g.colors = @[ tone(0, alpha), tone(0, alpha * .7), tone(0, 0) ];
        g.startPoint = CGPointMake(to.x ? 0 : .5, to.x ? .5 : 1);
        g.endPoint = CGPointMake(to.x ? 1 : .5, to.x ? .5 : 0);
        [panel addSublayer:g];
    }

    static CGImageRef still(id<MTLDevice> gpu, int tick) {
        constexpr int w = 768, h = 432;
        static unsigned pixels[w * h];
        auto d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                    width:w
                                                                   height:h
                                                                mipmapped:NO];
        d.usage = MTLTextureUsageRenderTarget;
        d.storageMode = MTLStorageModeShared;
        auto t = [[gpu newTextureWithDescriptor:d] autorelease];
        auto c = ct::render(t, tick, 0, true);
        [c commit];
        [c waitUntilCompleted];
        [t getBytes:pixels bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
        auto space = CGColorSpaceCreateDeviceRGB();
        auto bits = CGBitmapContextCreate(pixels, w, h, 8, w * 4, space,
                                          unsigned(kCGImageAlphaNoneSkipFirst) | kCGBitmapByteOrder32Little);
        auto image = CGBitmapContextCreateImage(bits);
        CGContextRelease(bits);
        CGColorSpaceRelease(space);
        return (CGImageRef)[(id)image autorelease];
    }

    static void icon(CGImageRef art) {
        auto image = [[NSImage alloc] initWithSize:NSMakeSize(512, 512)];
        [image lockFocus];
        auto r = NSMakeRect(50, 50, 412, 412);
        [[NSBezierPath bezierPathWithRoundedRect:r xRadius:92 yRadius:92] addClip];
        CGContextDrawImage(NSGraphicsContext.currentContext.CGContext, CGRectMake(-130, 50, 732, 412), art);
        [image unlockFocus];
        NSApp.applicationIconImage = image;
        [image release];
    }

    void build(CALayer *view, float scale, id<MTLDevice> gpu) {
        root = [CALayer layer];
        root.contentsScale = scale;
        root.frame = CGRectMake(0, 0, menuWidth, menuHeight);
        // One screen's worth of black that also covers a resized window.
        veil = box(CGRectMake(-5000, -5000, 12000, 12000), tone(0), root);
        panel = box(root.frame, nil, root);
        shade(CGRectMake(0, 0, 760, menuHeight), {1, 0}, .82);
        shade(CGRectMake(0, 330, menuWidth, 300), {0, 1}, .9);
        label(@"CHAOS THEORY", margin - 3, 58, 46, 11, true);
        label(@"CONSPIRACY  2006", margin, 118, 13, 4, true, .75);

        NSString *rows[] = {@"Resolution", @"Display", @"Sound", @"FPS counter"};
        NSString *names[4][4] = {{@"720p", @"1080p", @"1440p", @"4K"},
                                 {@"Full screen", @"Window"},
                                 {@"On", @"Off"},
                                 {@"On", @"Off"}};
        for (int i = 0; i < 4; i++) {
            float x = margin + 116, y = 180 + 36 * i;
            label(rows[i], margin, y, 15, .3, false, .7);
            for (int j = 0; j < 4 && names[i][j]; j++) {
                auto t = options[i][j] = label(names[i][j], x, y, 15, .3, true);
                float w = t.frame.size.width;
                hits[count++] = {CGRectMake(x - 12, y - 8, w + 24, 36), i, j};
                x += w + 28;
            }
            lines[i] = box({}, tone(1), panel);
        }
        CGRect r = CGRectMake(margin, 340, 176, 44);
        button = box(r, tone(1), panel);
        hits[count++] = {r, Start, 0};
        go = label(@"Start", margin, 352, 16, .4, true);

        const float gap = 10, w = (menuWidth - 2 * margin - gap * (chapterCount - 1)) / chapterCount,
                    h = w * 9 / 16;
        for (int i = 0; i < chapterCount; i++) {
            float x = margin + i * (w + gap), y = 452;
            auto art = still(gpu, chapters[i].still);
            if (i == 3) icon(art);
            box(CGRectMake(x, y, w, h), tone(0), panel);
            auto s = stills[i] = box(CGRectMake(x, y, w, h), nil, panel);
            s.contents = (id)art;
            s.minificationFilter = kCAFilterTrilinear;
            int t = chapters[i].start / 100;
            times[i] =
                label([NSString stringWithFormat:@"%d:%02d", t / 60, t % 60], x, y + h + 8, 13, .3, true);
            hits[count++] = {CGRectMake(x - gap / 2, y - 8, w + gap, h + 38), Chapter, i};
        }
        lines[4] = box({}, tone(1), panel);
        label(@"Space  Pause      \u2190 \u2192  5 seconds      F  Full screen      M  Sound      C  FPS "
              @"counter      Esc  Back",
              margin, 574, 12, .3, false, .62);
        auto t = label(@"Contains bright flashes", 0, 574, 12, .3, false, .62);
        r = t.frame;
        r.origin.x = menuWidth - margin - r.size.width;
        t.frame = r;
        root.geometryFlipped = YES;
        [view addSublayer:root];
        plate = box({}, tone(0, .7), view);
        plate.hidden = YES;
        rate = label(@"", 0, 0, 14, .3, true);
        [plate addSublayer:rate];
        refresh();
        fade(1, 0);
    }

    Hit at(CGPoint p) {
        for (int i = 0; i < count; i++)
            if (CGRectContainsPoint(hits[i].box, p)) return hits[i];
        return {};
    }

    void refresh() {
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        auto level = [&](int group, int i) {
            return pick[group] == i ? 1.f : over.group == group && over.index == i ? 1.f : .64f;
        };
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4 && options[i][j]; j++) {
                options[i][j].opacity = level(i, j);
                CGRect r = options[i][j].frame;
                if (pick[i] == j)
                    lines[i].frame = CGRectMake(r.origin.x, CGRectGetMaxY(r) + 3, r.size.width, 2);
            }
        for (int i = 0; i < chapterCount; i++) stills[i].opacity = times[i].opacity = level(Chapter, i);
        CGRect r = stills[pick[Chapter]].frame;
        lines[4].frame = CGRectMake(r.origin.x, r.origin.y - 6, r.size.width, 2);
        int t = chapters[pick[Chapter]].start / 100;
        go.string = text(t ? [NSString stringWithFormat:@"Start at %d:%02d", t / 60, t % 60] : @"Start", 16,
                         .4, true, NSColor.blackColor);
        CGSize z = go.preferredFrameSize;
        r = button.frame;
        go.frame = CGRectMake(CGRectGetMidX(r) - z.width / 2, CGRectGetMidY(r) - z.height / 2, ceil(z.width),
                              ceil(z.height));
        button.opacity = over.group == Start ? .82 : 1;
        [CATransaction commit];
    }

    // Top right of the picture, inside any black bars.
    void measure(int fps, double gpu, int height, CGSize view) {
        rate.string = text([NSString stringWithFormat:@"%d fps    %.1f ms GPU    %dp", fps, gpu, height], 14,
                           .3, true, NSColor.whiteColor);
        CGSize z = rate.preferredFrameSize;
        float w = std::min(view.width, view.height * 16 / 9), h = w * 9 / 16;
        rate.frame = CGRectMake(12, 5, ceil(z.width), ceil(z.height));
        plate.frame = CGRectMake((view.width + w) / 2 - ceil(z.width) - 24 - 28,
                                 (view.height + h) / 2 - ceil(z.height) - 10 - 24, ceil(z.width) + 24,
                                 ceil(z.height) + 10);
    }

    void fade(float dim, float ui) {
        veil.opacity = dim;
        panel.opacity = ui;
        // Hidden layers leave the picture alone on the display.
        root.hidden = dim == 0 && ui == 0;
    }
};
} // namespace
