// Per-image WriteTexels region hash cache tests (dm/gfx/vk_android/vka_regcache.h; vka_tex.c)
#include <stdio.h>
#include "../../gfx/vk_android/vka_regcache.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    vka_reg_cache c = {0};
    uint8_t buf[512];

    // 1. 30-layer identical WriteTexels batch: first pass uploads all 30 layers, second pass skips all 30
    for (uint32_t layer = 0; layer < 30; layer++) {
        memset(buf, (int)(layer + 1), sizeof buf);
        uint64_t h1 = 0, h2 = 0; vka_reg_hash(buf, sizeof buf, &h1, &h2);
        CHECK(vka_reg_check_and_update(&c, 0, layer, 0, 0, 0, 32, 4, sizeof buf, h1, h2) == 0, "first write layer %u uploads", layer);
    }
    for (uint32_t layer = 0; layer < 30; layer++) {
        memset(buf, (int)(layer + 1), sizeof buf);
        uint64_t h1 = 0, h2 = 0; vka_reg_hash(buf, sizeof buf, &h1, &h2);
        CHECK(vka_reg_check_and_update(&c, 0, layer, 0, 0, 0, 32, 4, sizeof buf, h1, h2) == 1, "repeat unchanged layer %u skipped", layer);
    }

    // 2. Modifying 1 layer uploads only that layer while the other 29 still skip
    memset(buf, 0xEE, sizeof buf);
    uint64_t mh1 = 0, mh2 = 0; vka_reg_hash(buf, sizeof buf, &mh1, &mh2);
    CHECK(vka_reg_check_and_update(&c, 0, 14, 0, 0, 0, 32, 4, sizeof buf, mh1, mh2) == 0, "changed layer 14 uploads");
    CHECK(vka_reg_check_and_update(&c, 0, 14, 0, 0, 0, 32, 4, sizeof buf, mh1, mh2) == 1, "unchanged repeat layer 14 skips");
    memset(buf, 16, sizeof buf);
    vka_reg_hash(buf, sizeof buf, &mh1, &mh2);
    CHECK(vka_reg_check_and_update(&c, 0, 15, 0, 0, 0, 32, 4, sizeof buf, mh1, mh2) == 1, "untouched layer 15 still skips");

    // 3. Partial sub-rect overlap invalidates prior rect entry so reverting to old bytes still uploads
    uint8_t sub[256];
    memset(buf, 0x11, sizeof buf);
    uint64_t bh1 = 0, bh2 = 0; vka_reg_hash(buf, sizeof buf, &bh1, &bh2);
    CHECK(vka_reg_check_and_update(&c, 1, 0, 0, 0, 0, 32, 4, sizeof buf, bh1, bh2) == 0, "full mip1 write");
    memset(sub, 0x22, sizeof sub);
    uint64_t sh1 = 0, sh2 = 0; vka_reg_hash(sub, sizeof sub, &sh1, &sh2);
    CHECK(vka_reg_check_and_update(&c, 1, 0, 0, 0, 0, 16, 4, sizeof sub, sh1, sh2) == 0, "overlapping sub-rect invalidates full mip1 entry");
    CHECK(vka_reg_check_and_update(&c, 1, 0, 0, 0, 0, 32, 4, sizeof buf, bh1, bh2) == 0, "reverting full mip1 must re-upload after sub-rect clobber");

    // 4. Clear invalidates everything
    vka_reg_clear(&c);
    memset(buf, 1, sizeof buf);
    vka_reg_hash(buf, sizeof buf, &bh1, &bh2);
    CHECK(vka_reg_check_and_update(&c, 0, 0, 0, 0, 0, 32, 4, sizeof buf, bh1, bh2) == 0, "after clear must re-upload");

    vka_reg_free(&c);
    printf("t_android_regcache: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
