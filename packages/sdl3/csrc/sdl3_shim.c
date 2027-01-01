#include "sdl3_shim.h"
#include "loader.h"
#include "pads.h"
#include "storage.h"
#include "window.h"

#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SUBSYSTEMS (SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)
// `headless` of a session that opens no GPU device.
#define NO_GPU 2
#define WINDOW_ONLY 4
#ifdef __APPLE__
#include <objc/message.h>
#include <objc/runtime.h>
#endif
// And of one with the window that SDL_VIDEO_DRIVER=offscreen gives, for tests.
#define UNSEEN_WINDOW 3
// What waits for the next polls when one frame cannot hold it.
#define MAX_WAITING_KEYS 64
#define MAX_WAITING_TEXT 1024
// What one paste may put in a box: a name or an address needs far less. More is cut at a character, and told.
#define MAX_PASTE 256
#define MAX_WAITING_FILES 32

enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4, MOD_GUI = 8 };
// platform.STICK_*, and platform.DeviceFamily.KeyboardMouse.
enum { STICK_MOVE_LEFT = 1, STICK_MOVE_RIGHT = 2, STICK_MOVE_UP = 4, STICK_MOVE_DOWN = 8, STICK_LOOK_LEFT = 16, STICK_LOOK_RIGHT = 32, STICK_LOOK_UP = 64, STICK_LOOK_DOWN = 128 };
enum { FAMILY_KEYBOARD_MOUSE = 1 };
_Static_assert(SG_SCANCODES == SDL_SCANCODE_COUNT, "platform.SCANCODE_COUNT");

typedef struct SgSdl {
    SDL_Window *window; // NULL when headless
    SgGpu *gpu;
    SgWin win;
    uint32_t function_keys; // pressed since last asked for, F1 lowest
    SgPads pads;
    // Bound by the game, platform.DEFAULT_KEYS unless it did. sdl3.Session.open binds those.
    SgKeyBinding bindings[SG_KEY_BINDINGS];
    uint32_t binding_count;
    SgSeatInput unclicked; // the first seat of the last poll as it would be with no mouse button down
    SgSeatInput keys_seat; // the first seat of the last poll with the keyboard and mouse alone, whether pads are seated or not

    // From events and not SDL_GetKeyboardState, so that `muted` can tell a key that is still down from one pressed anew.
    bool held[SDL_SCANCODE_COUNT];
    bool muted[SDL_SCANCODE_COUNT]; // typed with; plays again once it was up
    uint32_t clicked;               // buttons that went down since the last poll, also if they are up again
    float scroll_x, scroll_y;
    float moved_x, moved_y;         // while the cursor is locked, since last asked for
    float turned_x, turned_y;       // the same, since the last poll
    SgKeyEvent keys[MAX_WAITING_KEYS];
    uint32_t key_marks[MAX_WAITING_KEYS]; // how much of `text` came before each key
    uint32_t key_count;
    uint8_t text[MAX_WAITING_TEXT];
    uint32_t text_len;
    uint32_t dropped;

    bool text_input;
    SDL_Rect text_area;
    char *files[MAX_WAITING_FILES];
    uint32_t file_count, new_files;
    char *clipboard; // of a headless session; one with a window has the desktop's
} SgSdl;

static SgSdl *sdl_of(uint64_t ctx) { return (SgSdl *)(uintptr_t)ctx; }
SgWin *sg_win_of(uint64_t ctx) { return &sdl_of(ctx)->win; }
SgPads *sg_pads_of(uint64_t ctx) { return &sdl_of(ctx)->pads; }

static char g_error[512], g_printed[512];

uint32_t sg_fail(const char *code, const char *fmt, ...) {
    int n = snprintf(g_error, sizeof(g_error), "%s\n", code);
    va_list args;
    va_start(args, fmt);
    vsnprintf(g_error + n, sizeof(g_error) - (size_t)n, fmt, args);
    va_end(args);
    // A broken frame fails the same way every frame; once is enough on a terminal.
    if (strcmp(g_error, g_printed) != 0) {
        memcpy(g_printed, g_error, sizeof(g_printed));
        fprintf(stderr, "sausage: %s: %s\n", code, g_error + n);
    }
    return 0;
}

uint64_t sausage_sdl_error(uint8_t *out, size_t out_len) {
    size_t n = SDL_min(strlen(g_error), out_len);
    if (n) memcpy(out, g_error, n);
    g_error[0] = '\0';
    return n;
}

void sausage_sdl_layout(uint32_t *out, size_t out_count) {
    const uint32_t sizes[] = {
        sizeof(SgInputFrame), sizeof(SgTextureDesc), sizeof(SgBufferDesc), sizeof(SgSamplerDesc), sizeof(SgShaderDesc),
        sizeof(SgVertexAttr), sizeof(SgPipelineDesc), sizeof(SgBufferWrite), sizeof(SgTextureBind), sizeof(SgPassDesc),
        sizeof(SgDrawCall), sizeof(SgScreenSize), sizeof(SgGpuStats), sizeof(SgWindowStats),
        sizeof(SgDisplay), sizeof(SgWindowState), sizeof(SgWindowEvent), sizeof(SgCursorMode),
        sizeof(SgRawPad), sizeof(SgRumble), sizeof(SgHapticsStats), sizeof(SgSaveStats), sizeof(SgLoaded), sizeof(SgLoaderStats),
        sizeof(SgGpuCaps), sizeof(SgPipelineState), sizeof(SgKeyBinding), sizeof(SgHost),
    };
    for (size_t i = 0; i < out_count && i < SDL_arraysize(sizes); ++i) out[i] = sizes[i];
}

