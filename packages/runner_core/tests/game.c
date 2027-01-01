/*
 * The smallest game there is, for dvr_tests.blood: a number that every input changes, and a box that falls. It uses the
 * table and the telemetry memory as packages/guest does, and it "traps" when the window is 666 wide, which is to return 0.
 * How often it loaded and ticked, also when a tick ran again, is told by the motors of the first seat.
 *
 * Its requests, for request_tests.blood: {"set":N} puts N in the number, {"add":N} adds N to it, {"get":1} only tells it, {"bad":1} and
 * {"trap":1} change it and then refuse or trap, and {"body":1} adds a body to the world and nothing to the state. Built with -DNO_REQUEST it takes none.
 * {"shows":1} makes every draw from then on render a frame, seen from (1, 2, 3), without a change to the state.
 * Its editor, for editor_tests.blood, renders one seen from (4, 5, 6) with a line in it, and tells the eye_x of the "camera" it was
 * given, its size and its "look". It refuses "bad", renders nothing for "blank", and changes the state and traps for "trap".
 * For a frame of the held viewport, for editing_tests.blood, its "view" says what it was given, "keep" counts the fresh ones, and the
 * typed text says what it wants: "turn" the mouse, "type" in a field, or "commit" a change.
 * on_reload traps, too, when the asset mood.txt says "sour".
 * A tick 700 to 715 wide binds E to button 1 << (width - 700). Built with TRAP_ON_RELOAD, on_reload binds E to West and traps,
 * and so does every build when the number is 424242.
 * Built with SEATS it seats its pads itself (ADR 0072): a seat keeps the pad it took first, by fingerprint; one that lost
 * it waits for that pad, and a new pad takes the first seat that never had one. Who sits where is in its state and changes x.
 * With WINDOW_SEATS as well it has that state, and leaves its pads to the window.
 * Built with SHOW it has a show, as a game with one does (ADR 0043): a new instance answers a load with HOT_NOT_STARTED
 * until its on_reload ran. {"break":1} makes {"brittle":1}, which adds 3, trap from then on, without a change to the state;
 * {"mend":1} ends that. Built with KEEPER it has a world outside (ADR 0086): a number that goes up in every live tick, which it notes, keeps for the
 * tick and mixes into x. It keeps it before all else, so a tick that traps has kept it too. A tick 670 wide keeps too much, and
 * one 671 wide keeps nothing. One 672 wide hears something over link 6 and does not keep it. With TRAP_FIRST as well it notes and keeps in its first tick, and then traps.
 * Built with FRAME it has a function that runs after each tick (ADR 0100). A tick that finds that it did not run since the tick before,
 * or ran twice, adds 500 to x, so x is that of a.so only when all is well. After a tick 680 wide it traps. Its on_reload asks for three
 * files, and the function takes one in each of the first three ticks. Any other answer, or none, adds 500 as well.
 * A tick 720 to 735 wide binds E to button 1 << (width - 720), and then traps.
 * Built with REBUILD its on_reload removes its body and adds the same one again, under another id.
 * Built with INSPECT it has an inspector (ADR 0115), told by requests that change nothing of the state: {"world":"3d"}, {"world":"split"} with
 * two panes, {"world":"2d"} with a letterbox, {"world":"menu"}, {"menu_after":N} for a menu from the tick N on, {"blank":0|1} for a `draw`
 * without a frame, {"breaks":"world"}, "track", "draw" or "" for the op that stops it, {"wet":0|1} for a draw of the game that changes its
 * physics. {"seen":1} tells how often it drew and was asked, what the last op had, how much of the picture the host said was covered,
 * whose lines it keeps ("cached", the cache_id of the last world that was published) and whether the last "draw" was for those.
 * In 3D there is a ball around the middle of the game's picture that moves a little, and a box behind it at even ticks. In the right pane
 * there is a post.
 * Built with KEEPER and XR its state also follows the poses of a headset: see State.
 * Built with KEEPER and TOUCH it takes the fingers of a touch screen and its state follows them: see State. TAKE=0 makes it say that it takes
 * none, and NO_TAKE that it says nothing. A tick 673 wide asks for none any more. With TRAP_ON_RELOAD it says so and then traps.
 * Built with TABLE it takes a table of that version only, as packages/guest did when the version was that.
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
/* platform.XrInput: head and hands begin after three numbers, and a hand has 25. */
typedef struct { uint32_t flags, buttons, touches; float head[7]; struct { uint32_t flags; float grip[7], aim[7], velocity[3], spin[3], trigger, squeeze, stick_x, stick_y; } hands[2]; } Xr;
/* platform.TouchInput, and a platform.Touch in it. */
typedef struct { uint32_t count; float points, safe[4]; struct { uint32_t id, flags; float from_x, from_y, x, y; } all[8]; } Touches;
typedef struct { Seat seats[4]; uint32_t quit, view_w, rest[44]; Xr xr; Touches touch; } Input;
_Static_assert(offsetof(Input, view_w) == 260 && offsetof(Input, xr) == 440 && sizeof(Xr) == 240 && offsetof(Input, touch) == 680 && sizeof(Touches) == 216 && sizeof(Input) == 896, "platform.InputFrame");
typedef struct { uint32_t device_id; uint64_t fingerprint; uint32_t family, connected; float move_x, move_y, look_x, look_y; uint32_t buttons, ui_buttons; } Pad;
_Static_assert(sizeof(Pad) == 48, "platform.RawPadState");
#ifdef SEATS
/* calls: the ticks that seated pads; keys: the family on seat 0 of the frame as polled, before the game seats it */
typedef struct { uint64_t x, ticks, body; uint64_t print[4]; uint32_t device[4], lost[4], calls, keys; } State;
#elif defined(XR)
/* and hands: all that the poses ever were; told: how often the play space was recentered; now: the y of the right hand, in mm */
typedef struct { uint64_t x, ticks, body, heard, hands, told, now; } State;
#elif defined(TOUCH)
/* fingers: all that the touch screen ever was; began, ended, cancelled: how often; down: how many there are now; at: the x of the first, points: the scale, both in hundredths; top: the inset there */
typedef struct { uint64_t x, ticks, body, heard, fingers, began, ended, cancelled, down, at, points, top; } State;
#elif defined(KEEPER)
typedef struct { uint64_t x, ticks, body, heard; } State; /* heard: what the last tick was given */
#else
typedef struct { uint64_t x, ticks, body; } State;
#endif
typedef struct { uint16_t scancode; uint32_t mouse, buttons, ui_buttons, sticks; } Key;
_Static_assert(sizeof(Key) == 20, "platform.KeyBinding");

