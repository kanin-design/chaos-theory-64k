// The show uses two fonts at one cell size. CoreText preserves the glyph
// placement and kerning.
#include "Base.hpp"
#import <CoreText/CoreText.h>

namespace ct {
static CGContextRef bitmap(u32 *dst, int side) {
    auto cs = CGColorSpaceCreateDeviceRGB();
    auto c =
        CGBitmapContextCreate(dst, side, side, 8, side * 4, cs,
                              unsigned(kCGImageAlphaPremultipliedLast) | unsigned(kCGBitmapByteOrder32Big));
    CGColorSpaceRelease(cs);
    return c;
}

void letters(u32 *out, int w, const u8 *p) {
    u32 *buf = (u32 *)calloc(w * w, 4);
    auto c = bitmap(buf, w);
    auto base = CTFontCreateWithName(p[1] ? CFSTR("Trebuchet MS") : CFSTR("Arial"), 40, nullptr);
    if (*p) {
        auto bold = CTFontCreateCopyWithSymbolicTraits(base, 40, nullptr, kCTFontBoldTrait, kCTFontBoldTrait);
        CFRelease(base);
        base = bold;
    }
    auto f = CTFontCreateCopyWithAttributes(
        base, round(1600 / (CTFontGetAscent(base) + CTFontGetDescent(base))), nullptr, nullptr);
    CFRelease(base);
    auto text = CFStringCreateWithCString(nullptr, (const char *)p + 3, kCFStringEncodingMacRoman);
    int space = p[2] * 2;
    auto kern = CFNumberCreate(nullptr, kCFNumberIntType, &space);
    const void *keys[] = {kCTFontAttributeName, kCTKernAttributeName, kCTForegroundColorAttributeName};
    const void *values[] = {f, kern, CGColorGetConstantColor(kCGColorWhite)};
    auto style = CFDictionaryCreate(nullptr, keys, values, 3, &kCFTypeDictionaryKeyCallBacks,
                                    &kCFTypeDictionaryValueCallBacks);
    auto label = CFAttributedStringCreate(nullptr, text, style);
    auto line = CTLineCreateWithAttributedString(label);
    CGContextSetTextPosition(c, 0, w - CTFontGetAscent(f));
    CTLineDraw(line, c);
    CGContextRelease(c);
    for (int y = 0; y < w; ++y)
        for (int x = 0; x < w; ++x)
            out[((y + 10) & 511) * 512 + ((x + 10) & 511)] = ((buf[y * w + x] >> 16) & 255) * 0x01010101u;
    CFRelease(line);
    CFRelease(label);
    CFRelease(style);
    CFRelease(kern);
    CFRelease(text);
    CFRelease(f);
    free(buf);
}
} // namespace ct
