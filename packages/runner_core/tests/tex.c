/*
 * A game that keeps pictures in its state, for play_tests.blood (ADR 0071). Four places, each empty or the id of a picture one
 * pixel high, whose width the state keeps too: so a test can see that what the state names is there, and is what it thinks.
 * Its `on_reload` asks again for every picture the state keeps, as ADR 0071 asks of a game. With `churn` in the state, it lets
 * go of the first one instead, and loads another in its place when the next width is odd.
 *
 * A tick 800 to 803 wide puts a new picture into that place: a load when it is empty, else `replace_rgba`. 810 to 813 releases
 * it, and empties the place. 820 to 823 loads into an empty place, and then traps; 666 traps. 840 to 847 binds E to button
 * 1 << (width - 840), which the state keeps and `on_reload` binds again; 860 to 867 binds it and traps.
 * Requests: {"load":k} and {"release":k} do what those ticks do; {"trap":1} loads into an empty place and traps; {"churn":1}
 * and {"calm":1} set and clear `churn`; {"fragile":1} makes the next `on_reload` trap, without a change to the state.
 * Built with SHOW it has a show, as a game with one does (ADR 0043): its `on_reload` loads a picture of its own, and a new
 * instance answers a load with HOT_NOT_STARTED until its `on_reload` ran. After {"rewinds":1}, which is no change to the state,
 * its show loads a picture whenever the game goes back in the instance there is, as an `on_rewind` may.
 * Rumble tells how many ticks ran.
 */
#include <stdlib.h>
#include "../../guest/csrc/sausage_api.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

typedef struct { uint32_t words[16]; } Seat;
typedef struct { Seat seats[4]; uint32_t quit, view_w, rest[104]; } Input;
_Static_assert(offsetof(Input, view_w) == 260 && sizeof(Input) == 680, "platform.InputFrame");
typedef struct { uint16_t scancode; uint32_t mouse, buttons, ui_buttons, sticks; } Key;
_Static_assert(sizeof(Key) == 20, "platform.KeyBinding");
typedef struct { uint32_t id, w; } Pic;
typedef struct { uint64_t x, ticks; Pic pic[4]; uint32_t churn, keys; } State;

static const SausageApi *g_api;
static State g_state;
static char g_out[512];
static uint64_t g_len;
static float g_ran;
static int g_fragile;
#ifdef SHOW
static uint64_t g_opened, g_started;
static uint32_t g_show_pic, g_rewind_pic;
static int g_rewinds;
#endif

static void tell(void) {
    float motors[16] = {0.0f, g_ran / 10000.0f};
    g_api->set_rumble(g_api->ctx, motors, 4);
}

static uint32_t load(uint32_t w) {
    static uint8_t rgba[4 * 64];
    for (uint32_t i = 0; i < w; ++i) rgba[4 * i] = (uint8_t)w, rgba[4 * i + 1] = 0x40, rgba[4 * i + 2] = 0x80, rgba[4 * i + 3] = 0xff;
    return g_api->load_rgba(g_api->ctx, rgba, 4 * w, w, 0);
}
static uint32_t replace(uint32_t id, uint32_t w) {
    static uint8_t rgba[4 * 64];
    for (uint32_t i = 0; i < w; ++i) rgba[4 * i] = (uint8_t)w, rgba[4 * i + 1] = 0x40, rgba[4 * i + 2] = 0x80, rgba[4 * i + 3] = 0xff;
    return g_api->replace_rgba(g_api->ctx, id, rgba, 4 * w, w, 0);
}
/* The width of the next picture, of the state alone, so that a tick that runs again makes the same. */
static uint32_t next_width(void) {
    uint32_t w = 1 + (uint32_t)((g_state.x * 13 + g_state.ticks) % 7);
    g_state.x = (g_state.x * 31 + w) % 1000003;
    return w;
}
static void put(int k) {
    uint32_t w = next_width();
    if (!g_state.pic[k].id) g_state.pic[k] = (Pic){load(w), w};
    else if (replace(g_state.pic[k].id, w)) g_state.pic[k].w = w;
}
static void drop(int k) {
    if (!g_state.pic[k].id) return;
    g_api->release(g_api->ctx, 1, g_state.pic[k].id);
    g_state.pic[k] = (Pic){0, 0};
}
static void bind(uint32_t buttons) {
    Key e = { .scancode = 8, .buttons = buttons };
    g_api->bind_keys(g_api->ctx, &e, 1);
}