static const SausageApi *g_api;
static State g_state;
static char g_out[8192];
static float g_loads, g_ran;
static int g_brittle, g_shows;
#ifdef INSPECT
static int g_kind = 3, g_blank, g_wet, g_draws, g_asked[3], g_matched;
static uint64_t g_cached;
static uint64_t g_menu_after = UINT64_MAX;
static char g_breaks[16], g_last[64];
static float g_covered;
#endif
#ifdef SHOW
static uint64_t g_opened, g_started;
#endif

#ifdef FRAME
static uint64_t g_frames = 1, g_frame_of; /* how often it ran since the last tick, and which tick that was */
static uint32_t g_width;
static uint64_t g_first; /* the first of the files that this instance asked for */
static uint32_t g_answers;
#endif

#ifdef KEEPER
enum { SESSION = 5 };
static uint64_t g_world = 1000; /* outside of the state */
typedef struct { char secret[8]; uint64_t world; } NoteText;

static void hear(uint32_t width) {
    static uint8_t much[70000];
    uint64_t given = 0;
    uint64_t got = g_api->keeper_tick(g_api->ctx, SESSION, (uint8_t *)&given, sizeof given);
    uint32_t source = (uint32_t)(got >> 32);
    if (source == 0) {
        given = ++g_world;
        NoteText n = {"TICKET7", g_world};
        g_api->keeper_note(g_api->ctx, SESSION, (const uint8_t *)&n, sizeof n);
    }
#ifdef TRAP_FIRST
    given = 99;
    NoteText n = {"TICKET9", 99};
    g_api->keeper_note(g_api->ctx, SESSION, (const uint8_t *)&n, sizeof n);
#endif
    if (width == 670) g_api->keeper_keep_tick(g_api->ctx, SESSION, much, sizeof much);
    else if (width != 671 && source != 1) g_api->keeper_keep_tick(g_api->ctx, SESSION, (const uint8_t *)&given, sizeof given);
    /* What it hears over link 6 in a live tick 672 wide, it does not keep; packages/net_dev says so with an empty piece. */
    if (width == 672 && source == 0) g_api->keeper_keep_tick(g_api->ctx, 6, much, 0);
    /* An empty piece takes no other's place. */
    if (width != 671 && source == 0) g_api->keeper_keep_tick(g_api->ctx, SESSION, much, 0);
    g_state.heard = given;
    g_state.x = (g_state.x * 7 + given) % 1000003;
}
#endif

static void tell(void) {
    float motors[16] = {g_loads / 100.0f, g_ran / 10000.0f};
    g_api->set_rumble(g_api->ctx, motors, 4);
}

