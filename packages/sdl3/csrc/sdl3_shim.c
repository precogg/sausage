#include "sdl3_shim.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SUBSYSTEMS (SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)
#define MAX_VIRTUAL_PADS 8

// platform.BTN_* and platform.UI_*
enum {
    BTN_SOUTH = 1, BTN_EAST = 2, BTN_WEST = 4, BTN_NORTH = 8,
    BTN_L1 = 16, BTN_R1 = 32, BTN_L2 = 64, BTN_R2 = 128, BTN_L3 = 256, BTN_R3 = 512,
    BTN_SELECT = 1024, BTN_START = 2048,
    BTN_UP = 4096, BTN_DOWN = 8192, BTN_LEFT = 16384, BTN_RIGHT = 32768,
};
enum { UI_UP = 1, UI_DOWN = 2, UI_LEFT = 4, UI_RIGHT = 8, UI_CONFIRM = 16, UI_CANCEL = 32, UI_PAUSE = 64 };

static const struct {
    SDL_GamepadButton pad;
    uint32_t button, ui;
} PAD_BUTTONS[] = {
    { SDL_GAMEPAD_BUTTON_SOUTH, BTN_SOUTH, UI_CONFIRM },
    { SDL_GAMEPAD_BUTTON_EAST, BTN_EAST, UI_CANCEL },
    { SDL_GAMEPAD_BUTTON_WEST, BTN_WEST, 0 },
    { SDL_GAMEPAD_BUTTON_NORTH, BTN_NORTH, 0 },
    { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, BTN_L1, 0 },
    { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, BTN_R1, 0 },
    { SDL_GAMEPAD_BUTTON_LEFT_STICK, BTN_L3, 0 },
    { SDL_GAMEPAD_BUTTON_RIGHT_STICK, BTN_R3, 0 },
    { SDL_GAMEPAD_BUTTON_BACK, BTN_SELECT, 0 },
    { SDL_GAMEPAD_BUTTON_START, BTN_START, UI_PAUSE },
    { SDL_GAMEPAD_BUTTON_DPAD_UP, BTN_UP, UI_UP },
    { SDL_GAMEPAD_BUTTON_DPAD_DOWN, BTN_DOWN, UI_DOWN },
    { SDL_GAMEPAD_BUTTON_DPAD_LEFT, BTN_LEFT, UI_LEFT },
    { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, BTN_RIGHT, UI_RIGHT },
};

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
    uint32_t function_keys;                      // pressed since last asked for, F1 lowest
    SDL_Gamepad *pads[SG_SEATS];                 // by seat
    SDL_Joystick *virtual_pads[MAX_VIRTUAL_PADS]; // by slot - 1
} SgSdl;

static SgSdl *sdl_of(uint64_t ctx) { return (SgSdl *)(uintptr_t)ctx; }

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
        sizeof(SgDrawCall), sizeof(SgScreenSize), sizeof(SgGpuStats),
    };
    for (size_t i = 0; i < out_count && i < SDL_arraysize(sizes); ++i) out[i] = sizes[i];
}

// Gives every connected pad without a seat the first free one. A pad keeps its seat until it is unplugged.
static void seat_pads(SgSdl *s) {
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i) {
        // Headless runs must not depend on what is plugged into the machine.
        if (!s->window && !SDL_IsJoystickVirtual(ids[i])) continue;
        int free_seat = -1;
        bool seated = false;
        for (int seat = SG_SEATS - 1; seat >= 0; --seat) {
            if (!s->pads[seat]) free_seat = seat;
            else if (SDL_GetGamepadID(s->pads[seat]) == ids[i]) seated = true;
        }
        if (!seated && free_seat >= 0) s->pads[free_seat] = SDL_OpenGamepad(ids[i]);
    }
    SDL_free(ids);
}