EXPORT uint32_t sausage_game_abi(void) { return 3; }
EXPORT size_t sausage_game_blood(uint8_t *out, size_t len) {
    (void)len;
    memcpy(out, "of the tests", 12);
    return 12;
}
EXPORT uint64_t sausage_game_open(uint64_t api) {
    g_api = (const SausageApi *)(uintptr_t)api;
    g_state = (State){.x = 7};
#ifdef SHOW
    g_show_pic = g_rewind_pic = 0;
    return ++g_opened;
#else
    return 1;
#endif
}
EXPORT uint32_t sausage_game_load(uint64_t inst, uint32_t format, const uint8_t *state, size_t len, const uint8_t *layout, size_t layout_len) {
    (void)inst, (void)format, (void)layout, (void)layout_len;
    if (len != sizeof g_state) return 2;
    memcpy(&g_state, state, len);
#ifdef SHOW
    if (inst != g_started) return 3;
    if (g_rewinds) g_rewind_pic = load(24);
#endif
    return 1;
}
EXPORT uint32_t sausage_game_start(uint64_t inst) {
    (void)inst;
    if (g_fragile) {
        g_fragile = 0;
        return 0;
    }
#ifdef SHOW
    g_started = inst;
    g_show_pic = load(16);
#endif
    for (int k = 0; k < 4; ++k) {
        if (!g_state.pic[k].id) continue;
        if (k == 0 && g_state.churn) {
            drop(0);
            uint32_t w = next_width();
            if (w % 2) g_state.pic[0] = (Pic){load(w), w};
        } else g_state.pic[k].id = load(g_state.pic[k].w);
    }
    if (g_state.keys) bind(g_state.keys);
    tell();
    return 1;
}

EXPORT uint32_t sausage_game_tick(uint64_t inst) {
    (void)inst;
    static Input in;
    g_api->poll(g_api->ctx, &in, 1);
    uint32_t w = in.view_w;
    if (w == 666) return 0;
    if (w >= 820 && w < 824) {
        if (!g_state.pic[w - 820].id) put((int)(w - 820));
        return 0;
    }
    if (w >= 860 && w < 868) {
        bind(1u << (w - 860));
        return 0;
    }
    if (w >= 800 && w < 804) put((int)(w - 800));
    if (w >= 810 && w < 814) drop((int)(w - 810));
    if (w >= 840 && w < 848) bind(g_state.keys = 1u << (w - 840));
    g_state.x = (g_state.x * 31 + w) % 1000003;
    g_state.ticks++;
    g_ran++;
    tell();
    return 1;
}
EXPORT uint32_t sausage_game_draw(uint64_t inst, float w, float h) { return (void)inst, (void)w, (void)h, 1; }

EXPORT uint64_t sausage_game_save(uint64_t inst, uint32_t what) {
    (void)inst;
    if (what == 0) memcpy(g_out, &g_state, g_len = sizeof g_state);
    else if (what == 1) {
        g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"x\":%llu,\"ticks\":%llu,\"pics\":[%u,%u,%u,%u],\"widths\":[%u,%u,%u,%u],\"churn\":%u,\"keys\":%u}",
            (unsigned long long)g_state.x, (unsigned long long)g_state.ticks, g_state.pic[0].id, g_state.pic[1].id, g_state.pic[2].id, g_state.pic[3].id,
            g_state.pic[0].w, g_state.pic[1].w, g_state.pic[2].w, g_state.pic[3].w, g_state.churn, g_state.keys);
    } else g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{}");
    return g_len + 1;
}
EXPORT uint32_t sausage_game_read(uint64_t inst, uint8_t *out, size_t len) { return (void)inst, memcpy(out, g_out, len < g_len ? len : g_len), 1; }
EXPORT uint32_t sausage_game_close(uint64_t inst) { return (void)inst, 1; }

EXPORT uint64_t sausage_game_request(uint64_t inst, const uint8_t *body, size_t len) {
    char text[128] = "";
    (void)inst;
    memcpy(text, body, len < sizeof text - 1 ? len : sizeof text - 1);
    const char *at;
    if ((at = strstr(text, "\"load\":"))) put(atoi(at + 7) & 3);
    if ((at = strstr(text, "\"release\":"))) drop(atoi(at + 10) & 3);
    if (strstr(text, "\"churn\"")) g_state.churn = 1;
    if (strstr(text, "\"calm\"")) g_state.churn = 0;
    if (strstr(text, "\"fragile\"")) g_fragile = 1;
#ifdef SHOW
    if (strstr(text, "\"rewinds\"")) g_rewinds = 1;
#endif
    if (strstr(text, "\"trap\"")) {
        for (int k = 0; k < 4; ++k)
            if (!g_state.pic[k].id) { put(k); break; }
        return 0;
    }
    g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"ok\":true,\"reply\":\"{\\\"x\\\":%llu}\"}", (unsigned long long)g_state.x);
    return g_len + 1;
}

EXPORT int32_t blood_last_trap_code(void) { return 7; }
EXPORT const char *blood_last_trap_msg(void) { return "the picture game trapped"; }
EXPORT int32_t blood_thread_enter(void) { return 0; }
EXPORT void blood_thread_leave(void) {}
