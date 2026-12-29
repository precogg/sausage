/*
 * The smallest library that a session takes, for inspect_tests.blood: its state is how often it ticked, and it says that Blood "of
 * the tests" built it. It "traps" as a real one looks to the host: the export returns 0, and blood_last_trap_* tell of it.
 *
 * Its inspector answers "world" with the size it was given, the tick and the count of bytes in the body. It refuses "refuse", gives
 * something that is no reply for "garble", and changes the state and traps for "trap". Built with -DNO_INSPECT it has none.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

enum { OK = 1, SAVE_PACKED = 0, SAVE_TEXT = 1, SAVE_LAYOUT = 2 };

static uint32_t g_ticks;
static char g_out[512];
static size_t g_len;

/* Keeps it for sausage_game_read, and gives its count of bytes plus one. */
static uint64_t give(const void *bytes, size_t len) {
    memcpy(g_out, bytes, len);
    g_len = len;
    return len + 1;
}
static uint64_t say(const char *text) { return give(text, strlen(text)); }

EXPORT uint32_t sausage_game_abi(void) { return 3; }
EXPORT size_t sausage_game_blood(uint8_t *out, size_t len) {
    static const char by[] = "of the tests";
    size_t n = sizeof by - 1 < len ? sizeof by - 1 : len;
    return memcpy(out, by, n), n;
}
EXPORT uint64_t sausage_game_open(uint64_t api) { return (void)api, 1; }
EXPORT uint32_t sausage_game_load(uint64_t inst, uint32_t format, const uint8_t *state, size_t len, const uint8_t *layout, size_t layout_len) {
    (void)inst, (void)layout, (void)layout_len;
    if (format != SAVE_PACKED || len != sizeof g_ticks) return 0;
    memcpy(&g_ticks, state, len);
    return OK;
}
EXPORT uint32_t sausage_game_start(uint64_t inst) { return (void)inst, OK; }
EXPORT uint32_t sausage_game_tick(uint64_t inst) { return (void)inst, g_ticks++, OK; }
EXPORT uint32_t sausage_game_draw(uint64_t inst, float w, float h) { return (void)inst, (void)w, (void)h, OK; }
EXPORT uint64_t sausage_game_save(uint64_t inst, uint32_t what) {
    char text[32];
    (void)inst;
    if (what == SAVE_PACKED) return give(&g_ticks, sizeof g_ticks);
    if (what == SAVE_LAYOUT) return say("ticks:u32");
    if (what != SAVE_TEXT) return say("{}");
    snprintf(text, sizeof text, "{\"ticks\":%u}", (unsigned)g_ticks);
    return say(text);
}
EXPORT uint32_t sausage_game_read(uint64_t inst, uint8_t *out, size_t len) { return (void)inst, memcpy(out, g_out, len < g_len ? len : g_len), OK; }
EXPORT uint32_t sausage_game_close(uint64_t inst) { return (void)inst, OK; }

#ifndef NO_INSPECT
EXPORT uint64_t sausage_game_inspect(uint64_t inst, float w, float h, const uint8_t *body, size_t len) {
    char op[32] = "", reply[256];
    (void)inst;
    memcpy(op, body, len < sizeof op ? len : sizeof op - 1);
    if (!strcmp(op, "trap")) return g_ticks += 1000, 0;
    if (!strcmp(op, "garble")) return say("no reply");
    if (!strcmp(op, "refuse")) return say("{\"ok\":false,\"diagnostic\":{\"code\":\"inspect.refused\",\"fix\":\"ask for the world\"}}");
    snprintf(reply, sizeof reply, "{\"ok\":true,\"reply\":\"%s %g %g %u %u\"}", op, w, h, (unsigned)g_ticks, (unsigned)len);
    return say(reply);
}
#endif

EXPORT int32_t blood_last_trap_code(void) { return 7; }
EXPORT const char *blood_last_trap_msg(void) { return "no such world"; }
EXPORT int32_t blood_thread_enter(void) { return 0; }
EXPORT void blood_thread_leave(void) {}