uint64_t sausage_sdl_create(const uint8_t *title, size_t title_len, uint32_t width, uint32_t height, uint32_t headless) {
    if (headless) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    else SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    if (!SDL_InitSubSystem(SUBSYSTEMS)) return sg_fail("gpu.no_display", "%s", SDL_GetError());

    SgSdl *s = calloc(1, sizeof(SgSdl));
    uint64_t ctx = (uint64_t)(uintptr_t)s;
    if (!headless) {
        char name[128];
        size_t n = SDL_min(title_len, sizeof(name) - 1);
        memcpy(name, title, n);
        name[n] = '\0';
        s->window = SDL_CreateWindow(name, (int)width, (int)height, SDL_WINDOW_RESIZABLE);
        if (!s->window) {
            sg_fail("gpu.no_window", "%s", SDL_GetError());
            sausage_sdl_destroy(ctx);
            return 0;
        }
    }
    s->gpu = sg_gpu_create(s->window, width, height);
    if (!s->gpu) {
        sausage_sdl_destroy(ctx);
        return 0;
    }
    seat_pads(s);
    return ctx;
}

void sausage_sdl_destroy(uint64_t ctx) {
    SgSdl *s = sdl_of(ctx);
    if (!s) return;
    for (int i = 0; i < SG_SEATS; ++i)
        if (s->pads[i]) SDL_CloseGamepad(s->pads[i]);
    for (uint32_t slot = 1; slot <= MAX_VIRTUAL_PADS; ++slot) sausage_sdl_pad_detach(ctx, slot);
    sg_gpu_destroy(s->gpu);
    if (s->window) SDL_DestroyWindow(s->window);
    free(s);
    SDL_QuitSubSystem(SUBSYSTEMS);
}

// --- input ---

static void read_stick(SDL_Gamepad *pad, SDL_GamepadAxis x_axis, float *x, float *y) {
    float sx = SDL_GetGamepadAxis(pad, x_axis) / 32767.0f;
    float sy = SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)(x_axis + 1)) / 32767.0f;
    if (sx * sx + sy * sy < 0.15f * 0.15f) return; // at rest: leave what the keyboard said
    *x = sx;
    *y = sy;
}

static void read_keyboard(SgSeatInput *in) {
    const bool *keys = SDL_GetKeyboardState(NULL);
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

static void read_pad(SDL_Gamepad *pad, SgSeatInput *in) {
    float x = 0.0f, y = 0.0f;
    read_stick(pad, SDL_GAMEPAD_AXIS_LEFTX, &x, &y);
    in->ui_buttons |= (y < -0.5f ? UI_UP : 0) | (y > 0.5f ? UI_DOWN : 0) | (x < -0.5f ? UI_LEFT : 0) | (x > 0.5f ? UI_RIGHT : 0);
    if (x != 0.0f || y != 0.0f) {
        in->move_x = x;
        in->move_y = y;
    }
    read_stick(pad, SDL_GAMEPAD_AXIS_RIGHTX, &in->look_x, &in->look_y);
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 8000) in->buttons |= BTN_L2;
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8000) in->buttons |= BTN_R2;
    for (size_t i = 0; i < SDL_arraysize(PAD_BUTTONS); ++i) {
        if (!SDL_GetGamepadButton(pad, PAD_BUTTONS[i].pad)) continue;
        in->buttons |= PAD_BUTTONS[i].button;
        in->ui_buttons |= PAD_BUTTONS[i].ui;
    }
}

static void clamp_to_unit(float *x, float *y) {
    float len = sqrtf(*x * *x + *y * *y);
    if (len > 1.0f) {
        *x /= len;
        *y /= len;
    }
}

void sausage_sdl_poll_input(uint64_t ctx, SgInputFrame *out, size_t out_len) {
    if (out_len == 0) return;
    memset(out, 0, sizeof(*out));
    SgSdl *s = sdl_of(ctx);

    // Explicitly: SDL_PollEvent skips it while older events wait, which would report the devices a frame late.
    SDL_PumpEvents();
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_QUIT) {
            out->quit = 1;
        } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && ev.key.scancode >= SDL_SCANCODE_F1 && ev.key.scancode <= SDL_SCANCODE_F12) {
            s->function_keys |= 1u << (ev.key.scancode - SDL_SCANCODE_F1);
        } else if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
            seat_pads(s);
        } else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
            for (int i = 0; i < SG_SEATS; ++i) {
                if (!s->pads[i] || SDL_GetGamepadID(s->pads[i]) != ev.gdevice.which) continue;
                SDL_CloseGamepad(s->pads[i]);
                s->pads[i] = NULL;
            }
            seat_pads(s); // someone may have been waiting
        }
    }

    SgGpuStats stats = sg_gpu_stats(s->gpu);
    out->view_w = stats.width;
    out->view_h = stats.height;
    for (int i = 0; i < SG_SEATS; ++i) {
        SgSeatInput *in = &out->seats[i];
        in->active = i == 0 || s->pads[i];
        in->mouse_x = in->mouse_y = -1000.0f;
        // The first seat also has the keyboard and mouse.
        if (i == 0) {
            read_keyboard(in);
            if (s->window) in->mouse_down = (SDL_GetMouseState(&in->mouse_x, &in->mouse_y) & SDL_BUTTON_LMASK) != 0;
        }
        if (s->pads[i]) read_pad(s->pads[i], in);
        clamp_to_unit(&in->move_x, &in->move_y);
        clamp_to_unit(&in->look_x, &in->look_y);
    }
}

