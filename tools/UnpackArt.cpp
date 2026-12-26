// Build-only decoder. Convert the project's four 256 px GIFs to the same
// 8-bit grayscale plane the renderer uses.
#include <cstdio>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

int main() {
    UInt8 source[8192];
    auto data = CFDataCreateWithBytesNoCopy(nullptr, source, fread(source, 1, sizeof(source), stdin),
                                            kCFAllocatorNull);
    auto decoder = CGImageSourceCreateWithData(data, nullptr);
    if (!decoder) return 1;
    auto bitmap = CGImageSourceCreateImageAtIndex(decoder, 0, nullptr);
    if (!bitmap || CGImageGetWidth(bitmap) != 256 || CGImageGetHeight(bitmap) != 256) return 2;
    auto space = CGColorSpaceCreateDeviceRGB();
    static UInt8 bytes[65536][4];
    auto ctx =
        CGBitmapContextCreate(bytes, 256, 256, 8, 1024, space,
                              unsigned(kCGImageAlphaPremultipliedLast) | unsigned(kCGBitmapByteOrder32Big));
    CGContextDrawImage(ctx, CGRectMake(0, 0, 256, 256), bitmap);
    CGContextRelease(ctx);
    CGColorSpaceRelease(space);
    CGImageRelease(bitmap);
    CFRelease(decoder);
    CFRelease(data);
    for (auto &v : bytes) {
        if (v[0] != v[1] || v[0] != v[2]) return 3;
        putchar(v[0]);
    }
}
