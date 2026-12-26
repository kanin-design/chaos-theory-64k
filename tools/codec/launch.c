// The self-extracting file: unpack the player, start it, clean up. Both this container
// and the archived, byte-exact player carry normal macOS code signatures.
// The OS loads the signed player from a new private directory and verifies it.
// No external archive input, executable-memory mapping or network access.
#include <sys/wait.h>
#include <sys/stat.h>
#include <spawn.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <errno.h>
#include "sizes.h"

extern const unsigned char sectionA[], sectionB[];
extern const unsigned int parts[];
#include "model.h"
#include <dispatch/dispatch.h>

struct Streams {
    u8 *dst;
    const u8 *src;
};

static void decode(void *context, size_t part) {
    const struct Streams *s = context;
    u32 size = part ? STREAM - FIRST : FIRST;
    const u32 *in = (const u32 *)(s->src + (part ? SPLIT : 0));
    u8 *p = s->dst + (part ? FIRST + 8 : 0);
    Mem *m = calloc(1, sizeof(Mem));
    if (!m) _exit(70);
    Bit bit;
    initialize(m, (int)part);
    u64 range = 1UL << 32, value = *in++;
    for (u32 i = 0; i < size; i++) {
        features(m, p + i, i, !part && i < TEXT);
        m->left = size - i;
        u32 c = 1;
        while (c < 256) {
            u64 z = split(range, predict(m, &bit, c));
            int y = value >= z;
            update(m, &bit, y);
            if (y) {
                value -= z;
                range -= z;
            } else
                range = z;
            if (!(range >> 32)) {
                range <<= 32;
                value = (value << 32) | *in++;
            }
            c = c * 2 + y;
        }
        p[i] = c;
    }
    free(m);
}

// Undo the reversible instruction-address transform used by measure.py.
// All original link-edit, symbol, resource and signature bytes are unchanged.
static void restore(unsigned char *out, const u8 *raw) {
    const u8 *read = raw + TEXT;
    // Each independent predictor reads its own seven leading zero bytes.
    // Skip the data prefix in place instead of moving the entire stream.
    read += 8;
    for (u32 i = 0; i < sizeof(pieces) / sizeof(*pieces); i++) {
        u32 count = pieces[i][1];
        memcpy(out + pieces[i][0], read, count);
        read += count;
    }
    for (u32 i = 0; i < TEXT / 4; i++) {
        u32 v = __builtin_bswap32(((const u32 *)raw)[i]);
        if ((v >> 26 & 31) == 5) v = (v & 0xfc000000) | ((v - i) & 0x3ffffff);
        ((u32 *)(out + OFFSET))[i] = v;
    }
}

static int extract(int fd, const u8 *p) {
    size_t left = RAW;
    while (left) {
        ssize_t n = write(fd, p, left);
        if (n <= 0) return 1;
        p += n;
        left -= n;
    }
    return 0;
}

int main(int argc, char **argv, char **envp) {
    // Each block has a private zero prefix for the byte predictor.
    u8 *data = calloc(1, PACKED + STREAM + 32), *player = calloc(1, RAW);
    if (!data || !player) return 70;
    u8 *plain = data + PACKED + 16;
    unsigned a = parts[0], b = parts[1];
    memcpy(data, sectionA, a);
    memcpy(data + a, sectionB, b);
    memcpy(data + a + b, (const void *)((uintptr_t)sectionB + parts[3]), parts[2]);
    struct Streams streams = {plain, data};
    dispatch_apply_f(2, DISPATCH_APPLY_AUTO, &streams, decode);
    restore(player, plain);
    free(data);
    if (argc > 1 && !strcmp(argv[1], "--unpack")) return extract(1, player);
    char path[40] = "/tmp/CT.XXXXXX";
    if (!mkdtemp(path)) return 73;

    enum { dirlen = sizeof("/tmp/CT.XXXXXX") - 1 };

    memcpy(path + dirlen, "/Chaos Theory", sizeof("/Chaos Theory"));
    int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0700), rc = 74;
    if (fd >= 0) {
        int failed = extract(fd, player);
        if (!close(fd) && !failed) {
            pid_t child;
            argv[0] = path;
            rc = posix_spawn(&child, path, 0, 0, argv, envp);
            if (!rc) {
                int status;
                while (waitpid(child, &status, 0) < 0)
                    if (errno != EINTR) {
                        status = 1;
                        break;
                    }
                rc = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            }
        }
        unlink(path);
    }
    path[dirlen] = 0;
    rmdir(path);
    return rc;
}
