// Hot-texture sliding-window promotion/demotion and dirty-span polling helpers (vka_tex.c):
// promotes textures whose CPU write-protection faults recur frequently inside a 16-frame window while bounding the hashed/polled byte range to the active dirty span [lo, hi).
// Header only, no Vulkan headers: dm/host/tests/t_android_hot.c tests it.
#ifndef VKA_HOT_H
#define VKA_HOT_H
#include <stdint.h>

enum { VKA_HOT_PAGE = 4096u, VKA_HOT_WINDOW = 16 };

typedef struct {
    uint16_t win;       // 16-frame sliding window bitmask (bit 0 = most recent fault frame last_fr)
    uint16_t quiet;     // consecutive frames polled with no change while promoted
    uint64_t last_fr;   // last frame recorded by fault or quiet poll
    uint64_t lo, hi;    // page-aligned active dirty byte span [lo, hi)
    uint64_t hash;      // last content hash over [lo, hi)
    uint8_t dyn;        // 1 = promoted (active dirty span left unprotected and polled without mprotect faults)
} vka_hot_st;

static inline uint64_t vka_hot_span(const vka_hot_st *h) {
    return (h && h->hi > h->lo) ? (h->hi - h->lo) : 0;
}

static inline void vka_hot_align_range(uint64_t lo, uint64_t hi, uint64_t size, uint64_t *plo, uint64_t *phi) {
    uint64_t a = lo & ~((uint64_t)VKA_HOT_PAGE - 1u);
    uint64_t b = (hi + (uint64_t)VKA_HOT_PAGE - 1u) & ~((uint64_t)VKA_HOT_PAGE - 1u);
    if (b < hi || b > size) b = size;
    if (a > b) a = b;
    *plo = a;
    *phi = b;
}

// Records a CPU fault over byte range [lo, hi) at frame fr. Returns 1 if newly promoted (within max_span_bytes and total poll budget), 0 otherwise.
static inline int vka_hot_record_fault(vka_hot_st *h, uint64_t fr, uint64_t lo, uint64_t hi, uint64_t size,
                                       int prom_thresh, uint32_t min_pages, uint64_t max_span_bytes,
                                       uint64_t cur_poll_bytes, uint64_t max_poll_bytes) {
    if (!h || !size || hi <= lo) return 0;
    uint64_t df = fr > h->last_fr ? fr - h->last_fr : 0;
    if (df >= VKA_HOT_WINDOW) h->win = 1u;
    else if (df > 0) h->win = (uint16_t)((h->win << df) | 1u);
    else h->win |= 1u;
    h->last_fr = fr;

    uint64_t plo = 0, phi = 0;
    vka_hot_align_range(lo, hi, size, &plo, &phi);
    if (!h->dyn && (df >= VKA_HOT_WINDOW || h->hi <= h->lo)) {
        h->lo = plo;
        h->hi = phi;
    } else if (h->hi <= h->lo) {
        h->lo = plo;
        h->hi = phi;
    } else {
        if (plo < h->lo) h->lo = plo;
        if (phi > h->hi) h->hi = phi;
    }
    if (h->dyn || prom_thresh <= 0) return 0;

    int pop = __builtin_popcount((unsigned)h->win);
    uint64_t span = vka_hot_span(h);
    if (!span || (max_span_bytes && span > max_span_bytes)) return 0;
    if (span < (uint64_t)min_pages * VKA_HOT_PAGE && pop < 8) return 0;
    if (pop < prom_thresh) return 0;
    if (max_poll_bytes && cur_poll_bytes + span > max_poll_bytes) return 0;

    h->dyn = 1;
    h->quiet = 0;
    return 1;
}

// Expands a promoted hot texture's dirty span to cover [lo, hi).
// Returns 1 on success (adding *delta_bytes to poll budget), 0 if no expansion needed, -1 if expansion exceeds max_span_bytes or max_poll_bytes (caller should demote).
static inline int vka_hot_expand(vka_hot_st *h, uint64_t lo, uint64_t hi, uint64_t size,
                                 uint64_t max_span_bytes, uint64_t cur_poll_bytes, uint64_t max_poll_bytes,
                                 uint64_t *delta_bytes) {
    if (delta_bytes) *delta_bytes = 0;
    if (!h || !h->dyn || hi <= lo) return 0;
    uint64_t plo = 0, phi = 0;
    vka_hot_align_range(lo, hi, size, &plo, &phi);
    uint64_t nlo = plo < h->lo ? plo : h->lo;
    uint64_t nhi = phi > h->hi ? phi : h->hi;
    if (nlo == h->lo && nhi == h->hi) return 0;
    uint64_t old_span = vka_hot_span(h);
    uint64_t new_span = nhi - nlo;
    if ((max_span_bytes && new_span > max_span_bytes) ||
        (max_poll_bytes && cur_poll_bytes - old_span + new_span > max_poll_bytes)) {
        return -1;
    }
    h->lo = nlo;
    h->hi = nhi;
    if (delta_bytes) *delta_bytes = new_span - old_span;
    return 1;
}

// Records a quiet (unchanged) poll at frame fr. Returns 1 when demote_thresh quiet frames have elapsed.
static inline int vka_hot_note_quiet(vka_hot_st *h, uint64_t fr, int demote_thresh) {
    if (!h || !h->dyn) return 0;
    if (fr != h->last_fr) {
        h->last_fr = fr;
        h->quiet++;
    }
    return demote_thresh > 0 && h->quiet >= (uint16_t)demote_thresh;
}
#endif