EXPORT uint32_t sausage_game_abi(void) { return 3; }
#ifndef BLOOD
#define BLOOD "of the tests"
#endif
#ifndef NO_BLOOD
EXPORT size_t sausage_game_blood(uint8_t *out, size_t len) {
    size_t n = sizeof BLOOD - 1 < len ? sizeof BLOOD - 1 : len;
    memcpy(out, BLOOD, n);
    return n;
}
#endif
#ifdef ENGINE
EXPORT size_t sausage_game_engine(uint8_t *out, size_t len) {
    size_t n = sizeof ENGINE - 1 < len ? sizeof ENGINE - 1 : len;
    memcpy(out, ENGINE, n);
    return n;
}
#endif
EXPORT uint64_t sausage_game_open(uint64_t api) {
#ifdef TABLE
    if (((const SausageApi *)(uintptr_t)api)->version != TABLE) return UINT64_MAX;
#endif
    g_api = (const SausageApi *)(uintptr_t)api;
    g_state = (State){.x = 7};
#ifdef FRAME
    g_frames = 1, g_frame_of = 0;
#endif
#ifdef SHOW
    return ++g_opened;
#else
    return 1;
#endif
}
EXPORT uint32_t sausage_game_load(uint64_t inst, uint32_t format, const uint8_t *state, size_t len, const uint8_t *layout, size_t layout_len) {
    (void)inst, (void)format, (void)layout, (void)layout_len;
    if (len != sizeof g_state) return 2;
    memcpy(&g_state, state, len);
#ifdef FRAME
    g_frames = 1, g_frame_of = g_state.ticks; /* what is saved had it already */
#endif
#ifdef SHOW
    if (inst != g_started) return 3;
#endif
    return 1;
}
EXPORT uint32_t sausage_game_start(uint64_t inst) {
    (void)inst;
#ifdef SHOW
    g_started = inst;
#endif
#ifdef FRAME
    g_first = g_api->load_ask(g_api->ctx, (const uint8_t *)"one", 3), g_answers = 0;
    g_api->load_ask(g_api->ctx, (const uint8_t *)"two", 3), g_api->load_ask(g_api->ctx, (const uint8_t *)"three", 5);
#endif
#ifdef REBUILD
    uint32_t body = (uint32_t)g_state.body;
    if (body) g_api->remove_bodies(g_api->ctx, &body, 1), g_state.body = 0;
#endif
    if (!g_state.body) g_state.body = g_api->add_dynamic_box(g_api->ctx, 0, 0, 0, 0.5f, 0.5f, 0.5f, 1, 0.5f, 0);
#if defined(SEATS) && !defined(WINDOW_SEATS)
    g_api->own_seats(g_api->ctx);
#endif
    g_loads++;
    tell();
#if defined(TOUCH) && !defined(NO_TAKE)
#ifndef TAKE
#define TAKE 1
#endif
    g_api->take_touches(g_api->ctx, TAKE);
#endif
#ifdef KEEPER
    NoteText n;
    if (g_api->keeper_noted(g_api->ctx, SESSION, (uint8_t *)&n, sizeof n) == sizeof n) g_world = n.world;
    g_api->telemetry_flush(g_api->ctx, 2); /* as the glue does after `on_reload` */
#endif
    uint8_t mood[8] = "";
    if (g_api->asset_has(g_api->ctx, (const uint8_t *)"mood.txt", 8)) {
        uint64_t n = g_api->asset(g_api->ctx, (const uint8_t *)"mood.txt", 8, NULL, 0);
        if (n < sizeof mood) g_api->asset(g_api->ctx, (const uint8_t *)"mood.txt", 8, mood, n);
    }
#ifndef TRAP_ON_RELOAD
    if (g_state.x == 424242 || !strncmp((char *)mood, "sour", 4))
#endif
    {
        Key west = { .scancode = 8, .buttons = 4 };
        g_api->bind_keys(g_api->ctx, &west, 1);
        return 0;
    }
    return 1;
}
#ifdef SEATS
static int held_by(uint32_t device) {
    for (int i = 0; i < 4; ++i)
        if (device && g_state.device[i] == device) return i;
    return -1;
}

