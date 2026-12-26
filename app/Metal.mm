// Native Metal submission. No state translator, display lists, or per-vertex calls.
#import "Metal.hpp"
#import <simd/simd.h>
#include "View.hpp"

namespace ct {
int width, height;

namespace {
using namespace simd;
using Texture = id<MTLTexture>;
using Buffer = id<MTLBuffer>;
using Pipeline = id<MTLRenderPipelineState>;
using Mat = simd_float4x4;

struct Beam {
    float4 position, diffuse, ambient;
};

struct State {
    Mat model, projection, normal;
    float4 tint, tex;
    int4 flags;
    float threshold;
    Beam lights[2];
};

static_assert(sizeof(State) == 352);

struct Mesh {
    Skin skin;
    Buffer buffer;
    int bytes, count;
};

Mesh meshes[67];
int meshCount;
Texture images[79], surface, depth;
Pipeline pipes[257];
id<MTLDevice> gpu;
id<MTLLibrary> library;
id<MTLCommandQueue> queue;
id<MTLDepthStencilState> depths[3];
id<MTLRenderCommandEncoder> enc;
id<MTLCommandBuffer> command;
Mat stack[4], ortho;
int top, numLights;
Rect box;
State state;
Buffer page;
size_t offset;
float2 scale;
const Mat identity = matrix_identity_float4x4;

float4 rgba(Color c) {
    return float4{float(c.r), float(c.g), float(c.b), float(c.a)} / 255.f;
}

float4 vec(Vec a, float w = 0) {
    return float4{a.x, a.y, a.z, w};
}

Texture texture(int w, int h, MTLPixelFormat format, bool mip = false) {
    auto d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:mip];
    // tools/timeline.py checks that no later render pass reads earlier depth.
    bool tile = format == MTLPixelFormatDepth32Float;
    d.usage = tile ? MTLTextureUsageRenderTarget : MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    d.storageMode = tile ? MTLStorageModeMemoryless : mip ? MTLStorageModeShared : MTLStorageModePrivate;
    auto r = [gpu newTextureWithDescriptor:d];
    if (!r) abort();
    return r;
}

Pipeline pipeline(int key) {
    if (pipes[key]) return pipes[key];
    bool screen = key == 256;
    auto p = [MTLRenderPipelineDescriptor new];
    p.vertexFunction = [library newFunctionWithName:screen ? @"screen" : @"shape"];
    p.fragmentFunction = [library newFunctionWithName:screen ? @"present" : @"shade"];
    auto a = p.colorAttachments[0];
    a.pixelFormat = MTLPixelFormatBGRA8Unorm;
    if (!screen) {
        p.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
        a.blendingEnabled = key != copyBlend;
        a.sourceAlphaBlendFactor = a.sourceRGBBlendFactor = MTLBlendFactor(key & 15);
        a.destinationAlphaBlendFactor = a.destinationRGBBlendFactor = MTLBlendFactor(key >> 4);
    }
    auto result = [gpu newRenderPipelineStateWithDescriptor:p error:nil];
    if (!result) abort();
    [p.vertexFunction release];
    [p.fragmentFunction release];
    [p release];
    return pipes[key] = result;
}

void finish() {
    if (enc) {
        [enc endEncoding];
        enc = nil;
    }
}

void draw(Buffer buffer, size_t start, int count, int primitive, Paint paint, Skin skin, bool fixed) {
    if (!count || box.w <= 0 || box.h <= 0) return;
    int x = std::max(0, box.x), y = std::max(0, box.y);
    int w = std::min(width, box.x + box.w) - x, h = std::min(height, box.y + box.h) - y;
    if (w <= 0 || h <= 0) return;
    if (!enc) clear(0, {});
    [enc setViewport:MTLViewport{double(box.x), double(box.y), double(box.w), double(box.h), 0, 1}];
    [enc setScissorRect:MTLScissorRect{NSUInteger(x), NSUInteger(y), NSUInteger(w), NSUInteger(h)}];
    [enc setCullMode:(skin.flags & Cull) ? MTLCullModeFront : MTLCullModeNone];
    [enc setDepthStencilState:depths[paint.depth]];
    [enc setRenderPipelineState:pipeline(paint.blend)];
    auto &u = state;
    u.model = stack[top];
    int lights = fixed ? numLights : paint.combine < 0;
    if (paint.combine < 0) u.lights[0] = {float4(1), float4(1), float4(0)};
    u.tint = fixed ? rgba(skin.color) : float4(1);
    u.threshold = skin.alpha / 255.f;
    // Static indices follow the vertices in the same GPU allocation.
    // Their word offset has three spare low bits.
    int attr = fixed ? int(start / 4) | (skin.flags & Reflect) : 0;
    u.flags = {lights, attr, paint.texture && images[paint.texture], std::max(0, paint.combine)};
    if (lights || skin.flags & Reflect) u.normal = simd_transpose(simd_inverse(u.model));
    u.tex.xy = paint.texture >= firstCapture ? scale : float2(0);
    // The feedback images share coordinates. The last pair holds the
    // neutral fog color and visibility, preserving final mix rounding.
    u.tex.zw = {0, 1};
    [enc setFragmentTexture:images[paint.texture] ?: images[0] atIndex:0];
    [enc setFragmentTexture:images[paint.aux] ?: images[0] atIndex:1];
    [enc setVertexBuffer:buffer offset:fixed ? 0 : start atIndex:0];
    [enc setVertexBytes:&u length:sizeof(u) atIndex:1];
    [enc setFragmentBytes:&u.tex length:48 atIndex:1];
    [enc drawPrimitives:MTLPrimitiveType(primitive) vertexStart:0 vertexCount:count];
}
} // namespace

