/*
 * The smallest game there is, for dvr_tests.blood: a number that every input changes, and a box that falls. It uses the
 * table and the telemetry memory as packages/guest does, and it "traps" when the window is 666 wide, which is to return 0.
 * How often it loaded and ticked, also when a tick ran again, is told by the motors of the first seat.
 */
#include "../../guest/csrc/sausage_api.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

typedef struct { uint32_t words[15]; } Seat;
typedef struct { Seat seats[4]; uint32_t quit, view_w, rest[256]; } Input;
_Static_assert(offsetof(Input, view_w) == 244, "platform.InputFrame");
typedef struct { uint64_t x, ticks, body; } State;

static const SausageApi *g_api;
static State g_state;
static char g_out[256];
static float g_loads, g_ran;

static void tell(void) {
    float motors[16] = {g_loads / 100.0f, g_ran / 10000.0f};
    g_api->set_rumble(g_api->ctx, motors, 4);
}

EXPORT uint32_t sausage_game_abi(void) { return 3; }
EXPORT uint64_t sausage_game_open(uint64_t api) {
    g_api = (const SausageApi *)(uintptr_t)api;
    g_state = (State){.x = 7};
    return 1;
}
EXPORT uint32_t sausage_game_load(uint64_t inst, uint32_t format, const uint8_t *state, size_t len, const uint8_t *layout, size_t layout_len) {
    (void)inst, (void)format, (void)layout, (void)layout_len;
    if (len != sizeof g_state) return 2;
    memcpy(&g_state, state, len);
    return 1;
}
EXPORT uint32_t sausage_game_start(uint64_t inst) {
    (void)inst;
    if (!g_state.body) g_state.body = g_api->add_dynamic_box(g_api->ctx, 0, 0, 0, 0.5f, 0.5f, 0.5f, 1, 0.5f, 0);
    g_loads++;
    tell();
    return 1;
}
EXPORT uint32_t sausage_game_tick(uint64_t inst) {
    (void)inst;
    static Input in;
    g_api->poll(g_api->ctx, &in, 1);
    SausageTelemetry *t = g_api->telemetry;
    if (in.view_w == 666) {
        t->open[0] = 1u << 16 | 1u;
        t->depth = 1;
        return 0;
    }
    g_state.x = (g_state.x * 31 + in.view_w) % 1000003;
    g_state.ticks++;
    g_ran++;
    g_api->step(g_api->ctx, 1.0f / 60.0f + (float)in.view_w * 1e-5f);
    if (t->mask & 2u) {
        t->span[t->spans].channel = 1, t->span[t->spans].span = 1, t->span[t->spans].depth = 1, t->span[t->spans].us = 100;
        t->spans++;
    }
    if (in.view_w % 10 == 5) {
        memset(&t->log[t->logs], 0, sizeof t->log[0]);
        t->log[t->logs].tick = t->tick, t->log[t->logs].level = 2, t->log[t->logs].channel = 31, t->log[t->logs].len = 9;
        memcpy(t->log[t->logs].msg, "mark:five", 9);
        t->logs++;
    }
    tell();
    g_api->telemetry_flush(g_api->ctx, 0);
    return 1;
}
EXPORT uint32_t sausage_game_draw(uint64_t inst, float w, float h) { return (void)inst, (void)w, (void)h, 1; }

static uint64_t g_len;
EXPORT uint64_t sausage_game_save(uint64_t inst, uint32_t what) {
    (void)inst;
    if (what == 0) memcpy(g_out, &g_state, g_len = sizeof g_state);
    else if (what == 1) g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"x\":%llu,\"ticks\":%llu}", (unsigned long long)g_state.x, (unsigned long long)g_state.ticks);
    else g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{}");
    return g_len + 1;
}
EXPORT uint32_t sausage_game_read(uint64_t inst, uint8_t *out, size_t len) { return (void)inst, memcpy(out, g_out, len < g_len ? len : g_len), 1; }
EXPORT uint32_t sausage_game_close(uint64_t inst) { return (void)inst, 1; }

EXPORT int32_t blood_last_trap_code(void) { return 7; }
EXPORT const char *blood_last_trap_msg(void) { return "666 is too wide"; }
EXPORT int32_t blood_thread_enter(void) { return 0; }
EXPORT void blood_thread_leave(void) {}