// Whether a headless session starts the platform's own video driver rather than `offscreen`. Only on macOS where Metal may be
// chosen: SDL's Metal asks the video driver for a Metal view (METAL_PrepareDriver), and `offscreen` has none. No window is
// made all the same, and the app stays in the background (ADR 0069).
static bool own_video_when_headless(uint32_t shaders) {
#ifdef __APPLE__
    return shaders == 0 || (shaders & (1u << SG_SHADER_MSL)) != 0;
#else
    (void)shaders;
    return false;
#endif
}

uint64_t sausage_sdl_create(const uint8_t *title, size_t title_len, uint32_t width, uint32_t height, uint32_t headless, uint32_t shaders, uint32_t resizable) {
    const bool window_only = headless == WINDOW_ONLY;
    if (window_only) headless = 0;
    const bool unseen = headless == UNSEEN_WINDOW, own_video = headless && !unseen && own_video_when_headless(shaders);
    if (headless && !own_video) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    else SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    if (own_video) SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
    // The close button asks (SDL_EVENT_WINDOW_CLOSE_REQUESTED), and the game may say no. SDL_EVENT_QUIT is left for Ctrl+C.
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    bool up = SDL_InitSubSystem(SUBSYSTEMS);
    // Where there is no desktop to start it on, as over ssh, `offscreen` is still there, for Vulkan.
    if (!up && own_video) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
        up = SDL_InitSubSystem(SUBSYSTEMS);
    }
    if (!up) return sg_fail("gpu.no_display", "%s", SDL_GetError());

    SgSdl *s = calloc(1, sizeof(SgSdl));
    uint64_t ctx = (uint64_t)(uintptr_t)s;
    // Before the first poll, as after one with nothing pressed.
    s->keys_seat = (SgSeatInput){ .active = 1, .mouse_x = -1000.0f, .mouse_y = -1000.0f, .family = FAMILY_KEYBOARD_MOUSE };
    if (!headless || unseen) {
        char name[128];
        size_t n = SDL_min(title_len, sizeof(name) - 1);
        memcpy(name, title, n);
        name[n] = '\0';
        s->window = SDL_CreateWindow(name, (int)width, (int)height, (resizable ? SDL_WINDOW_RESIZABLE : 0) | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!s->window) {
            const char *video = SDL_GetCurrentVideoDriver();
            // On a Mac SDL wants OpenGL for any window, and `offscreen` has none there.
            if (video && SDL_strcmp(video, "offscreen") == 0) sg_fail("gpu.unseen_window", "SDL's 'offscreen' video driver cannot make a window here: %s", SDL_GetError());
            else sg_fail("gpu.no_window", "%s", SDL_GetError());
            sausage_sdl_destroy(ctx);
            return 0;
        }
        int w = 0, h = 0;
        if (SDL_GetWindowSizeInPixels(s->window, &w, &h) && w > 0 && h > 0) {
            width = (uint32_t)w;
            height = (uint32_t)h;
        }
    }
    // Without a GPU everything else is there: the pads, the keys and what the window is asked.
    if (!window_only && headless != NO_GPU) {
        s->gpu = sg_gpu_create(s->window, width, height, shaders);
        if (!s->gpu) {
            sausage_sdl_destroy(ctx);
            return 0;
        }
    }
    sg_win_open(&s->win, s->window, s->gpu, width, height);
    s->pads.real = s->window != NULL;
    sg_pads_sync(&s->pads);
    return ctx;
}

void sausage_sdl_destroy(uint64_t ctx) {
    SgSdl *s = sdl_of(ctx);
    if (!s) return;
    sg_pads_close(&s->pads);
    for (uint32_t slot = 1; slot <= SG_MAX_VIRTUAL_PADS; ++slot) sausage_sdl_pad_detach(ctx, slot);
    sg_win_close(&s->win);
    sg_gpu_destroy(s->gpu);
    if (s->window) SDL_DestroyWindow(s->window);
    for (uint32_t i = 0; i < s->file_count; ++i) SDL_free(s->files[i]);
    SDL_free(s->clipboard);
    free(s);
    SDL_QuitSubSystem(SUBSYSTEMS);
}

// What is on the clipboard, for the caller to free. NULL or empty when there is nothing. A headless session has its own: on a Mac
// it may run on the desktop's video driver, and must not touch what the player copied.
static char *clipboard_text(const SgSdl *s) {
    if (s->window) return SDL_HasClipboardText() ? SDL_GetClipboardText() : NULL;
    return s->clipboard ? SDL_strdup(s->clipboard) : NULL;
}

// --- input ---

static float way(uint32_t sticks, uint32_t bit) { return (sticks & bit) ? 1.0f : 0.0f; }

