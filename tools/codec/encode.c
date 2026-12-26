// Build-time range encoder for an arm64 instruction stream or a data stream.
// The shared probability model must run with the same rounding as the launcher.
#include <stdio.h>
#include <stdlib.h>
#include "model.h"

enum { Capacity = 1 << 20 };

static u32 out[Capacity / 4], *o = out;
static u64 low, range = 1ul << 32;
static int first = 1;

static void fail(const char *message) {
    fprintf(stderr, "encode: %s\n", message);
    exit(1);
}

static void word(void) {
    // The decoder reads 32-bit little-endian words. The leading word is zero.
    if (o == out + Capacity / 4) fail("output buffer full");
    if (!first) *o++ = low >> 32;
    first = 0;
    low <<= 32;
    range <<= 32;
}

static void carry(void) {
    for (u32 *q = o; q != out;) {
        if (++*--q) return;
    }
    fail("range overflow");
}

static void put(int y, float p) {
    u64 b = split(range, p), previous = low;
    if (!y && !b) fail("zero-width interval");
    if (y) {
        low += b;
        range -= b;
        if (low < previous) carry();
    } else {
        range = b;
    }
    if (!(range >> 32)) word();
}

static void save(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(data, 4, n, f) != n || fclose(f)) fail("cannot save output");
}

int main(int argc, char **argv) {
    static float each[Capacity]; // Per-byte bit costs for measure.py.
    static u8 raw[Capacity + 8]; // Private zero prefix for the first context.
    if (argc < 3 || argc > 5) fail("usage: encode input code_bytes [output [costs]]");
    FILE *f = fopen(argv[1], "rb");
    if (!f) fail("cannot open input");
    u32 n = fread(raw + 8, 1, Capacity, f);
    if (!n || fgetc(f) != EOF || ferror(f) || fclose(f)) fail("invalid or oversized input");
    u32 nc = (u32)strtoul(argv[2], NULL, 10);
    if (nc && nc != n) fail("expected a complete code stream or a data stream");
    Mem *m = calloc(1, sizeof *m);
    if (!m) fail("out of memory");
    Bit bit;
    double cost[2] = {0};
    initialize(m, nc == 0);
    for (u32 i = 0; i < n; i++) {
        features(m, raw + 8 + i, i, i < nc);
        m->left = n - i;
        for (u32 c = 1; c < 256;) {
            int y = raw[8 + i] >> (__builtin_clz(c) - 24) & 1;
            float p = predict(m, &bit, c);
            double e = -__builtin_log2(y ? 1 - p : p);
            cost[i >= nc] += e;
            each[i] += e;
            put(y, p);
            update(m, &bit, y);
            c = c * 2 + y;
        }
    }
    free(m);
    // Terminate with one complete interval, choosing the shorter aligned
    // representation only when the interval contains that point.
    u64 end = low >> 32 << 32;
    if (end < low) end += 1ul << 32;
    int two = end - low >= range;
    if (two) end = low;
    if (end < low) carry();
    low = end;
    word();
    if (two) word();
    if (argc > 3) save(argv[3], out, o - out);
    if (argc > 4) save(argv[4], each, n);
    printf("%ld %.0f %.0f\n", (o - out) * 4, cost[0] / 8, cost[1] / 8);
}
