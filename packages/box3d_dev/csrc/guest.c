/* The game library's side: its own copy of the table's address. */
#include "box3d_dev.h"

static const SausageBox3d *g;

uint32_t sausage_box3d_dev_abi(void) { return SAUSAGE_BOX3D_ABI; }

/* 0 when there is no table, or it is not the one this library was compiled for. */
uint32_t sausage_box3d_dev_bind(uint64_t table) {
    const SausageBox3d *t = (const SausageBox3d *)(uintptr_t)table;
    if (!t || t->ext.size != sizeof *t || t->ext.abi != SAUSAGE_BOX3D_ABI) return 0;
    g = t;
    return 1;
}