// The bindings of what is held: keys only while nobody types, mouse buttons always. As platform.press_keys does it.
static void read_bindings(const SgSdl *s, SgSeatInput *in) {
    uint32_t sticks = 0;
    for (uint32_t i = 0; i < s->binding_count; ++i) {
        const SgKeyBinding *b = &s->bindings[i];
        const bool down = b->scancode ? !s->text_input && s->held[b->scancode] && !s->muted[b->scancode] : (in->mouse_buttons & b->mouse) != 0;
        if (!down) continue;
        in->buttons |= b->buttons;
        in->ui_buttons |= b->ui_buttons;
        sticks |= b->sticks;
    }
    in->move_x = way(sticks, STICK_MOVE_RIGHT) - way(sticks, STICK_MOVE_LEFT);
    in->move_y = way(sticks, STICK_MOVE_DOWN) - way(sticks, STICK_MOVE_UP);
    in->look_x = way(sticks, STICK_LOOK_RIGHT) - way(sticks, STICK_LOOK_LEFT);
    in->look_y = way(sticks, STICK_LOOK_DOWN) - way(sticks, STICK_LOOK_UP);
}

uint32_t sausage_sdl_bind_keys(uint64_t ctx, const SgKeyBinding *bindings, size_t count) {
    SgSdl *s = sdl_of(ctx);
    if (!s || count > SG_KEY_BINDINGS) return 0;
    for (size_t i = 0; i < count; ++i) {
        const SgKeyBinding *b = &bindings[i];
        // What is indexed by it, at least; the rest is up to platform.check_key_bindings.
        if (!b->scancode == !b->mouse || b->scancode >= SDL_SCANCODE_COUNT || (b->mouse & (b->mouse - 1)) || b->mouse > SDL_BUTTON_X2MASK) return 0;
    }
    if (count) memcpy(s->bindings, bindings, count * sizeof(SgKeyBinding));
    s->binding_count = (uint32_t)count;
    return 1;
}

uint32_t sausage_sdl_key_bindings(uint64_t ctx, SgKeyBinding *out, size_t out_len) {
    const SgSdl *s = sdl_of(ctx);
    if (!s) return 0;
    const size_t n = SDL_min(out_len, (size_t)s->binding_count);
    if (n) memcpy(out, s->bindings, n * sizeof(SgKeyBinding));
    return s->binding_count;
}

void sausage_sdl_unclicked_seat(uint64_t ctx, SgSeatInput *out, size_t out_len) {
    const SgSdl *s = sdl_of(ctx);
    if (s && out_len) *out = s->unclicked;
}

void sausage_sdl_keys_seat(uint64_t ctx, SgSeatInput *out, size_t out_len) {
    const SgSdl *s = sdl_of(ctx);
    if (s && out_len) *out = s->keys_seat;
}

uint32_t sausage_sdl_key_label(uint64_t ctx, uint32_t scancode, uint8_t *out, size_t out_len) {
    (void)ctx;
    if (scancode == 0 || scancode >= SDL_SCANCODE_COUNT) return 0;
    // Unshifted, as the key is printed: SDL names a letter by its capital.
    const SDL_Keycode key = SDL_GetKeyFromScancode((SDL_Scancode)scancode, SDL_KMOD_NONE, false);
    const char *name = key == SDLK_UNKNOWN ? "" : SDL_GetKeyName(key);
    const size_t len = name ? strlen(name) : 0;
    if (len) memcpy(out, name, SDL_min(len, out_len));
    return (uint32_t)len;
}

// How many of the first `room` bytes are whole characters.
static size_t whole_chars(const uint8_t *text, size_t len, size_t room) {
    if (len <= room) return len;
    while (room > 0 && (text[room] & 0xC0) == 0x80) --room;
    return room;
}

static void take_text(SgSdl *s, const uint8_t *text, size_t len);

// Ctrl+V, Command+V, Shift+Insert or a key for it, while somebody types.
static bool pastes(SgKeyEvent key) {
    const uint16_t m = key.mods & (MOD_SHIFT | MOD_CTRL | MOD_ALT | MOD_GUI);
    return key.pressed && (key.keycode == SDLK_PASTE || (key.keycode == SDLK_V && (m == MOD_CTRL || m == MOD_GUI)) || (key.keycode == SDLK_INSERT && m == MOD_SHIFT));
}

static void take_key(SgSdl *s, SgKeyEvent key) {
    // Alt+F4 is the desktop's, and closes the window: it is not also F4.
    if (key.pressed && !key.repeat && key.scancode >= SDL_SCANCODE_F1 && key.scancode <= SDL_SCANCODE_F12 && !(key.scancode == SDL_SCANCODE_F4 && key.mods & MOD_ALT))
        s->function_keys |= 1u << (key.scancode - SDL_SCANCODE_F1);
    // What is pasted comes as typed text, and so it is on a tape as that. The key comes too.
    if (s->text_input && pastes(key)) {
        char *clip = clipboard_text(s);
        if (clip) {
            const size_t len = strlen(clip), n = whole_chars((const uint8_t *)clip, len, MAX_PASTE);
            if (n < len) sg_fail("window.paste_cut", "a paste of %zu bytes was cut to its first %zu, at a whole character; at most %d bytes are pasted at once", len, n, MAX_PASTE);
            take_text(s, (const uint8_t *)clip, n);
        }
        SDL_free(clip);
    }
    if (key.scancode < SDL_SCANCODE_COUNT) {
        s->held[key.scancode] = key.pressed;
        if (!key.pressed) s->muted[key.scancode] = false;
    }
    if (s->key_count < MAX_WAITING_KEYS) { s->key_marks[s->key_count] = s->text_len; s->keys[s->key_count++] = key; }
    else ++s->dropped;
}

