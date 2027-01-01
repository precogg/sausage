/* The game library's side: its own copy of the table's address, and one call through it per function. */
#include "xr_dev.h"

static const SausageXr *g;

uint32_t sausage_xr_dev_abi(void) { return SAUSAGE_XR_ABI; }

/* 0 when there is no table, or it is not the one this library was compiled for. */
uint32_t sausage_xr_dev_bind(uint64_t table) {
    const SausageXr *t = (const SausageXr *)(uintptr_t)table;
    if (!t || t->ext.size != sizeof *t || t->ext.abi != SAUSAGE_XR_ABI) return 0;
    g = t;
    return 1;
}

void sausage_xr_dev_pulse(uint32_t hand, float strength, float hz, float seconds) { g->calls.pulse(hand, strength, hz, seconds); }
void sausage_xr_dev_eyes(const void *rig, size_t rig_count, void *out, size_t out_count) { g->calls.eyes(rig, rig_count, out, out_count); }
void sausage_xr_dev_state(void *out, size_t out_count) { g->calls.state(out, out_count); }
uint32_t sausage_xr_dev_set_refresh_rate(float hz) { return g->calls.set_refresh_rate(hz); }
uint32_t sausage_xr_dev_set_foveation(uint32_t level) { return g->calls.set_foveation(level); }
void sausage_xr_dev_set_panels(const void *panels, size_t panel_count) { g->calls.set_panels(panels, panel_count); }