uint32_t sausage_sdl_take_function_keys(uint64_t ctx) {
    uint32_t keys = sdl_of(ctx)->function_keys;
    sdl_of(ctx)->function_keys = 0;
    return keys;
}

void sausage_sdl_flash(uint64_t ctx) {
    SDL_Window *w = sdl_of(ctx)->window;
    if (w && !(SDL_GetWindowFlags(w) & SDL_WINDOW_INPUT_FOCUS)) SDL_FlashWindow(w, SDL_FLASH_UNTIL_FOCUSED);
}

uint32_t sausage_sdl_pad_attach(uint64_t ctx) {
    SgSdl *s = sdl_of(ctx);
    for (uint32_t i = 0; i < MAX_VIRTUAL_PADS; ++i) {
        if (s->virtual_pads[i]) continue;
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "Sausage virtual pad";
        s->virtual_pads[i] = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&desc));
        if (!s->virtual_pads[i]) return sg_fail("input.no_virtual_pad", "%s", SDL_GetError());
        const SgSeatInput rest = { 0 };
        sausage_sdl_pad_set(ctx, i + 1, &rest, 1);
        seat_pads(s); // now, not at the next poll: opening a pad makes SDL forget triggers already held
        return i + 1;
    }
    return sg_fail("input.no_virtual_pad", "every virtual pad is attached already");
}

void sausage_sdl_pad_set(uint64_t ctx, uint32_t slot, const SgSeatInput *state, size_t count) {
    SDL_Joystick *pad = slot - 1 < MAX_VIRTUAL_PADS ? sdl_of(ctx)->virtual_pads[slot - 1] : NULL;
    if (!pad || count == 0) return;
    const float sticks[] = { state->move_x, state->move_y, state->look_x, state->look_y };
    for (int i = 0; i < 4; ++i) SDL_SetJoystickVirtualAxis(pad, i, (Sint16)(SDL_clamp(sticks[i], -1.0f, 1.0f) * 32767.0f));
    SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, state->buttons & BTN_L2 ? 32767 : -32768);
    SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, state->buttons & BTN_R2 ? 32767 : -32768);
    for (size_t i = 0; i < SDL_arraysize(PAD_BUTTONS); ++i)
        SDL_SetJoystickVirtualButton(pad, PAD_BUTTONS[i].pad, (state->buttons & PAD_BUTTONS[i].button) != 0);
}

void sausage_sdl_pad_detach(uint64_t ctx, uint32_t slot) {
    SDL_Joystick **pad = slot - 1 < MAX_VIRTUAL_PADS ? &sdl_of(ctx)->virtual_pads[slot - 1] : NULL;
    if (!pad || !*pad) return;
    SDL_JoystickID id = SDL_GetJoystickID(*pad);
    SDL_CloseJoystick(*pad);
    SDL_DetachVirtualJoystick(id);
    *pad = NULL;
}

// --- platform.Gpu ---

static SgGpu *gpu_of(uint64_t ctx) { return sdl_of(ctx)->gpu; }

uint32_t sausage_sdl_gpu_samples(uint64_t ctx) { return sg_gpu_stats(gpu_of(ctx)).samples; }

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

void sausage_sdl_gpu_release(uint64_t ctx, uint32_t kind, uint32_t id) { sg_gpu_release(gpu_of(ctx), kind, id); }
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