static void take_text(SgSdl *s, const uint8_t *text, size_t len) {
    if (!s->text_input) return;
    size_t n = whole_chars(text, len, MAX_WAITING_TEXT - s->text_len);
    if (n) memcpy(s->text + s->text_len, text, n);
    s->text_len += (uint32_t)n;
    s->dropped += (uint32_t)(len - n);
}

// In pixels, as the place of the mouse. A cursor that is free has a place, and this would only pile up.
static void take_motion(SgSdl *s, float x, float y) {
    if (s->win.effective.kind != SG_CURSOR_LOCKED) return;
    const float density = s->window ? SDL_GetWindowPixelDensity(s->window) : 1.0f;
    // Not for a NaN.
    if (SDL_fabsf(x) < 1e6f) { s->moved_x += x * density; s->turned_x += x * density; }
    if (SDL_fabsf(y) < 1e6f) { s->moved_y += y * density; s->turned_y += y * density; }
}

static void take_dropped_file(SgSdl *s, const char *path) {
    if (!path || !*path) return;
    char *copy = s->file_count < MAX_WAITING_FILES ? SDL_strdup(path) : NULL;
    if (!copy) {
        sg_fail("window.too_many_files", "%s was dropped on the window, but %d files are waiting already", path, MAX_WAITING_FILES);
        return;
    }
    s->files[s->file_count++] = copy;
    ++s->new_files;
}

static uint16_t mods_of(SDL_Keymod mod) {
    return (uint16_t)((mod & SDL_KMOD_SHIFT ? MOD_SHIFT : 0) | (mod & SDL_KMOD_CTRL ? MOD_CTRL : 0) | (mod & SDL_KMOD_ALT ? MOD_ALT : 0) | (mod & SDL_KMOD_GUI ? MOD_GUI : 0));
}

// Hands out what waits, as much as a frame can hold beside the keys and the text that wait for the same tick already.
static void read_events(SgSdl *s, uint32_t keys_before, uint32_t text_before, SgInputFrame *out) {
    const uint32_t key_room = SG_KEYS - SDL_min(keys_before, SG_KEYS), text_room = SG_TEXT - SDL_min(text_before, SG_TEXT);
    // One queue: each key knows how much text came before it. A frame takes them in that order, as far as it has room, and a
    // key whose letters before it do not all fit waits with them, as do the keys after it.
    uint32_t text = 0, keys = 0, at[SG_KEYS], k = 0;
    for (; k < s->key_count; ++k) {
        const uint32_t mark = SDL_min(s->key_marks[k], s->text_len);
        if (mark > text) {
            text += (uint32_t)whole_chars(s->text + text, mark - text, text_room - text);
            if (text < mark) break;
        }
        if (keys == key_room) break;
        out->keys[keys] = s->keys[k];
        at[keys++] = text;
    }
    if (k == s->key_count) text += (uint32_t)whole_chars(s->text + text, s->text_len - text, text_room - text);
    for (uint32_t i = 0; i < keys; ++i) out->keys[i].text_after = (uint8_t)(text - at[i]);
    out->key_count = keys;
    out->text_len = text;
    memcpy(out->text, s->text, text);

    s->key_count -= keys;
    memmove(s->keys, s->keys + keys, s->key_count * sizeof(SgKeyEvent));
    memmove(s->key_marks, s->key_marks + keys, s->key_count * sizeof(uint32_t));
    for (uint32_t i = 0; i < s->key_count; ++i) s->key_marks[i] = s->key_marks[i] > text ? s->key_marks[i] - text : 0;
    s->text_len -= text;
    memmove(s->text, s->text + text, s->text_len);
    // What still waits holds back the confirm and cancel of pads: letters, and keys such as a Backspace.
    s->pads.hold_ends = s->text_input && (s->text_len > 0 || s->key_count > 0);

    out->dropped = s->dropped;
    s->dropped = 0;
}

void sausage_sdl_poll_input(uint64_t ctx, SgInputFrame *out, size_t out_len) { sausage_sdl_poll_input_after(ctx, 0, 0, out, out_len); }

