// Hot-texture sliding-window promotion/demotion & dirty-span tests (dm/gfx/vk_android/vka_hot.h; vka_tex.c)
#include <stdio.h>
#include <string.h>
#include "../../gfx/vk_android/vka_hot.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define MIB (1ull << 20)

int main(void) {
    // 1. NieR 3-frame periodic fault pattern (frames 4320, 4323, 4326, 4329) within 16-frame window
    {
        vka_hot_st h = {0};
        uint64_t poll = 0;
        CHECK(!vka_hot_record_fault(&h, 4320, 0, 64 * 1024, 1 * MIB, 4, 4, 4 * MIB, poll, 8 * MIB), "fault 1 does not promote");
        CHECK(!vka_hot_record_fault(&h, 4323, 0, 64 * 1024, 1 * MIB, 4, 4, 4 * MIB, poll, 8 * MIB), "fault 2 does not promote");
        CHECK(!vka_hot_record_fault(&h, 4326, 0, 64 * 1024, 1 * MIB, 4, 4, 4 * MIB, poll, 8 * MIB), "fault 3 does not promote");
        CHECK(vka_hot_record_fault(&h, 4329, 0, 64 * 1024, 1 * MIB, 4, 4, 4 * MIB, poll, 8 * MIB), "4th fault within 16 frames promotes periodic writer");
        CHECK(h.dyn == 1 && vka_hot_span(&h) == 64 * 1024, "span preserved: %llu", (unsigned long long)vka_hot_span(&h));
    }

    // 2. Ys X 2 MiB dirty band inside an 8 MiB texture promotes with [lo, hi) bounded to 2 MiB
    {
        vka_hot_st h = {0};
        uint64_t lo = 2 * MIB + 123, hi = 4 * MIB - 50;
        for (int f = 100; f <= 102; f++)
            CHECK(!vka_hot_record_fault(&h, (uint64_t)f, lo, hi, 8 * MIB, 4, 4, 4 * MIB, 0, 8 * MIB), "Ys X fault %d pending", f);
        CHECK(vka_hot_record_fault(&h, 103, lo, hi, 8 * MIB, 4, 4, 4 * MIB, 0, 8 * MIB), "Ys X 2 MiB band inside 8 MiB image promotes");
        CHECK(h.lo == 2 * MIB && h.hi == 4 * MIB && vka_hot_span(&h) == 2 * MIB, "bounded dirty span [2M, 4M)");
    }

    // 3. DBSZ tiny 1-page infrequent faults must not promote unless hitting >= 8 of 16 frames
    {
        vka_hot_st h = {0};
        for (int f = 10; f <= 19; f += 3)
            CHECK(!vka_hot_record_fault(&h, (uint64_t)f, 0, 4096, 64 * 1024, 4, 4, 4 * MIB, 0, 8 * MIB), "1-page infrequent fault skipped at f%d", f);
        vka_hot_st h2 = {0};
        for (int f = 100; f < 107; f++)
            CHECK(!vka_hot_record_fault(&h2, (uint64_t)f, 0, 4096, 64 * 1024, 4, 4, 4 * MIB, 0, 8 * MIB), "1-page <8 faults skipped");
        CHECK(vka_hot_record_fault(&h2, 107, 0, 4096, 64 * 1024, 4, 4, 4 * MIB, 0, 8 * MIB), "1-page high-freq (8/16) promotes");
    }

    // 4. Total polling budget (8 MiB) & demotion after 30 quiet frames
    {
        vka_hot_st h = {0};
        for (int f = 1; f < 4; f++) vka_hot_record_fault(&h, (uint64_t)f, 0, 2 * MIB, 4 * MIB, 4, 4, 4 * MIB, 7 * MIB, 8 * MIB);
        CHECK(!vka_hot_record_fault(&h, 4, 0, 2 * MIB, 4 * MIB, 4, 4, 4 * MIB, 7 * MIB, 8 * MIB), "poll budget blocks over-budget promotion");
        CHECK(vka_hot_record_fault(&h, 4, 0, 2 * MIB, 4 * MIB, 4, 4, 4 * MIB, 6 * MIB, 8 * MIB), "within budget promotes");
        for (int q = 10; q < 39; q++) CHECK(!vka_hot_note_quiet(&h, (uint64_t)q, 30), "not demoted before 30 quiet frames");
        CHECK(vka_hot_note_quiet(&h, 39, 30), "demoted on 30th quiet frame");
    }

    // 5. Expansion outside [lo, hi) succeeds within cap and requests demote past max_span_bytes
    {
        vka_hot_st h = {.lo = 1 * MIB, .hi = 3 * MIB, .dyn = 1};
        uint64_t delta = 0;
        CHECK(vka_hot_expand(&h, 3 * MIB, 4 * MIB, 8 * MIB, 4 * MIB, 2 * MIB, 8 * MIB, &delta) == 1 && delta == 1 * MIB && h.hi == 4 * MIB, "expand to 3 MiB ok");
        CHECK(vka_hot_expand(&h, 5 * MIB, 6 * MIB, 8 * MIB, 4 * MIB, 3 * MIB, 8 * MIB, &delta) == -1, "expand to 5 MiB (>4 MiB cap) demotes");
    }

    printf("t_android_hot: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