/* The game's own seating, before its tick. The tick's x then counts who plays, and what they press. */
static void seat(Input *in) {
    Pad pads[8] = {{0}}; /* a mut slice that Blood is given must hold valid values: its family is an enum */
    if (!g_api->raw_pads(g_api->ctx, pads, 8)) return; /* a tick of before: the frame has its seats */
    g_state.calls++, g_state.keys = in->seats[0].words[15];
    for (int i = 0; i < 4; ++i) {
        int there = 0;
        for (int k = 0; k < 8; ++k) there |= pads[k].connected && pads[k].device_id == g_state.device[i];
        if (g_state.device[i] && !there) g_state.device[i] = 0, g_state.lost[i] = 1;
    }
    for (int k = 0; k < 8; ++k) {
        if (!pads[k].connected || held_by(pads[k].device_id) >= 0) continue;
        int to = -1;
        for (int i = 0; i < 4 && to < 0; ++i) if (g_state.lost[i] && g_state.print[i] == pads[k].fingerprint) to = i;
        for (int i = 0; i < 4 && to < 0; ++i) if (!g_state.print[i]) to = i;
        if (to < 0) continue;
        g_state.device[to] = pads[k].device_id, g_state.print[to] = pads[k].fingerprint, g_state.lost[to] = 0;
    }
    uint32_t rumble[4] = {0};
    for (int i = 0; i < 4; ++i) {
        Seat s = {{0}};
        for (int k = 0; k < 8; ++k)
            if (g_state.device[i] && pads[k].device_id == g_state.device[i]) s.words[0] = 1, s.words[5] = pads[k].buttons, s.words[15] = pads[k].family;
        if (i > 0 || s.words[0]) in->seats[i] = s;
        rumble[i] = g_state.device[i];
        g_state.x = (g_state.x * 7 + s.words[0] * (i + 1) + s.words[5]) % 1000003;
    }
    /* A frame 667 wide swaps the rumble of seats 0 and 1, and so does one 668 wide, which then traps on an odd tick. */
    if (in->view_w == 667 || in->view_w == 668) { uint32_t r = rumble[0]; rumble[0] = rumble[1], rumble[1] = r; }
    /* A frame 669 wide loses its headset: XrInput {}, whose rotations are no turn and not all zeros. */
    if (in->view_w == 669) {
        Xr none = {.head = {0, 0, 0, 0, 0, 0, 1}};
        for (int i = 0; i < 2; ++i) none.hands[i].grip[6] = none.hands[i].aim[6] = 1;
        in->xr = none;
    }
    g_api->seated(g_api->ctx, in, 1, rumble, 4);
}
#endif