void sausage_sdl_poll_input_after(uint64_t ctx, uint32_t keys, uint32_t text, SgInputFrame *out, size_t out_len) {
    if (out_len == 0) return;
    memset(out, 0, sizeof(*out));
    out->xr.head.rot[3] = 1.0f;
    for (int i = 0; i < 2; ++i) out->xr.hands[i].grip.rot[3] = out->xr.hands[i].aim.rot[3] = 1.0f;
    SgSdl *s = sdl_of(ctx);

    // Explicitly: SDL_PollEvent skips it while older events wait, which would report the devices a frame late.
    SDL_PumpEvents();
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT: out->quit = 1; break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            take_key(s, (SgKeyEvent){
                .keycode = ev.key.key, .scancode = (uint16_t)ev.key.scancode, .mods = mods_of(ev.key.mod), .pressed = ev.key.down, .repeat = ev.key.repeat,
            });
            break;
        case SDL_EVENT_TEXT_INPUT: take_text(s, (const uint8_t *)ev.text.text, strlen(ev.text.text)); break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (ev.button.button <= SDL_BUTTON_X2) s->clicked |= SDL_BUTTON_MASK(ev.button.button);
            sg_win_click(&s->win);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            // Also for "natural" scrolling, which the player chose: SDL has turned it round already.
            s->scroll_x += ev.wheel.x;
            s->scroll_y += ev.wheel.y;
            break;
        case SDL_EVENT_DROP_FILE: take_dropped_file(s, ev.drop.data); break;
        case SDL_EVENT_MOUSE_MOTION: take_motion(s, ev.motion.xrel, ev.motion.yrel); break;
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED: sg_pads_sync(&s->pads); break;
        default: sg_win_event(&s->win, &ev); break;
        }
    }
    if (sg_win_take_quit(&s->win)) out->quit = 1;
    read_events(s, keys, text, out);

    SgGpuStats stats = s->gpu ? sg_gpu_stats(s->gpu) : (SgGpuStats){ 0 };
    out->view_w = stats.width;
    out->view_h = stats.height;
    for (int i = 0; i < SG_SEATS; ++i) {
        SgSeatInput *in = &out->seats[i];
        const SgPad *pad = sg_pad_with_id(&s->pads, s->pads.seats[i]);
        in->active = i == 0 || pad;
        in->mouse_x = in->mouse_y = -1000.0f;
        // The first seat also has the keyboard and mouse.
        if (i == 0) {
            // SDL's masks are platform.MOUSE_*.
            if (s->window) {
                in->mouse_buttons = SDL_GetMouseState(&in->mouse_x, &in->mouse_y) & (SDL_BUTTON_LMASK | SDL_BUTTON_MMASK | SDL_BUTTON_RMASK | SDL_BUTTON_X1MASK | SDL_BUTTON_X2MASK);
                // From the units of the window to pixels, in which everything is drawn.
                const float density = SDL_GetWindowPixelDensity(s->window);
                in->mouse_x *= density;
                in->mouse_y *= density;
            }
            in->mouse_buttons |= s->clicked;
            in->mouse_down = (in->mouse_buttons & SDL_BUTTON_LMASK) != 0;
            // A key that types does not play too.
            read_bindings(s, in);
            s->unclicked = (SgSeatInput){ 0 };
            read_bindings(s, &s->unclicked);
            in->scroll_x = s->scroll_x;
            in->scroll_y = s->scroll_y;
            if (s->win.effective.kind == SG_CURSOR_LOCKED) {
                in->mouse_dx = s->turned_x;
                in->mouse_dy = s->turned_y;
            }
            s->turned_x = s->turned_y = 0.0f;
            s->clicked = 0;
            s->scroll_x = s->scroll_y = 0.0f;
        }
        if (i == 0) {
            s->keys_seat = *in;
            s->keys_seat.family = FAMILY_KEYBOARD_MOUSE;
            sg_clamp_to_unit(&s->keys_seat.move_x, &s->keys_seat.move_y);
            sg_clamp_to_unit(&s->keys_seat.look_x, &s->keys_seat.look_y);
        }
        if (pad && i == 0) {
            // What it was last played with is what haptics.c shakes, or not.
            SgSeatInput held = { 0 };
            sg_pad_read(pad->gamepad, &held);
            if (sg_pad_used(&held)) s->pads.pad_plays = true;
            else if (sg_pad_used(in) || in->mouse_buttons) s->pads.pad_plays = false;
        }
        if (pad) sg_pad_read(pad->gamepad, in);
        sg_hold_ends(&s->pads, &s->pads.seat_ends[i], &in->ui_buttons);
        in->family = pad ? pad->family : i == 0 ? FAMILY_KEYBOARD_MOUSE : 0;
        sg_clamp_to_unit(&in->move_x, &in->move_y);
        sg_clamp_to_unit(&in->look_x, &in->look_y);
        if (i == 0) {
            if (pad) sg_pad_read(pad->gamepad, &s->unclicked);
            sg_clamp_to_unit(&s->unclicked.move_x, &s->unclicked.move_y);
            sg_clamp_to_unit(&s->unclicked.look_x, &s->unclicked.look_y);
        }
    }
}

uint32_t sausage_sdl_take_function_keys(uint64_t ctx) {
    uint32_t keys = sdl_of(ctx)->function_keys;
    sdl_of(ctx)->function_keys = 0;
    return keys;
}

void sausage_sdl_mouse_delta(uint64_t ctx, float *out, size_t out_len) {
    SgSdl *s = sdl_of(ctx);
    if (out_len < 2) return;
    // What was left when the cursor was let go is old.
    const bool locked = s->win.effective.kind == SG_CURSOR_LOCKED;
    out[0] = locked ? s->moved_x : 0.0f;
    out[1] = locked ? s->moved_y : 0.0f;
    s->moved_x = s->moved_y = 0.0f;
}

