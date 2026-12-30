/* The runner's side: the world, which outlives every build of the game. */
#include "box3d_dev.h"

static void frame(void) {}
static uint64_t none(uint8_t *out, size_t out_len) { (void)out; (void)out_len; return 0; }

static const SausageBox3d g_table = {.ext = {.size = sizeof(SausageBox3d), .abi = SAUSAGE_BOX3D_ABI, .frame = frame, .view = none, .problem = none}};

uint64_t sausage_box3d_dev_table(void) { return (uint64_t)(uintptr_t)&g_table; }