EXPORT uint32_t sausage_game_tick(uint64_t inst) {
    (void)inst;
    static Input in;
    g_api->poll(g_api->ctx, &in, 1);
    SausageTelemetry *t = g_api->telemetry;
#ifdef KEEPER
    hear(in.view_w);
#endif
#ifdef XR
    uint32_t words[sizeof(Xr) / 4];
    memcpy(words, &in.xr, sizeof words);
    for (size_t i = 0; i < sizeof words / 4; ++i) g_state.hands = (g_state.hands * 31 + words[i]) % 1000003;
    g_state.told += in.xr.flags >> 3 & 1;
    g_state.now = (uint64_t)(in.xr.hands[1].grip[1] * 1000.0f + 0.5f);
#endif
#ifdef TOUCH
    uint32_t touched[sizeof(Touches) / 4];
    memcpy(touched, &in.touch, sizeof touched);
    for (size_t i = 0; i < sizeof touched / 4; ++i) g_state.fingers = (g_state.fingers * 31 + touched[i]) % 1000003;
    g_state.down = 0, g_state.at = in.touch.count ? (uint64_t)(in.touch.all[0].x * 100.0f + 0.5f) : 0;
    for (uint32_t i = 0; i < in.touch.count && i < 8; ++i) {
        uint32_t f = in.touch.all[i].flags;
        g_state.began += f & 1, g_state.ended += f >> 1 & 1, g_state.cancelled += f >> 2 & 1, g_state.down += !(f & 2);
    }
    g_state.points = (uint64_t)(in.touch.points * 100.0f + 0.5f), g_state.top = (uint64_t)in.touch.safe[1];
    if (in.view_w == 673) g_api->take_touches(g_api->ctx, 0);
#endif
#ifdef FRAME
    if (g_frames != 1 || g_frame_of != g_state.ticks) g_state.x += 500;
    g_frames = 0, g_width = in.view_w;
#endif
#ifdef TRAP_FIRST
    return 0;
#endif
    if (in.view_w == 666) {
        t->open[0] = 1u << 16 | 1u;
        t->depth = 1;
        return 0;
    }
    if (in.view_w >= 700 && in.view_w < 716) {
        Key e = { .scancode = 8, .buttons = 1u << (in.view_w - 700) };
        g_api->bind_keys(g_api->ctx, &e, 1);
    }
    if (in.view_w >= 720 && in.view_w < 736) {
        Key e = { .scancode = 8, .buttons = 1u << (in.view_w - 720) };
        g_api->bind_keys(g_api->ctx, &e, 1);
        return 0;
    }
#ifdef SEATS
    seat(&in);
    if (in.view_w == 668 && g_state.ticks % 2 == 1) {
        t->open[0] = 1u << 16 | 1u;
        t->depth = 1;
        return 0;
    }
#endif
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
#ifdef FRAME
EXPORT uint32_t sausage_game_frame(uint64_t inst) {
    (void)inst;
    g_frames++, g_frame_of = g_state.ticks;
    struct { uint64_t token, bytes; uint32_t ok, away; } head = {0};
    static uint8_t bytes[1024];
    uint32_t came = g_api->load_next(g_api->ctx, sizeof bytes, 1, &head, 1);
    if (came) g_api->load_take(g_api->ctx, bytes, head.bytes);
    if (came != (g_answers < 3) || (came && head.token != g_first + g_answers)) g_state.x += 500;
    if (came) g_answers++;
    SausageTelemetry *t = g_api->telemetry;
    if (t->mask & 1u << 8) t->counter[t->counters].channel = 8, t->counter[t->counters].metric = 3, t->counter[t->counters++].value = (float)g_state.ticks;
    if (g_width == 680) return 0;
    g_api->telemetry_flush(g_api->ctx, 3);
    return 1;
}
#endif
#ifdef FRAME
EXPORT uint32_t sausage_game_frame_limit(uint64_t inst) {
    (void)inst;
    return g_width == 681 ? 0 : g_width == 682 ? 31 : 1;
}
#endif
/* platform.Viewport: its rectangle, and a camera with an eye, a target, fov, roll, near and far. */
static void render(float x, float y, float z, float w, float h, size_t lines) {
    float view[14] = {0, 0, w, h, x, y, z, 0, 0, 0, 50, 0, 0.1f, 1000}, line[10] = {0, 0, 0, 1, 1, 1, 1, 1, 1, 1};
    g_api->render_frame(g_api->ctx, view, 1, NULL, 0, NULL, 0, NULL, 0, line, lines, NULL, 0);
}
EXPORT uint32_t sausage_game_draw(uint64_t inst, float w, float h) {
    (void)inst;
#ifdef INSPECT
    float facts[32] = {0};
    g_api->host_facts(g_api->ctx, facts, 1);
    g_covered = facts[5], g_draws++;
    if (g_wet) {
        uint32_t body = (uint32_t)g_state.body;
        g_api->step(g_api->ctx, 0.5f);
        g_api->add_dynamic_box(g_api->ctx, 9, 9, 9, 1, 1, 1, 1, 0.5f, 0);
        g_api->remove_bodies(g_api->ctx, &body, 1);
    }
    if (g_kind == 4) {
        float two[28] = {0, 0, w / 2, h, 1, 2, 3, 0, 0, 0, 50, 0, 0.1f, 1000, w / 2, 0, w / 2, h, 21, 2, 3, 20, 0, 0, 50, 0, 0.1f, 1000};
        g_api->render_frame(g_api->ctx, two, 2, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
        return 1;
    }
#endif
    if (g_shows) render(1, 2, 3, w, h, 0);
    return 1;
}

static uint64_t g_len;
#if !defined(SEATS) && !defined(KEEPER)
EXPORT uint64_t sausage_game_snapshot_json(const uint8_t *bytes, size_t len, uint8_t *out, size_t cap) {
    State saved;
    if (len != sizeof saved) return 0;
    memcpy(&saved, bytes, len);
    return (uint64_t)snprintf((char *)out, cap, "{\"x\":%llu,\"ticks\":%llu}",
                              (unsigned long long)saved.x, (unsigned long long)saved.ticks);
}
#endif
EXPORT uint64_t sausage_game_save(uint64_t inst, uint32_t what) {
    (void)inst;
    if (what == 0) memcpy(g_out, &g_state, g_len = sizeof g_state);
#ifdef SEATS
    else if (what == 1) g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"x\":%llu,\"ticks\":%llu,\"seats\":[%u,%u,%u,%u],\"lost\":[%u,%u,%u,%u],\"calls\":%u,\"keys\":%u}", (unsigned long long)g_state.x, (unsigned long long)g_state.ticks,
        (unsigned)(g_state.print[0] & 0xff), (unsigned)(g_state.print[1] & 0xff), (unsigned)(g_state.print[2] & 0xff), (unsigned)(g_state.print[3] & 0xff), g_state.lost[0], g_state.lost[1], g_state.lost[2], g_state.lost[3], g_state.calls, g_state.keys);
#elif defined(XR)
    else if (what == 1) g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"x\":%llu,\"ticks\":%llu,\"heard\":%llu,\"hands\":%llu,\"told\":%llu,\"now\":%llu}", (unsigned long long)g_state.x, (unsigned long long)g_state.ticks, (unsigned long long)g_state.heard, (unsigned long long)g_state.hands, (unsigned long long)g_state.told, (unsigned long long)g_state.now);
#elif defined(TOUCH)
    else if (what == 1) g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"x\":%llu,\"ticks\":%llu,\"heard\":%llu,\"fingers\":%llu,\"began\":%llu,\"ended\":%llu,\"cancelled\":%llu,\"down\":%llu,\"at\":%llu,\"points\":%llu,\"top\":%llu}", (unsigned long long)g_state.x, (unsigned long long)g_state.ticks, (unsigned long long)g_state.heard, (unsigned long long)g_state.fingers, (unsigned long long)g_state.began, (unsigned long long)g_state.ended, (unsigned long long)g_state.cancelled, (unsigned long long)g_state.down, (unsigned long long)g_state.at, (unsigned long long)g_state.points, (unsigned long long)g_state.top);