// --- platform.Window ---

void sausage_sdl_text_input(uint64_t ctx, uint32_t on, const SgRect *area, size_t area_count) {
    SgSdl *s = sdl_of(ctx);
    if (s->window && on) {
        // From pixels to the units of the window. A NaN fails the comparison.
        const float density = SDL_max(SDL_GetWindowPixelDensity(s->window), 0.01f);
        SDL_Rect r = { 0 };
        if (area_count && area->w >= 0.0f && area->h >= 0.0f && SDL_fabsf(area->x) < 1e6f && SDL_fabsf(area->y) < 1e6f && area->w < 1e6f && area->h < 1e6f)
            r = (SDL_Rect){ (int)(area->x / density), (int)(area->y / density), (int)(area->w / density), (int)(area->h / density) };
        if (memcmp(&r, &s->text_area, sizeof(r)) != 0) {
            SDL_SetTextInputArea(s->window, r.w || r.h ? &r : NULL, 0);
            s->text_area = r;
        }
    }
    if (s->text_input == (on != 0)) return;
    s->text_input = on != 0;
    if (on) {
        if (s->window && !SDL_StartTextInput(s->window)) sg_fail("window.no_text_input", "%s", SDL_GetError());
        return;
    }
    if (s->window) SDL_StopTextInput(s->window);
    // The Enter that ends typing is still down. It must not press what is under the box.
    memcpy(s->muted, s->held, sizeof(s->muted));
    s->text_len = 0;
    memset(s->key_marks, 0, sizeof(s->key_marks));
    s->pads.hold_ends = false;
}

static char *copied(const uint8_t *text, size_t len) {
    char *out = SDL_malloc(len + 1);
    if (!out) return NULL;
    if (len) memcpy(out, text, len);
    out[len] = '\0';
    return out;
}

uint32_t sausage_sdl_clipboard_get(uint64_t ctx, uint8_t *out, size_t out_len) {
    char *text = clipboard_text(sdl_of(ctx));
    if (!text) return 0;
    size_t len = strlen(text), n = whole_chars((const uint8_t *)text, len, out_len);
    if (n) memcpy(out, text, n);
    SDL_free(text);
    return (uint32_t)SDL_min(len, UINT32_MAX);
}

uint32_t sausage_sdl_clipboard_set(uint64_t ctx, const uint8_t *text, size_t len) {
    SgSdl *s = sdl_of(ctx);
    char *copy = copied(text, len);
    if (copy && !s->window) {
        SDL_free(s->clipboard);
        s->clipboard = copy;
        return 1;
    }
    bool ok = copy && SDL_SetClipboardText(copy);
    SDL_free(copy);
    if (!ok) sg_fail("window.no_clipboard", "%s", SDL_GetError());
    return ok;
}

uint32_t sausage_sdl_open_url(uint64_t ctx, const uint8_t *url, size_t len) {
    // Tests and agents must not open pages on the machine they run on.
    if (!sdl_of(ctx)->window) return sg_fail("window.headless", "without a window, no page is opened: %.*s", (int)SDL_min(len, 300), (const char *)url);
    char *copy = copied(url, len);
    bool ok = copy && SDL_OpenURL(copy);
    SDL_free(copy);
    return ok ? 1 : sg_fail("window.no_browser", "%s", SDL_GetError());
}

void sausage_sdl_refuse(const uint8_t *code, size_t code_len, const uint8_t *why, size_t why_len) {
    char name[64];
    snprintf(name, sizeof(name), "%.*s", (int)SDL_min(code_len, sizeof(name) - 1), (const char *)code);
    sg_fail(name, "%.*s", (int)SDL_min(why_len, 400), (const char *)why);
}

uint32_t sausage_sdl_new_files(uint64_t ctx, uint32_t most) {
    SgSdl *s = sdl_of(ctx);
    uint32_t n = SDL_min(s->new_files, most);
    s->new_files -= n;
    return n;
}

uint32_t sausage_sdl_take_file(uint64_t ctx, uint8_t *out, size_t out_len) {
    SgSdl *s = sdl_of(ctx);
    if (s->file_count == 0) return 0;
    size_t len = strlen(s->files[0]);
    if (len > out_len) return (uint32_t)len;
    memcpy(out, s->files[0], len);
    SDL_free(s->files[0]);
    --s->file_count;
    memmove(s->files, s->files + 1, s->file_count * sizeof(char *));
    return (uint32_t)len;
}

void sausage_sdl_window_stats(uint64_t ctx, SgWindowStats *out, size_t out_len) {
    const SgSdl *s = sdl_of(ctx);
    if (out_len) *out = (SgWindowStats){ .text_input = s->text_input, .keys_waiting = s->key_count, .text_waiting = s->text_len, .files_waiting = s->file_count, .events_waiting = s->win.event_count };
}

void sausage_sdl_pretend_keys(uint64_t ctx, const SgKeyEvent *keys, size_t count) {
    for (size_t i = 0; i < count; ++i) take_key(sdl_of(ctx), keys[i]);
}

void sausage_sdl_pretend_text(uint64_t ctx, const uint8_t *text, size_t len) { take_text(sdl_of(ctx), text, len); }

