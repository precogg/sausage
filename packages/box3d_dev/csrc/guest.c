/* The game library's side: its own copy of the table's address, and one call through it per function. Without a table, or while the
 * runner has no world, all is refused and there is no answer that says why: box3d_dev.blood does. */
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

static int there(void) { return g && g->world; }

uint64_t sausage_box3d_dev_answer(uint8_t *out, size_t out_len) { return there() ? g->answer(out, out_len) : 0; }
uint32_t sausage_box3d_dev_ask(const uint8_t *json, size_t len) { return there() ? g->calls.ask(g->world, json, len) : 0; }
uint32_t sausage_box3d_dev_pose(uint64_t body, SgBox3dPose *out) { return there() ? g->calls.pose(g->world, body, out) : 0; }
uint32_t sausage_box3d_dev_impulse(uint64_t body, const SgV3 *impulse) { return there() ? g->calls.impulse(g->world, body, impulse) : 0; }
uint64_t sausage_box3d_dev_hits(SgBox3dHit *out, size_t out_len) { return there() ? g->calls.hits(g->world, out, out_len) : 0; }
uint32_t sausage_box3d_dev_cast_mover(const SgBox3dMover *mover, const SgV3 *delta, float *fraction, size_t one) { return there() ? g->calls.cast_mover(g->world, mover, delta, fraction, one) : 0; }
uint64_t sausage_box3d_dev_mover_planes(const SgBox3dMover *mover, SgBox3dPlane *out, size_t out_len) { return there() ? g->calls.mover_planes(g->world, mover, out, out_len) : SG_BOX3D_REFUSED; }
uint32_t sausage_box3d_dev_wind(uint64_t shape, const SgBox3dWind *wind, uint32_t wake) { return there() ? g->calls.wind(g->world, shape, wind, wake) : 0; }
uint32_t sausage_box3d_dev_buoyancy(uint64_t shape, const SgBox3dWater *water, uint32_t wake) { return there() ? g->calls.buoyancy(g->world, shape, water, wake) : 0; }
uint32_t sausage_box3d_dev_step(float dt, int32_t sub_steps) { return there() ? g->calls.step(g->world, dt, sub_steps) : 0; }
void sausage_box3d_dev_inspect(SgBox3dView *out) { if (there()) g->calls.inspect(g->world, out); }
