// Bring-up observation for Super Mario Galaxy's LightEvent hand-off (main+0x836bc, patched by its profile's OBS row):
// log the object, the flag at +0x400 (w8, already loaded) and the gate at +0x1553c (w9) without changing any register.
#include "hle.h"

static void mg_le_obs(uint64_t *regs, int param) {
    (void)param;
    if (getenv("DM_WAIT_TRACE")) {
        static int armed;
        if (!armed && regs[20]) { armed = 1; dm_probe_watch_at(regs[20] + 0x400, 4); }
        LOG("[mgle] obj=%#llx flag=%#x gate=%#x", (unsigned long long)regs[20], (unsigned)regs[8], (unsigned)regs[9]);
    }
}
__attribute__((constructor)) static void mg_le_attach(void) { gate_obs_set(OBS_MG_LE, mg_le_obs); }