void sausage_sdl_pretend_mouse(uint64_t ctx, uint32_t button, float scroll_x, float scroll_y) {
    SgSdl *s = sdl_of(ctx);
    s->clicked |= button;
    if (button) sg_win_click(&s->win);
    s->scroll_x += scroll_x;
    s->scroll_y += scroll_y;
}

void sausage_sdl_pretend_motion(uint64_t ctx, float x, float y) { take_motion(sdl_of(ctx), x, y); }

void sausage_sdl_pretend_file(uint64_t ctx, const uint8_t *path, size_t len) {
    char *copy = copied(path, len);
    take_dropped_file(sdl_of(ctx), copy);
    SDL_free(copy);
}

// --- platform.Gpu ---

// NULL for a session without a GPU, which says so.
static SgGpu *gpu_of(uint64_t ctx) {
    SgGpu *g = sdl_of(ctx)->gpu;
    if (!g) sg_fail("gpu.none", "this session was opened without a GPU");
    return g;
}

void sausage_sdl_gpu_caps(uint64_t ctx, SgGpuCaps *out, size_t count) {
    const SgGpu *g = sdl_of(ctx)->gpu;
    if (count) *out = g ? sg_gpu_caps(g) : (SgGpuCaps){ 0 };
}

uint64_t sausage_sdl_gpu_passed(uint64_t ctx, uint8_t *out, size_t out_len) {
    const SgGpu *g = sdl_of(ctx)->gpu;
    return g ? sg_gpu_passed(g, out, out_len) : 0;
}

uint32_t sausage_sdl_gpu_buffer(uint64_t ctx, const SgBufferDesc *desc, size_t desc_count, const uint8_t *data, size_t len) {
    SgGpu *g = gpu_of(ctx);
    return g && desc_count ? sg_gpu_buffer(g, desc, data, len) : 0;
}

uint32_t sausage_sdl_gpu_texture(uint64_t ctx, const SgTextureDesc *desc, size_t desc_count, const uint8_t *data, size_t len) {
    SgGpu *g = gpu_of(ctx);
    return g && desc_count ? sg_gpu_texture(g, desc, data, len) : 0;
}

uint32_t sausage_sdl_gpu_texture_from_png(uint64_t ctx, const uint8_t *png, size_t len, uint32_t srgb, uint32_t mipmaps) {
    SgGpu *g = gpu_of(ctx);
    return g ? sg_gpu_texture_from_png(g, png, len, srgb != 0, mipmaps != 0) : 0;
}

void sausage_sdl_gpu_prepare_png(uint64_t ctx, const uint8_t *png, size_t len) {
    SgGpu *g = gpu_of(ctx);
    if (g) sg_gpu_prepare_png(g, png, len);
}

uint32_t sausage_sdl_gpu_sampler(uint64_t ctx, const SgSamplerDesc *desc, size_t desc_count) {
    SgGpu *g = gpu_of(ctx);
    return g && desc_count ? sg_gpu_sampler(g, desc) : 0;
}

uint32_t sausage_sdl_gpu_shader(uint64_t ctx, const SgShaderDesc *desc, size_t desc_count, const uint8_t *code, size_t len) {
    SgGpu *g = gpu_of(ctx);
    return g && desc_count ? sg_gpu_shader(g, desc, code, len) : 0;
}

uint32_t sausage_sdl_gpu_pipeline(uint64_t ctx, const SgPipelineDesc *desc, size_t desc_count, const SgVertexAttr *attrs, size_t attr_count) {
    SgGpu *g = gpu_of(ctx);
    return g && desc_count ? sg_gpu_pipeline(g, desc, attrs, attr_count) : 0;
}

void sausage_sdl_gpu_pipeline_state(uint64_t ctx, uint32_t id, uint32_t wait, SgPipelineState *out, size_t out_len) {
    SgGpu *g = gpu_of(ctx);
    if (out_len) *out = g ? sg_gpu_pipeline_state(g, id, wait != 0) : (SgPipelineState){ 0 };
}

void sausage_sdl_gpu_hold_pipelines(uint64_t ctx, uint32_t on) {
    SgGpu *g = gpu_of(ctx);
    if (g) sg_gpu_hold_pipelines(g, on != 0);
}

uint32_t sausage_sdl_gpu_resize_headless(uint64_t ctx, uint32_t width, uint32_t height) {
    SgSdl *s = sdl_of(ctx);
    if (!s || !s->gpu) return 0;
    if (!sg_gpu_resize_headless(s->gpu, width, height)) return 0;
    s->win.pixel_w = width;
    s->win.pixel_h = height;
    return 1;
}

void sausage_sdl_gpu_release(uint64_t ctx, uint32_t kind, uint32_t id) {
    SgGpu *g = gpu_of(ctx);
    if (g) sg_gpu_release(g, kind, id);
}
uint32_t sausage_sdl_gpu_copy_texture(uint64_t ctx, uint32_t from, uint32_t mipmaps) {
    SgGpu *g = gpu_of(ctx);
    return g ? sg_gpu_copy_texture(g, from, mipmaps != 0) : 0;
}
uint32_t sausage_sdl_gpu_replace_texture(uint64_t ctx, uint32_t id, uint32_t with) {
    SgGpu *g = gpu_of(ctx);
    return g ? sg_gpu_replace_texture(g, id, with) : 0;
}