#elif defined(KEEPER)
    else if (what == 1) g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"x\":%llu,\"ticks\":%llu,\"heard\":%llu}", (unsigned long long)g_state.x, (unsigned long long)g_state.ticks, (unsigned long long)g_state.heard);
#else
    else if (what == 1) g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"x\":%llu,\"ticks\":%llu}", (unsigned long long)g_state.x, (unsigned long long)g_state.ticks);
#endif
    else g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{}");
    return g_len + 1;
}
EXPORT uint32_t sausage_game_read(uint64_t inst, uint8_t *out, size_t len) { return (void)inst, memcpy(out, g_out, len < g_len ? len : g_len), 1; }
EXPORT uint32_t sausage_game_close(uint64_t inst) { return (void)inst, 1; }

#ifndef NO_REQUEST
EXPORT uint64_t sausage_game_request(uint64_t inst, const uint8_t *body, size_t len) {
    char text[128] = "";
    (void)inst;
    memcpy(text, body, len < sizeof text - 1 ? len : sizeof text - 1);
    const char *set = strstr(text, "\"set\":");
    if (set) g_state.x = strtoull(set + 6, NULL, 10);
    const char *add = strstr(text, "\"add\":");
    if (add) g_state.x += strtoull(add + 6, NULL, 10);
    if (strstr(text, "\"break\"")) g_brittle = 1;
    if (strstr(text, "\"mend\"")) g_brittle = 0;
    if (strstr(text, "\"shows\"")) g_shows = 1;
#ifdef INSPECT
    if (strstr(text, "\"world\":\"3d")) g_kind = 3;
    if (strstr(text, "\"world\":\"split")) g_kind = 4;
    if (strstr(text, "\"world\":\"2d")) g_kind = 2;
    if (strstr(text, "\"world\":\"menu")) g_kind = 0;
    const char *after = strstr(text, "\"menu_after\":"), *blank = strstr(text, "\"blank\":"), *wet = strstr(text, "\"wet\":"), *breaks = strstr(text, "\"breaks\":\"");
    if (after) g_menu_after = strtoull(after + 13, NULL, 10);
    if (blank) g_blank = atoi(blank + 8);
    if (wet) g_wet = atoi(wet + 6);
    if (breaks) { size_t n = 0; for (breaks += 10; breaks[n] && breaks[n] != '"' && n < sizeof g_breaks - 1; n++) g_breaks[n] = breaks[n]; g_breaks[n] = 0; }
    if (strstr(text, "\"seen\"")) {
        g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"ok\":true,\"reply\":\"{\\\"draws\\\":%d,\\\"asked\\\":[%d,%d,%d],\\\"last\\\":\\\"%s\\\",\\\"covered\\\":%d,\\\"cached\\\":%llu,\\\"matched\\\":%s}\"}", g_draws, g_asked[0], g_asked[1], g_asked[2], g_last, (int)g_covered, (unsigned long long)g_cached, g_matched ? "true" : "false");
        return g_len + 1;
    }
