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
// What waits for the next polls when one frame cannot hold it.
#define MAX_WAITING_KEYS 64
#define MAX_WAITING_TEXT 1024
#define MAX_WAITING_FILES 32

enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4, MOD_GUI = 8 };
// Fixed until input maps exist.
static const struct {
    SDL_Scancode key;
    uint32_t button, ui;
} KEYS[] = {
    { SDL_SCANCODE_SPACE, BTN_SOUTH, UI_CONFIRM },
    { SDL_SCANCODE_E, BTN_EAST, 0 },
    { SDL_SCANCODE_F, BTN_WEST, 0 },
    { SDL_SCANCODE_R, BTN_NORTH, 0 },
    { SDL_SCANCODE_LSHIFT, BTN_R2, 0 },
    { SDL_SCANCODE_RSHIFT, BTN_R2, 0 },
    { SDL_SCANCODE_RETURN, 0, UI_CONFIRM },
    { SDL_SCANCODE_BACKSPACE, 0, UI_CANCEL },
    { SDL_SCANCODE_ESCAPE, BTN_START, UI_PAUSE },
    { SDL_SCANCODE_TAB, BTN_SELECT, UI_PAUSE },
};

typedef struct SgSdl {
    SDL_Window *window; // NULL when headless
    SgGpu *gpu;
    SgWin win;
    uint32_t function_keys; // pressed since last asked for, F1 lowest
    SgPads pads;

    // From events and not SDL_GetKeyboardState, so that `muted` can tell a key that is still down from one pressed anew.
    bool held[SDL_SCANCODE_COUNT];
    bool muted[SDL_SCANCODE_COUNT]; // typed with; plays again once it was up
    uint32_t clicked;               // buttons that went down since the last poll, also if they are up again
    float scroll_x, scroll_y;
    float moved_x, moved_y;         // while the cursor is locked, since last asked for
    float turned_x, turned_y;       // the same, since the last poll
    SgKeyEvent keys[MAX_WAITING_KEYS];
    uint32_t key_count;
    uint8_t text[MAX_WAITING_TEXT];
    uint32_t text_len;
    uint32_t dropped;

    bool text_input;
    SDL_Rect text_area;
    char *files[MAX_WAITING_FILES];
    uint32_t file_count, new_files;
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
        sizeof(SgGpuCaps), sizeof(SgPipelineState),
    };
    for (size_t i = 0; i < out_count && i < SDL_arraysize(sizes); ++i) out[i] = sizes[i];
}

uint64_t sausage_sdl_create(const uint8_t *title, size_t title_len, uint32_t width, uint32_t height, uint32_t headless) {
    if (headless) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    else SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    // The close button asks (SDL_EVENT_WINDOW_CLOSE_REQUESTED), and the game may say no. SDL_EVENT_QUIT is left for Ctrl+C.
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    if (!SDL_InitSubSystem(SUBSYSTEMS)) return sg_fail("gpu.no_display", "%s", SDL_GetError());

    SgSdl *s = calloc(1, sizeof(SgSdl));
    uint64_t ctx = (uint64_t)(uintptr_t)s;
    if (!headless) {
        char name[128];
        size_t n = SDL_min(title_len, sizeof(name) - 1);
        memcpy(name, title, n);
        name[n] = '\0';
        s->window = SDL_CreateWindow(name, (int)width, (int)height, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!s->window) {
            sg_fail("gpu.no_window", "%s", SDL_GetError());
            sausage_sdl_destroy(ctx);
            return 0;
        }
        int w = 0, h = 0;
        if (SDL_GetWindowSizeInPixels(s->window, &w, &h) && w > 0 && h > 0) {
            width = (uint32_t)w;
            height = (uint32_t)h;
        }
    }
    s->gpu = sg_gpu_create(s->window, width, height);
    if (!s->gpu) {
        sausage_sdl_destroy(ctx);
        return 0;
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
    free(s);
    SDL_QuitSubSystem(SUBSYSTEMS);
}

// --- input ---

static void read_keyboard(const SgSdl *s, SgSeatInput *in) {
    bool keys[SDL_SCANCODE_COUNT];
    for (int i = 0; i < SDL_SCANCODE_COUNT; ++i) keys[i] = s->held[i] && !s->muted[i];
    bool up = keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP], down = keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN];
    bool left = keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT], right = keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT];
    in->move_x = (float)right - (float)left;
    in->move_y = (float)down - (float)up;
    in->ui_buttons |= (up ? UI_UP : 0) | (down ? UI_DOWN : 0) | (left ? UI_LEFT : 0) | (right ? UI_RIGHT : 0);
    for (size_t i = 0; i < SDL_arraysize(KEYS); ++i) {
        if (!keys[KEYS[i].key]) continue;
        in->buttons |= KEYS[i].button;
        in->ui_buttons |= KEYS[i].ui;
    }
}