void sausage_sdl_gpu_begin_screen(uint64_t ctx, SgScreenSize *out, size_t out_len) {
    SgGpu *g = gpu_of(ctx);
    if (out_len) *out = g ? sg_gpu_begin_screen(g) : (SgScreenSize){ 0 };
}

uint32_t sausage_sdl_gpu_submit(
    uint64_t ctx,
    const SgPassDesc *passes, size_t pass_count,
    const SgDrawCall *draws, size_t draw_count,
    const SgTextureBind *binds, size_t bind_count,
    const SgBufferWrite *writes, size_t write_count,
    const uint32_t *data, size_t data_count) {
    const SgFrame f = { passes, pass_count, draws, draw_count, binds, bind_count, writes, write_count, data, data_count };
    SgGpu *g = gpu_of(ctx);
    return g ? sg_gpu_submit(g, &f) : 0;
}

uint32_t sausage_sdl_gpu_readback(uint64_t ctx, uint32_t op, uint32_t texture, uint64_t *w, size_t n, uint8_t *out, size_t len) {
    SgGpu *g = gpu_of(ctx);
    return g && n == 14 ? sg_gpu_readback(g, op, texture, w, out, len) : 7;
}
uint64_t sausage_sdl_gpu_read(uint64_t ctx, uint32_t texture, uint8_t *out, size_t len) {
    SgGpu *g = gpu_of(ctx);
    return g ? sg_gpu_read(g, texture, out, len) : 0;
}

uint32_t sausage_sdl_gpu_timings(uint64_t ctx, SgTiming *out, size_t cap, uint32_t every) {
    SgGpu *g = sdl_of(ctx)->gpu;
    return g ? sg_gpu_timings(g, out, cap, every) : 0;
}

void sausage_sdl_gpu_stats(uint64_t ctx, SgGpuStats *out, size_t out_len) {
    const SgGpu *g = sdl_of(ctx)->gpu;
    if (out_len) *out = g ? sg_gpu_stats(g) : (SgGpuStats){ 0 };
}

uint32_t sausage_sdl_preferred_locales(uint8_t *out, size_t out_len) {
    int count = 0;
    SDL_Locale **locales = SDL_GetPreferredLocales(&count); // one allocation, with the texts in it
    size_t len = 0;
    bool room = out != NULL;
    for (int i = 0; locales && i < count; ++i) {
        const SDL_Locale *l = locales[i];
        if (!l || !l->language || !l->language[0]) continue;
        bool country = l->country && l->country[0];
        const char *parts[] = { len ? "\n" : "", l->language, country ? "-" : "", country ? l->country : "" };
        size_t more = 0;
        for (int k = 0; k < 4; ++k) more += strlen(parts[k]);
        // After one that did not fit there are no others, or the order would be wrong.
        room = room && len + more <= out_len;
        for (int k = 0; k < 4; ++k) {
            size_t n = strlen(parts[k]);
            if (room && n) memcpy(out + len, parts[k], n);
            len += n;
        }
    }
    SDL_free(locales);
    return (uint32_t)SDL_min(len, UINT32_MAX);
}

void sausage_sdl_delay_ms(uint32_t ms) { SDL_Delay(ms); }
uint64_t sausage_sdl_ticks_ns(void) { return SDL_GetTicksNS(); }
// Four machine words: kind, display, window, instance or screen. Borrowed until SDL destroys the window.
uint32_t sausage_sdl_native_window(uint64_t ctx, uint64_t *out, size_t count) {
    SDL_Window *window = sdl_of(ctx)->window;
    if (!window || count < 4) return sg_fail("window.no_handle", "a native window is required");
    SDL_PropertiesID p = SDL_GetWindowProperties(window);
#define PROP(key) ((uint64_t)(uintptr_t)SDL_GetPointerProperty(p, key, NULL))
    memset(out, 0, 4 * sizeof(*out));
#if defined(_WIN32)
    out[0] = 1;
    out[2] = PROP(SDL_PROP_WINDOW_WIN32_HWND_POINTER);
    out[3] = PROP(SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER);
#elif defined(__APPLE__)
    void *ns = (void *)(uintptr_t)PROP(SDL_PROP_WINDOW_COCOA_WINDOW_POINTER);
    out[0] = 2;
    if (ns) out[2] = (uintptr_t)((void *(*)(void *, SEL))objc_msgSend)(ns, sel_registerName("contentView"));
#else
    if (PROP(SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER)) {
        out[0] = 3;
        out[1] = PROP(SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER);
        out[2] = PROP(SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER);
    } else {
        out[0] = 4;
        out[1] = PROP(SDL_PROP_WINDOW_X11_DISPLAY_POINTER);
        out[2] = SDL_GetNumberProperty(p, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        out[3] = SDL_GetNumberProperty(p, SDL_PROP_WINDOW_X11_SCREEN_NUMBER, 0);
    }
#endif
#undef PROP
    return out[2] && (out[0] < 3 || out[1]) ? 1 : sg_fail("window.no_handle", "unsupported SDL video driver");
}
