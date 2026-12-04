// Per-image WriteTexels region hash cache (vka_tex.c): deduplicates unchanged multi-layer, multi-mip, 3D,
// and partial-rect CPU region writes that bypass mprotect tracking and DM_VK_TEX_UNCHANGED_SKIP's full-image lin check.
// Header only, no Vulkan headers: dm/host/tests/t_android_regcache.c tests it.
#ifndef VKA_REGCACHE_H
#define VKA_REGCACHE_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { VKA_REG_CAP_MAX = 256 };

typedef struct {
    uint32_t level, layer;
    int32_t x, y, z;
    uint32_t w, h;
    uint32_t size;
    uint64_t h1, h2;
} vka_reg_ent;

typedef struct {
    vka_reg_ent *e;
    uint16_t n, cap, next_evict;
} vka_reg_cache;

static inline void vka_reg_hash(const uint8_t *p, size_t n, uint64_t *out1, uint64_t *out2) {
    uint64_t a = 14695981039346656037ull ^ n;
    uint64_t b = 0x9e3779b97f4a7c15ull ^ (n * 0xbf58476d1ce4e5b9ull);
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t v;
        memcpy(&v, p + i, 8);
        a = (a ^ v) * 1099511628211ull;
        b ^= v * 0x87c37b91114253d5ull;
        b = ((b << 31) | (b >> 33)) * 0x4cf5ad432745937full;
    }
    for (; i < n; i++) {
        a = (a ^ p[i]) * 1099511628211ull;
        b = ((b << 7) | (b >> 57)) ^ p[i];
        b *= 0x94d049bb133111ebull;
    }
    a ^= a >> 33; a *= 0xff51afd7ed558ccdull; a ^= a >> 33;
    b ^= b >> 29;
    *out1 = a;
    *out2 = b;
}

static inline int vka_reg_rects_overlap(const vka_reg_ent *e, uint32_t level, uint32_t layer,
                                        int32_t x, int32_t y, int32_t z, uint32_t w, uint32_t h) {
    if (e->level != level || e->layer != layer || e->z != z) return 0;
    int64_t ax0 = e->x, ay0 = e->y, ax1 = ax0 + e->w, ay1 = ay0 + e->h;
    int64_t bx0 = x, by0 = y, bx1 = bx0 + w, by1 = by0 + h;
    return ax0 < bx1 && bx0 < ax1 && ay0 < by1 && by0 < ay1;
}

static inline void vka_reg_clear(vka_reg_cache *c) {
    if (!c) return;
    c->n = 0;
    c->next_evict = 0;
}

static inline void vka_reg_free(vka_reg_cache *c) {
    if (!c) return;
    free(c->e);
    c->e = NULL;
    c->n = 0;
    c->cap = 0;
    c->next_evict = 0;
}

// Checks whether the incoming region write matches the last uploaded hashes for the exact same rect/slice.
// Returns 1 if identical (skip upload), 0 if new/changed (invalidating any other overlapping rect on the same slice).
static inline int vka_reg_check_and_update(vka_reg_cache *c, uint32_t level, uint32_t layer,
                                           int32_t x, int32_t y, int32_t z, uint32_t w, uint32_t h,
                                           uint32_t size, uint64_t h1, uint64_t h2) {
    if (!c || !size || !w || !h) return 0;
    int exact = -1;
    for (uint16_t i = 0; i < c->n; i++) {
        vka_reg_ent *e = &c->e[i];
        if (e->level == level && e->layer == layer && e->z == z &&
            e->x == x && e->y == y && e->w == w && e->h == h && e->size == size) {
            if (e->h1 == h1 && e->h2 == h2) return 1;
            exact = (int)i;
            break;
        }
    }
    // Different or changed bytes: drop any other entry whose 2D rect overlaps this slice so later
    // reverts to an earlier sub-rect value cannot falsely hit a stale hash.
    for (uint16_t i = 0; i < c->n;) {
        if ((int)i != exact && vka_reg_rects_overlap(&c->e[i], level, layer, x, y, z, w, h)) {
            if (exact == c->n - 1) exact = (int)i;
            c->e[i] = c->e[--c->n];
            if (c->next_evict >= c->n) c->next_evict = 0;
            continue;
        }
        i++;
    }
    vka_reg_ent ne = {level, layer, x, y, z, w, h, size, h1, h2};
    if (exact >= 0) {
        c->e[exact] = ne;
        return 0;
    }
    if (c->n < c->cap) {
        c->e[c->n++] = ne;
        return 0;
    }
    if (c->cap < VKA_REG_CAP_MAX) {
        uint16_t nc = c->cap ? (uint16_t)(c->cap * 2) : 8;
        if (nc > VKA_REG_CAP_MAX) nc = VKA_REG_CAP_MAX;
        vka_reg_ent *p = (vka_reg_ent *)realloc(c->e, (size_t)nc * sizeof *p);
        if (p) {
            c->e = p;
            c->cap = nc;
            c->e[c->n++] = ne;
            return 0;
        }
    }
    if (c->n) {
        c->e[c->next_evict % c->n] = ne;
        c->next_evict = (uint16_t)((c->next_evict + 1) % c->n);
    }
    return 0;
}
#endif
