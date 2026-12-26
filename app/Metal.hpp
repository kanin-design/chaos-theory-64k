#pragma once
#import <Metal/Metal.h>

namespace ct {
void startMetal(id<MTLDevice>, int, int, const char *, const unsigned char *, const unsigned char *,
                const unsigned char *, const unsigned char *);
void resize(int, int);
id<MTLCommandBuffer> render(id<MTLTexture>, int tick, float part = 0, bool bare = false);
} // namespace ct