// How many of the first `room` bytes are whole characters.
static size_t whole_chars(const uint8_t *text, size_t len, size_t room) {
    if (len <= room) return len;
    while (room > 0 && (text[room] & 0xC0) == 0x80) --room;
    return room;
}

static void take_key(SgSdl *s, SgKeyEvent key) {
    if (key.scancode < SDL_SCANCODE_COUNT) {
        s->held[key.scancode] = key.pressed;
        if (!key.pressed) s->muted[key.scancode] = false;
    }
    if (s->key_count < MAX_WAITING_KEYS) s->keys[s->key_count++] = key;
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

// Hands out what waits, as much as a frame can hold.
static void read_events(SgSdl *s, SgInputFrame *out) {
    out->key_count = SDL_min(s->key_count, SG_KEYS);
    memcpy(out->keys, s->keys, out->key_count * sizeof(SgKeyEvent));
    s->key_count -= out->key_count;
    memmove(s->keys, s->keys + out->key_count, s->key_count * sizeof(SgKeyEvent));

    out->text_len = (uint32_t)whole_chars(s->text, s->text_len, SG_TEXT);
    memcpy(out->text, s->text, out->text_len);
    s->text_len -= out->text_len;
    memmove(s->text, s->text + out->text_len, s->text_len);

    out->dropped = s->dropped;
    s->dropped = 0;
}

void sausage_sdl_poll_input(uint64_t ctx, SgInputFrame *out, size_t out_len) {
    if (out_len == 0) return;
    memset(out, 0, sizeof(*out));
    SgSdl *s = sdl_of(ctx);

    // Explicitly: SDL_PollEvent skips it while older events wait, which would report the devices a frame late.
    SDL_PumpEvents();
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT: out->quit = 1; break;
        case SDL_EVENT_KEY_DOWN:
            if (!ev.key.repeat && ev.key.scancode >= SDL_SCANCODE_F1 && ev.key.scancode <= SDL_SCANCODE_F12)
                s->function_keys |= 1u << (ev.key.scancode - SDL_SCANCODE_F1);
            // fall through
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
    read_events(s, out);

    SgGpuStats stats = sg_gpu_stats(s->gpu);
    out->view_w = stats.width;
    out->view_h = stats.height;
    for (int i = 0; i < SG_SEATS; ++i) {
        SgSeatInput *in = &out->seats[i];
        const SgPad *pad = sg_pad_with_id(&s->pads, s->pads.seats[i]);
        in->active = i == 0 || pad;
        in->mouse_x = in->mouse_y = -1000.0f;
        // The first seat also has the keyboard and mouse.
        if (i == 0) {
            // A key that types does not play too.
            if (!s->text_input) read_keyboard(s, in);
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
        if (pad && i == 0) {
            // What it was last played with is what haptics.c shakes, or not.
            SgSeatInput held = { 0 };
            sg_pad_read(pad->gamepad, &held);
            if (sg_pad_used(&held)) s->pads.pad_plays = true;
            else if (sg_pad_used(in) || in->mouse_buttons) s->pads.pad_plays = false;
        }
        if (pad) sg_pad_read(pad->gamepad, in);
        sg_clamp_to_unit(&in->move_x, &in->move_y);
        sg_clamp_to_unit(&in->look_x, &in->look_y);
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
}

static char *copied(const uint8_t *text, size_t len) {
    char *out = SDL_malloc(len + 1);
    if (!out) return NULL;
    if (len) memcpy(out, text, len);
    out[len] = '\0';
    return out;
}

uint32_t sausage_sdl_clipboard_get(uint64_t ctx, uint8_t *out, size_t out_len) {
    (void)ctx;
    char *text = SDL_GetClipboardText(); // never NULL, and empty when there is none
    if (!text) return 0;
    size_t len = strlen(text), n = whole_chars((const uint8_t *)text, len, out_len);
    if (n) memcpy(out, text, n);
    SDL_free(text);
    return (uint32_t)SDL_min(len, UINT32_MAX);
}

uint32_t sausage_sdl_clipboard_set(uint64_t ctx, const uint8_t *text, size_t len) {
    (void)ctx;
    char *copy = copied(text, len);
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

static SgGpu *gpu_of(uint64_t ctx) { return sdl_of(ctx)->gpu; }

void sausage_sdl_gpu_caps(uint64_t ctx, SgGpuCaps *out, size_t count) {
    if (count) *out = sg_gpu_caps(gpu_of(ctx));
}

uint32_t sausage_sdl_gpu_buffer(uint64_t ctx, const SgBufferDesc *desc, size_t desc_count, const uint8_t *data, size_t len) {
    return desc_count ? sg_gpu_buffer(gpu_of(ctx), desc, data, len) : 0;
}

uint32_t sausage_sdl_gpu_texture(uint64_t ctx, const SgTextureDesc *desc, size_t desc_count, const uint8_t *data, size_t len) {
    return desc_count ? sg_gpu_texture(gpu_of(ctx), desc, data, len) : 0;
}

uint32_t sausage_sdl_gpu_texture_from_png(uint64_t ctx, const uint8_t *png, size_t len, uint32_t srgb, uint32_t mipmaps) {
    return sg_gpu_texture_from_png(gpu_of(ctx), png, len, srgb != 0, mipmaps != 0);
}

uint32_t sausage_sdl_gpu_sampler(uint64_t ctx, const SgSamplerDesc *desc, size_t desc_count) {
    return desc_count ? sg_gpu_sampler(gpu_of(ctx), desc) : 0;
}

uint32_t sausage_sdl_gpu_shader(uint64_t ctx, const SgShaderDesc *desc, size_t desc_count, const uint8_t *code, size_t len) {
    return desc_count ? sg_gpu_shader(gpu_of(ctx), desc, code, len) : 0;
}

uint32_t sausage_sdl_gpu_pipeline(uint64_t ctx, const SgPipelineDesc *desc, size_t desc_count, const SgVertexAttr *attrs, size_t attr_count) {
    return desc_count ? sg_gpu_pipeline(gpu_of(ctx), desc, attrs, attr_count) : 0;
}

void sausage_sdl_gpu_pipeline_state(uint64_t ctx, uint32_t id, uint32_t wait, SgPipelineState *out, size_t out_len) {
    if (out_len) *out = sg_gpu_pipeline_state(gpu_of(ctx), id, wait != 0);
}

void sausage_sdl_gpu_hold_pipelines(uint64_t ctx, uint32_t on) { sg_gpu_hold_pipelines(gpu_of(ctx), on != 0); }

void sausage_sdl_gpu_release(uint64_t ctx, uint32_t kind, uint32_t id) { sg_gpu_release(gpu_of(ctx), kind, id); }
uint32_t sausage_sdl_gpu_copy_texture(uint64_t ctx, uint32_t from, uint32_t mipmaps) { return sg_gpu_copy_texture(gpu_of(ctx), from, mipmaps != 0); }
uint32_t sausage_sdl_gpu_replace_texture(uint64_t ctx, uint32_t id, uint32_t with) { return sg_gpu_replace_texture(gpu_of(ctx), id, with); }

void sausage_sdl_gpu_begin_screen(uint64_t ctx, SgScreenSize *out, size_t out_len) {
    if (out_len) *out = sg_gpu_begin_screen(gpu_of(ctx));
}

uint32_t sausage_sdl_gpu_submit(
    uint64_t ctx,
    const SgPassDesc *passes, size_t pass_count,
    const SgDrawCall *draws, size_t draw_count,
    const SgTextureBind *binds, size_t bind_count,
    const SgBufferWrite *writes, size_t write_count,
    const uint32_t *data, size_t data_count) {
    const SgFrame f = { passes, pass_count, draws, draw_count, binds, bind_count, writes, write_count, data, data_count };
    return sg_gpu_submit(gpu_of(ctx), &f);
}

uint64_t sausage_sdl_gpu_read(uint64_t ctx, uint32_t texture, uint8_t *out, size_t len) { return sg_gpu_read(gpu_of(ctx), texture, out, len); }

void sausage_sdl_gpu_stats(uint64_t ctx, SgGpuStats *out, size_t out_len) {
    if (out_len) *out = sg_gpu_stats(gpu_of(ctx));
}

void sausage_sdl_delay_ms(uint32_t ms) { SDL_Delay(ms); }
uint64_t sausage_sdl_ticks_ns(void) { return SDL_GetTicksNS(); }