void upload(int id, int w, const u32 *data) {
    @autoreleasepool {
        auto t = images[id] = texture(w, w, MTLPixelFormatRGBA8Unorm, true);
        [t replaceRegion:MTLRegionMake2D(0, 0, w, w) mipmapLevel:0 withBytes:data bytesPerRow:w * 4];
    }
}

void storeMesh(Skin look, const Vertex *data, int n, const u32 *indices, int count) {
    int bytes = n * sizeof(Vertex);
    Buffer b = [gpu newBufferWithLength:bytes + count * 4 options:MTLResourceStorageModeShared];
    if (!b) abort();
    memcpy(b.contents, data, bytes);
    memcpy((u8 *)b.contents + bytes, indices, count * 4);
    meshes[meshCount++] = {look, b, bytes, count};
}

void drawModel(Span s, Color color, int pass) {
    for (int i = s.first; i < s.end; i++) {
        auto &m = meshes[i];
        auto look = m.skin;
        if (look.flags & Inherit) look.color = color;
        draw(m.buffer, m.bytes, m.count, Triangles, {look.tex, look.blend, 1 + pass}, look, true);
    }
}

Vertex *reserve(int n) {
    size_t length = n * sizeof(Vertex);
    if (!page || offset + length > page.length) {
        page = [[gpu newBufferWithLength:std::max(length, size_t(1 << 20))
                                 options:MTLResourceStorageModeShared] autorelease];
        if (!page) abort();
        offset = 0;
    }
    return (Vertex *)((u8 *)page.contents + offset);
}

void submit(Paint paint, int count, int primitive) {
    draw(page, offset, count, primitive, paint, {}, false);
    offset += count * sizeof(Vertex);
}

void clear(int bits, Color color) {
    finish();
    auto p = [MTLRenderPassDescriptor renderPassDescriptor];
    auto c = p.colorAttachments[0];
    c.texture = surface;
    c.loadAction = (bits & 1) ? MTLLoadActionClear : MTLLoadActionLoad;
    c.storeAction = MTLStoreActionStore;
    auto v = rgba(color);
    c.clearColor = MTLClearColorMake(v.x, v.y, v.z, v.w);
    p.depthAttachment.texture = depth;
    p.depthAttachment.clearDepth = 1.;
    p.depthAttachment.loadAction = MTLLoadActionClear;
    p.depthAttachment.storeAction = MTLStoreActionDontCare;
    enc = [command renderCommandEncoderWithDescriptor:p];
    [enc setFrontFacingWinding:MTLWindingCounterClockwise];
}

void capture(int id, int tx, int ty, bool replace) {
    finish();
    if (!images[id]) images[id] = texture(width, height, MTLPixelFormatBGRA8Unorm);
    scale = {float(tx) / width, float(ty) / height};
    if (replace) {
        // The next quad overwrites the entire target with blending disabled.
        std::swap(surface, images[id]);
        return;
    }
    auto b = [command blitCommandEncoder];
    [b copyFromTexture:surface toTexture:images[id]];
    [b endEncoding];
}

void flat() {
    top = 0;
    stack[0] = identity;
    state.projection = ortho;
    box = {0, 0, width, height};
}