#endif
    if (strstr(text, "\"brittle\"")) {
        g_state.x += 3;
        if (g_brittle) return 0;
    }
    if (strstr(text, "\"body\"")) g_api->add_dynamic_box(g_api->ctx, 3, 0, 0, 0.5f, 0.5f, 0.5f, 1, 0.5f, 0);
    if (strstr(text, "bad") || strstr(text, "trap")) g_state.x = 0;
    if (strstr(text, "trap")) return 0;
    if (strstr(text, "bad")) g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"ok\":false,\"diagnostic\":{\"code\":\"game.bad\",\"field\":\"bad\",\"fix\":\"ask for less\"}}");
    else g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"ok\":true,\"reply\":\"{\\\"x\\\":%llu}\"}", (unsigned long long)g_state.x);
    return g_len + 1;
}
/* A text field of the JSON, up to its next quote. */
static const char *field(const char *text, const char *name, char *out, size_t most) {
    const char *at = strstr(text, name);
    size_t n = 0;
    if (at) for (at += strlen(name); at[n] && at[n] != '"' && n < most - 1; n++) out[n] = at[n];
    out[n] = 0;
    return out;
}
static uint64_t held(const char *text) {
    static int fresh;
    char keep[32], typed[32], reply[64], doc[32];
    const char *x = strstr(text, "\"mouse_x\":"), *b = strstr(text, "\"mouse_buttons\":"), *eye = strstr(text, "\"eye_x\":"), *k = strstr(text, "\"keycode\":");
    const int is_fresh = strstr(text, "\"fresh\":true") != NULL;
    fresh += is_fresh;
    field(text, "\"keep\":\"", keep, sizeof keep), field(text, "\"text\":\"", typed, sizeof typed), field(text, "\"reply\":\"", reply, sizeof reply), field(text, "\n", doc, sizeof doc);
    char more[256] = "";
    if (is_fresh) snprintf(more, sizeof more, ",\\\"scene\\\":\\\"court\\\",\\\"keep\\\":\\\"k%d\\\"", fresh);
    if (!strcmp(typed, "type")) snprintf(more, sizeof more, ",\\\"typing\\\":{\\\"x\\\":1,\\\"y\\\":2,\\\"w\\\":3,\\\"h\\\":4}");
    if (!strcmp(typed, "commit")) snprintf(more, sizeof more, ",\\\"commit\\\":\\\"{}\\\",\\\"scene_file\\\":\\\"court.scene.toml\\\"");
    g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"ok\":true,\"reply\":\"{\\\"relative_cursor\\\":%s%s,\\\"view\\\":{\\\"seen\\\":\\\"%s%s%s%s x%d b%d eye%d key%d keep:%s text:%s reply:%s doc:%s\\\"}}\"}", strcmp(typed, "turn") ? "false" : "true", more,
        is_fresh ? "F" : "", strstr(text, "\"opened\":true") ? "O" : "", strstr(text, "\"revived\":true") ? "R" : "", strstr(text, "\"sent\":true") ? "S" : "", x ? atoi(x + 10) : -1, b ? atoi(b + 16) : -1, eye ? atoi(eye + 8) : -1, k ? atoi(k + 10) : 0, keep, typed, reply, doc);
    return g_len + 1;
}
EXPORT uint64_t sausage_game_edit(uint64_t inst, float w, float h, const uint8_t *body, size_t len) {
    char text[4096] = "";
    (void)inst;
    memcpy(text, body, len < sizeof text - 1 ? len : sizeof text - 1);
    if (strstr(text, "trap")) return g_state.x = 0;
    if (strstr(text, "bad")) return (g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"ok\":false,\"diagnostic\":{\"code\":\"edit.bad\"}}")) + 1;
    if (!strstr(text, "blank")) render(4, 5, 6, w, h, 1);
    if (strstr(text, "\"viewport\":")) return held(text);
    const char *eye = strstr(text, "\"eye_x\":"), *look = strstr(text, "\"look\":");
    g_len = (uint64_t)snprintf(g_out, sizeof g_out, "{\"ok\":true,\"reply\":\"[%d,%d,%d,%d]\"}", eye ? atoi(eye + 8) : -1, (int)w, (int)h, look ? atoi(look + 7) : -1);
    return g_len + 1;
}
#endif

