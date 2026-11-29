// The Linux/PC builder's LZ5 decoder worker: the same pipe protocol as dm/third_party/ooz/unoodle.cpp,
// but answering with the open-source LZ5 v2 decoder in this folder instead of Oodle. DRAGON QUEST XI S's
// legacy Unreal paks use LZ5 2.0 (level byte 0x2d, LIZv1 + Huffman), which ooz does
// not know. This worker is ours (MIT), not upstream Lizard code; it only calls LZ5_decompress_safe.
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "lz5_decompress.h"

enum { LIMIT = 1 << 30 };
static int get(void *p, size_t n) { return fread(p, 1, n, stdin) == n; }

int main(void) {
    uint64_t h[2], stream = 0;
    while (get(h, sizeof h)) {
        uint64_t cn = h[0], rn = h[1], got = 0;
        stream++;
        if (cn > LIMIT || rn > LIMIT || cn > INT_MAX || rn > INT_MAX) {
            fprintf(stderr, "lz5unoodle: stream %llu: %llu -> %llu bytes is over the limit\n",
                    (unsigned long long)stream, (unsigned long long)cn, (unsigned long long)rn);
            return 2;
        }
        unsigned char *src = malloc(cn ? (size_t)cn : 1), *dst = malloc(rn ? (size_t)rn : 1);
        if (!src || !dst || !get(src, (size_t)cn)) {
            fprintf(stderr, "lz5unoodle: stream %llu: no memory or input ended inside it\n", (unsigned long long)stream);
            free(src); free(dst); return 2;
        }
        int n = LZ5_decompress_safe((const char *)src, (char *)dst, (int)cn, (int)rn);
        if (n == (int)rn) got = rn;   // the protocol answers either the whole raw length or zero: a short decode is a refusal
        if (!got) fprintf(stderr, "lz5unoodle: stream %llu failed: %llu -> %llu bytes (decoded %d), first bytes %02x %02x %02x %02x\n",
                     (unsigned long long)stream, (unsigned long long)cn, (unsigned long long)rn, n,
                     cn > 0 ? src[0] : 0, cn > 1 ? src[1] : 0, cn > 2 ? src[2] : 0, cn > 3 ? src[3] : 0);
        if (fwrite(&got, 8, 1, stdout) != 1 || (got && fwrite(dst, 1, (size_t)got, stdout) != got) || fflush(stdout)) {
            free(src); free(dst); return 2;
        }
        free(src); free(dst);
    }
    return 0;
}