void perspective(Rect viewport, const Camera &cam, float aspect, const Light *lights, int count) {
    box = viewport;
    top = 0;
    float a = 1. / tan(cam.fov * M_PI / 360.);
    constexpr double near = .1, far = 2000;
    Mat p = {};
    p.columns[0].x = a / aspect;
    p.columns[1].y = a;
    p.columns[2].z = (far + near) / (near - far);
    p.columns[2].w = -1;
    p.columns[3].z = 2 * far * near / (near - far);
    state.projection = p;
    auto e = vec(cam.eye).xyz;
    float3 f = simd_normalize(vec(cam.target).xyz - e);
    float3 right = simd_normalize(simd_cross(f, vec(cam.up).xyz)), up = simd_cross(right, f);
    Mat m = identity;
    m.columns[0].xyz = right;
    m.columns[1].xyz = up;
    m.columns[2].xyz = -f;
    Mat t = identity;
    t.columns[3].xyz = -e;
    stack[0] = simd_mul(simd_transpose(m), t);
    numLights = count;
    for (int i = 0; i < count; i++)
        state.lights[i] = {simd_mul(stack[0], vec(lights[i].direction)), vec(lights[i].diffuse),
                           vec(lights[i].ambient)};
}

void push(const Matrix &matrix) {
    Mat v;
    memcpy(&v, &matrix, sizeof(v));
    stack[top + 1] = simd_mul(stack[top], simd_transpose(v));
    top++;
}

void pop() {
    --top;
}

// Everything that depends on the internal resolution. Commands in flight keep
// their own references to the old targets.
void resize(int w, int h) {
    width = w;
    height = h;
    [surface release];
    [depth release];
    surface = texture(w, h, MTLPixelFormatBGRA8Unorm);
    depth = texture(w, h, MTLPixelFormatDepth32Float);
    for (int i = firstCapture; i < 79; i++) {
        [images[i] release];
        images[i] = nil;
    }
    ortho = identity;
    ortho.columns[0].x = 2. / w;
    ortho.columns[1].y = -2. / h;
    ortho.columns[2].z = -1;
    ortho.columns[3] = {-1, 1, 0, 1};
    fitTimeline();
}

void startMetal(id<MTLDevice> d, int w, int h, const char *msl, const u8 *tiles, const u8 *geometry,
                const u8 *world, const u8 *timeline) {
    gpu = d;
    queue = [d newCommandQueue];
    NSError *err = nil;
    library = [gpu newLibraryWithSource:@(msl) options:nil error:&err];
    if (!library) {
        fprintf(stderr, "%s\n", err.localizedDescription.UTF8String);
        abort();
    }
    resize(w, h);
    images[0] = texture(1, 1, MTLPixelFormatRGBA8Unorm, true);
    // Every blend the show uses, so no cut waits for the compiler.
    for (int k : {256, 1, 6, 17, 20, 22, 38, 84, 86}) pipeline(k);
    for (int i = 0; i < 3; i++) {
        auto a = [MTLDepthStencilDescriptor new];
        a.depthCompareFunction = i ? MTLCompareFunctionLessEqual : MTLCompareFunctionAlways;
        a.depthWriteEnabled = i == 2;
        depths[i] = [gpu newDepthStencilStateWithDescriptor:a];
        [a release];
    }
    makeTextures(tiles);
    auto cb = [queue commandBuffer];
    auto blit = [cb blitCommandEncoder];
    for (int i = 1; i < firstCapture; i++)
        if (images[i]) [blit generateMipmapsForTexture:images[i]];
    [blit endEncoding];
    [cb commit];
    buildModels(geometry);
    prepareWorlds(world);
    startTimeline(timeline);
}

id<MTLCommandBuffer> render(Texture output, int tick, float part, bool bare) {
    command = [queue commandBuffer];
    page = nil;
    offset = 0;
    show(tick, part, bare);
    finish();
    auto p = [MTLRenderPassDescriptor renderPassDescriptor];
    auto c = p.colorAttachments[0];
    c.texture = output;
    c.loadAction = MTLLoadActionClear;
    c.storeAction = MTLStoreActionStore;
    c.clearColor = MTLClearColorMake(0, 0, 0, 1);
    auto e = [command renderCommandEncoderWithDescriptor:p];
    [e setRenderPipelineState:pipes[256]];
    double w = std::min(double(output.width), double(output.height) * width / height), h = w * height / width;
    [e setViewport:MTLViewport{(output.width - w) / 2, (output.height - h) / 2, w, h, 0., 1.}];
    [e setFragmentTexture:surface atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e endEncoding];
    return command;
}
} // namespace ct