#ifdef INSPECT
static char g_json[4096];
static size_t g_at;
#define PUT(...) (g_at += (size_t)snprintf(g_json + g_at, sizeof g_json - g_at, __VA_ARGS__))
static uint64_t say_json(void) {
    size_t n = (size_t)snprintf(g_out, sizeof g_out, "{\"ok\":true,\"reply\":\"");
    for (size_t i = 0; i < g_at && n < sizeof g_out - 8; i++) { if (g_json[i] == '"') g_out[n++] = '\\'; g_out[n++] = g_json[i]; }
    memcpy(g_out + n, "\"}", 3);
    return (g_len = n + 2) + 1;
}
static void put_ball(void) {
    float x = (float)(g_state.ticks % 10) * 0.05f;
    PUT("{\"id\":\"ball\",\"label\":\"Ball\",\"summary\":\"it moves\",\"actor\":7,\"state_path\":\"x\",\"anchor\":{\"x\":%g,\"y\":0,\"z\":0},\"bounds\":{\"Sphere\":{\"center\":{\"x\":%g,\"y\":0,\"z\":0},\"radius\":0.8}}}", x, x);
}
static void put_box(void) { PUT("{\"id\":\"box\",\"label\":\"Box\",\"anchor\":{\"x\":-1,\"y\":-2,\"z\":-3},\"bounds\":{\"Aabb\":{\"box\":{\"min\":{\"x\":-1.5,\"y\":-2.5,\"z\":-3.5},\"max\":{\"x\":-0.5,\"y\":-1.5,\"z\":-2.5}}}}}"); }
static void put_coin(void) { PUT("{\"id\":\"coin\",\"label\":\"Coin\",\"anchor\":{\"x\":20,\"y\":20,\"z\":0},\"bounds\":{\"Rect2D\":{\"rect\":{\"x\":10,\"y\":10,\"w\":20,\"h\":20}}}}"); }
EXPORT uint64_t sausage_game_inspect(uint64_t inst, const uint8_t *body, size_t len) {
    char text[2048] = "", op[16], who[32];
    (void)inst;
    memcpy(text, body, len < sizeof text - 1 ? len : sizeof text - 1);
    field(text, "\"op\":\"", op, sizeof op), field(text, "\"selected\":\"", who, sizeof who);
    const int is_draw = !strcmp(op, "draw"), is_track = !strcmp(op, "track");
    if (*g_breaks && !strcmp(op, g_breaks)) return g_state.x = 0;
    g_asked[is_draw ? 2 : is_track]++;
    const char *cache = strstr(text, "\"cache_id\":");
    const uint64_t cache_id = cache ? strtoull(cache + 11, NULL, 10) : 0;
    if (is_draw) {
        g_matched = cache_id == g_cached;
        const char *x = strstr(text, "\"eye_x\":"), *z = strstr(text, "\"zoom\":");
        snprintf(g_last, sizeof g_last, "draw eye %.2f zoom %.2f%s", x ? atof(x + 8) : 0, z ? atof(z + 7) : 0, strstr(text, "\"highlight\":null") ? "" : " lit");
        if (!g_blank) render(x ? (float)atof(x + 8) : 0, 50, 50, 100, 100, 2);
        g_at = 0, PUT("{\"matched\":%s,\"lines\":2}", g_matched ? "true" : "false");
        return say_json();
    }
    if (is_track || strstr(text, "\"publish\":true")) g_cached = cache_id;
    const int kind = g_state.ticks >= g_menu_after ? 0 : g_kind;
    snprintf(g_last, sizeof g_last, "%s %s %llu", op, who, (unsigned long long)g_state.ticks);
    g_at = 0;
    PUT("{\"kind\":\"%s\",\"banner\":\"yard\",", kind == 0 ? "Locked" : kind == 2 ? "TwoD" : "ThreeD");
    if (kind == 2) PUT("\"panes\":[{\"rect\":{\"x\":100,\"y\":50,\"w\":400,\"h\":200},\"kind\":\"TwoD\",\"world_to_px\":{\"a\":2,\"b\":0,\"c\":0,\"d\":2,\"tx\":100,\"ty\":50}}],");
    if (kind >= 3) PUT("\"lines\":[{\"a\":{\"x\":0,\"y\":0,\"z\":0},\"b\":{\"x\":1,\"y\":0,\"z\":0}}],");
    const int even = g_state.ticks % 2 == 0;
    if (is_track) {
        PUT("\"subject\":");
        if (kind >= 3 && !strcmp(who, "ball")) put_ball();
        else if (kind >= 3 && even && !strcmp(who, "box")) put_box();
        else if (kind == 2 && !strcmp(who, "coin")) put_coin();
        else PUT("null");
    } else {
        PUT("\"subjects\":[");
        if (kind >= 3) {
            put_ball();
            if (even) PUT(","), put_box();
            PUT(",{\"id\":\"post\",\"label\":\"Post\",\"anchor\":{\"x\":20,\"y\":0,\"z\":0},\"bounds\":{\"Sphere\":{\"center\":{\"x\":20,\"y\":0,\"z\":0},\"radius\":0.8}}}");
        } else if (kind == 2) put_coin();
        PUT("]");
    }
    PUT("}");
    return say_json();
}
#endif

EXPORT int32_t blood_last_trap_code(void) { return 7; }
EXPORT const char *blood_last_trap_msg(void) { return "666 is too wide"; }
EXPORT int32_t blood_thread_enter(void) { return 0; }
EXPORT void blood_thread_leave(void) {}
