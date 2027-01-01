#pragma once
#include "gpu.h"

// The structs match their namesakes in packages/platform/src/types.blood and packages/sdl3/src/ffi.blood field for
// field. packages/sdl3/src/session_tests.blood checks the sizes.

#define SG_SEATS 4
#define SG_RAW_PADS 8
#define SG_KEYS 8
#define SG_TEXT 64

typedef struct SgSeatInput {
    uint32_t active;
    float move_x, move_y;
    float look_x, look_y;
    uint32_t buttons;
    uint32_t ui_buttons;
    float mouse_x, mouse_y;
    uint32_t mouse_down;
    uint32_t mouse_buttons;
    float scroll_x, scroll_y;
    float mouse_dx, mouse_dy;
    uint32_t family; // platform.DeviceFamily
} SgSeatInput;

typedef struct SgKeyEvent {
    uint32_t keycode;
    uint16_t scancode, mods;
    uint8_t pressed, repeat;
    uint8_t text_after; // bytes of the frame's text typed after it
} SgKeyEvent;

#define SG_KEY_BINDINGS 128
#define SG_SCANCODES 512

// platform.KeyBinding: a key or one mouse button, and what it holds down on the first seat.
typedef struct SgKeyBinding {
    uint16_t scancode;
    uint32_t mouse;
    uint32_t buttons, ui_buttons, sticks;
} SgKeyBinding;

// platform.Pose, platform.XrHand and platform.XrInput. SDL knows no headset, so a frame from here always has none: all 0, and
// the rotations 1 in their last number.
typedef struct SgPose { float pos[3], rot[4]; } SgPose;
typedef struct SgXrHand {
    uint32_t flags;
    SgPose grip, aim;
    float velocity[3], spin[3];
    float trigger, squeeze, stick_x, stick_y;
} SgXrHand;
typedef struct SgXrInput {
    uint32_t flags, buttons, touches;
    SgPose head;
    SgXrHand hands[2];
} SgXrInput;

// platform.Touch and platform.TouchInput. SDL gives no fingers yet, so a frame from here has none: all 0, as `TouchInput {}` is.
typedef struct SgTouch {
    uint32_t id, flags;
    float from_x, from_y, x, y;
} SgTouch;
typedef struct SgTouchInput {
    uint32_t count;
    float points, safe[4];
    SgTouch all[8];
} SgTouchInput;

typedef struct SgInputFrame {
    SgSeatInput seats[SG_SEATS];
    uint32_t quit;
    uint32_t view_w;
    uint32_t view_h;
    SgKeyEvent keys[SG_KEYS];
    uint32_t key_count;
    uint8_t text[SG_TEXT];
    uint32_t text_len;
    uint32_t dropped;
    SgXrInput xr;
    SgTouchInput touch;
} SgInputFrame;

typedef struct SgRawPad {
    uint32_t device_id;
    uint64_t fingerprint;
    uint32_t family, connected;
    float move_x, move_y;
    float look_x, look_y;
    uint32_t buttons, ui_buttons;
} SgRawPad;

typedef struct SgRumble { float low, high, trig_l, trig_r; } SgRumble;

typedef struct SgHapticsStats {
    uint32_t taken, refused;
    uint32_t pads[SG_SEATS]; // which pad each seat's last rumble went to, 0 for none
} SgHapticsStats;

typedef struct SgWindowStats {
    uint32_t text_input;
    uint32_t keys_waiting, text_waiting, files_waiting, events_waiting;
} SgWindowStats;

typedef struct SgRect { float x, y, w, h; } SgRect;

enum { SG_MODE_WINDOWED, SG_MODE_BORDERLESS, SG_MODE_EXCLUSIVE };
enum { SG_FLASH_BRIEF, SG_FLASH_UNTIL_FOCUSED, SG_FLASH_CANCEL };
enum { SG_CURSOR_NORMAL, SG_CURSOR_HIDDEN, SG_CURSOR_CONFINED, SG_CURSOR_CONFINED_TO, SG_CURSOR_LOCKED };
typedef struct SgCursorMode { uint32_t kind; SgRect rect; } SgCursorMode;

typedef struct SgDisplay {
    uint32_t id;
    SgRect bounds, usable;
    float refresh_hz, content_scale;
    uint32_t primary;
} SgDisplay;

typedef struct SgWindowState {
    uint32_t pixel_w, pixel_h, logical_w, logical_h;
    float pixel_density, content_scale;
    uint32_t focused, minimized, occluded;
    uint32_t active_display, mode, present_mode, keep_awake;
    SgCursorMode desired, effective;
} SgWindowState;

// a and b: the size in pixels, the display, or 1 and 0 for yes and no. x and y: the pixel density and the content scale.
enum { SG_WINDOW_RESIZED, SG_WINDOW_SCALE, SG_WINDOW_DISPLAY, SG_WINDOW_FOCUS, SG_WINDOW_MINIMIZED, SG_WINDOW_OCCLUDED, SG_WINDOW_CLOSE, SG_WINDOW_EVENTS };
typedef struct SgWindowEvent { uint32_t kind, a, b; float x, y; } SgWindowEvent;

// What Steam and gamescope told the program as it started, and the preset that takes the place of all of it (ADR 0073):
// platform.HostPreset.code, 0 for none.
typedef struct SgHost { uint32_t steam_deck, big_picture, gamescope, preset; } SgHost;

// Sizes of the structs that cross the boundary, in the order the test lists them.
void sausage_sdl_layout(uint32_t *out, size_t out_count);

// The last failure as "code\nwhy", then forgotten. Returns its length, 0 when there was none.
uint64_t sausage_sdl_error(uint8_t *out, size_t out_len);

// headless != 0 renders offscreen: no display, and no input devices but virtual pads.
uint64_t sausage_sdl_create(const uint8_t *title, size_t title_len, uint32_t width, uint32_t height, uint32_t headless, uint32_t shaders, uint32_t resizable);
uint32_t sausage_sdl_native_window(uint64_t ctx, uint64_t *out, size_t count);
void sausage_sdl_destroy(uint64_t ctx);

void sausage_sdl_poll_input(uint64_t ctx, SgInputFrame *out, size_t out_len);
// The same for a frame that will be joined to one with that many keys and bytes of text, which no tick has seen yet: it hands
// out only what the two have room for together. The rest waits here, in its order.
void sausage_sdl_poll_input_after(uint64_t ctx, uint32_t keys, uint32_t text, SgInputFrame *out, size_t out_len);
uint32_t sausage_sdl_take_function_keys(uint64_t ctx);
// The first seat's keys and mouse buttons from the next poll on, in place of those before. 0 when refused (too many, or a
// scancode or button that does not exist), and they stay as they were. platform.check_key_bindings says more.
uint32_t sausage_sdl_bind_keys(uint64_t ctx, const SgKeyBinding *bindings, size_t count);
// What is bound now. Returns how many there are.
uint32_t sausage_sdl_key_bindings(uint64_t ctx, SgKeyBinding *out, size_t out_len);
// The buttons, sticks and UI buttons of the first seat in the last poll as keys and pad held them, with no mouse button down:
// for a tool that takes the mouse from the game.
void sausage_sdl_unclicked_seat(uint64_t ctx, SgSeatInput *out, size_t out_len);
// The first seat of the last poll with the keyboard and mouse alone, whether the window seats a pad with them or not.
void sausage_sdl_keys_seat(uint64_t ctx, SgSeatInput *out, size_t out_len);
// What the player's layout has printed on the key at `scancode`, in UTF-8. Returns the whole length, 0 for a key without a name.
uint32_t sausage_sdl_key_label(uint64_t ctx, uint32_t scancode, uint8_t *out, size_t out_len);
// A gamepad without hardware, seen by SDL as a real one. Returns its slot, or 0.
uint32_t sausage_sdl_pad_attach(uint64_t ctx);
void sausage_sdl_pad_set(uint64_t ctx, uint32_t slot, const SgSeatInput *state, size_t count);
void sausage_sdl_pad_detach(uint64_t ctx, uint32_t slot);
// The same with a fingerprint of its own, as a pad of that platform.DeviceFamily.
uint32_t sausage_sdl_pad_attach_as(uint64_t ctx, uint64_t fingerprint, uint32_t family);
// How it shakes now.
void sausage_sdl_pad_felt(uint64_t ctx, uint32_t slot, SgRumble *out, size_t out_len);
// Every pad in its slot, which it keeps until it is unplugged. Returns how many there are. See pads.h.
uint32_t sausage_sdl_raw_pads(uint64_t ctx, SgRawPad *out, size_t out_len);
// Whether polls also put pads into the seats of the frame, as they do at first. If not, the first seat is the keyboard and mouse
// alone, the others are empty, and rumble goes where sausage_sdl_rumble_pads says.
void sausage_sdl_seat_pads(uint64_t ctx, uint32_t on);
// How far the mouse went since the last call, x and y, as polls saw it. 0 unless the cursor is locked.
void sausage_sdl_mouse_delta(uint64_t ctx, float *out, size_t out_len);

// platform.Haptics, for all seats at once. It ends by itself soon after the last call. 0 when refused, and nothing changes.
uint32_t sausage_sdl_set_rumble(uint64_t ctx, const SgRumble *seats, size_t count);
// The device_id each seat's rumble goes to, 0 for none. With no ids, seats are those of sausage_sdl_poll_input again.
void sausage_sdl_rumble_pads(uint64_t ctx, const uint32_t *device_ids, size_t count);
void sausage_sdl_haptics_stats(uint64_t ctx, SgHapticsStats *out, size_t out_len);

// platform.Window. Text is UTF-8 without a zero at its end; the C side makes its own copy.
void sausage_sdl_text_input(uint64_t ctx, uint32_t on, const SgRect *area, size_t area_count);
// Returns the length of all of it, of which `out` gets what fits.
uint32_t sausage_sdl_clipboard_get(uint64_t ctx, uint8_t *out, size_t out_len);
uint32_t sausage_sdl_clipboard_set(uint64_t ctx, const uint8_t *text, size_t len);
uint32_t sausage_sdl_open_url(uint64_t ctx, const uint8_t *url, size_t len);
// Records and prints a failure that was found before SDL was asked.
void sausage_sdl_refuse(const uint8_t *code, size_t code_len, const uint8_t *why, size_t why_len);
// How many files were dropped that nobody was told of, at most `most`.
uint32_t sausage_sdl_new_files(uint64_t ctx, uint32_t most);
// The next one's path and its length. It stays, and nothing is written, while it does not fit.
uint32_t sausage_sdl_take_file(uint64_t ctx, uint8_t *out, size_t out_len);
void sausage_sdl_window_stats(uint64_t ctx, SgWindowStats *out, size_t out_len);

// platform.Window's displays, modes and cursor; see window.h. What returns uint32_t says 0 when it was refused, and sizes
// and places of windows are in the desktop's units, which displays have too.
uint32_t sausage_sdl_displays(uint64_t ctx, SgDisplay *out, size_t out_len); // none when headless
void sausage_sdl_window_state(uint64_t ctx, SgWindowState *out, size_t out_len);
uint32_t sausage_sdl_window_events(uint64_t ctx, SgWindowEvent *out, size_t out_len);
// A width or height of 0 keeps the size, or an exclusive screen's resolution; display 0 is the one the window is on.
uint32_t sausage_sdl_set_mode(uint64_t ctx, uint32_t mode, uint32_t width, uint32_t height, uint32_t display);
uint32_t sausage_sdl_set_rect(uint64_t ctx, const SgRect *rect, size_t count);
uint32_t sausage_sdl_title_bar(uint64_t ctx); // its height
uint32_t sausage_sdl_set_present_mode(uint64_t ctx, uint32_t mode);
void sausage_sdl_set_cursor_mode(uint64_t ctx, const SgCursorMode *mode, size_t count);
void sausage_sdl_hold_cursor(uint64_t ctx, uint32_t held);
uint32_t sausage_sdl_create_cursor(uint64_t ctx, const uint8_t *rgba, size_t len, uint32_t width, uint32_t height, uint32_t hot_x, uint32_t hot_y);
uint32_t sausage_sdl_cursor_variant(uint64_t ctx, uint32_t id, const uint8_t *rgba, size_t len, uint32_t width, uint32_t height);
void sausage_sdl_set_cursor(uint64_t ctx, uint32_t id);
void sausage_sdl_set_system_cursor(uint64_t ctx, uint32_t kind);
uint32_t sausage_sdl_shown_cursor(uint64_t ctx);
void sausage_sdl_intercept_close(uint64_t ctx, uint32_t on);
void sausage_sdl_confirm_close(uint64_t ctx);
void sausage_sdl_flash(uint64_t ctx, uint32_t kind);
void sausage_sdl_keep_awake(uint64_t ctx, uint32_t on);
void sausage_sdl_host(uint64_t ctx, SgHost *out, size_t out_len);
void sausage_sdl_set_host_preset(uint64_t ctx, uint32_t preset);
// Whether SDL itself brings up a keyboard on the screen when text input begins.
uint32_t sausage_sdl_opens_keyboard(uint64_t ctx);
void sausage_sdl_set_title(uint64_t ctx, const uint8_t *title, size_t len);
uint32_t sausage_sdl_set_icon(uint64_t ctx, const uint8_t *rgba, size_t len, uint32_t width, uint32_t height);

// For tests and tools: handles these as if SDL had reported them. `button` is a platform.MOUSE_* mask.
void sausage_sdl_pretend_keys(uint64_t ctx, const SgKeyEvent *keys, size_t count);
void sausage_sdl_pretend_text(uint64_t ctx, const uint8_t *text, size_t len);
void sausage_sdl_pretend_mouse(uint64_t ctx, uint32_t button, float scroll_x, float scroll_y);
void sausage_sdl_pretend_motion(uint64_t ctx, float x, float y);
void sausage_sdl_pretend_file(uint64_t ctx, const uint8_t *path, size_t len);
void sausage_sdl_pretend_window(uint64_t ctx, const SgWindowEvent *events, size_t count);

// platform.Gpu; see gpu.h.
void sausage_sdl_gpu_caps(uint64_t ctx, SgGpuCaps *out, size_t count);
uint64_t sausage_sdl_gpu_passed(uint64_t ctx, uint8_t *out, size_t out_len);
uint32_t sausage_sdl_gpu_buffer(uint64_t ctx, const SgBufferDesc *desc, size_t desc_count, const uint8_t *data, size_t len);
uint32_t sausage_sdl_gpu_texture(uint64_t ctx, const SgTextureDesc *desc, size_t desc_count, const uint8_t *data, size_t len);
uint32_t sausage_sdl_gpu_texture_from_png(uint64_t ctx, const uint8_t *png, size_t len, uint32_t srgb, uint32_t mipmaps);
void sausage_sdl_gpu_prepare_png(uint64_t ctx, const uint8_t *png, size_t len);
uint32_t sausage_sdl_gpu_sampler(uint64_t ctx, const SgSamplerDesc *desc, size_t desc_count);
uint32_t sausage_sdl_gpu_shader(uint64_t ctx, const SgShaderDesc *desc, size_t desc_count, const uint8_t *code, size_t len);
uint32_t sausage_sdl_gpu_pipeline(uint64_t ctx, const SgPipelineDesc *desc, size_t desc_count, const SgVertexAttr *attrs, size_t attr_count);
void sausage_sdl_gpu_pipeline_state(uint64_t ctx, uint32_t id, uint32_t wait, SgPipelineState *out, size_t out_len);
void sausage_sdl_gpu_hold_pipelines(uint64_t ctx, uint32_t on);
uint32_t sausage_sdl_gpu_resize_headless(uint64_t ctx, uint32_t width, uint32_t height);
void sausage_sdl_gpu_release(uint64_t ctx, uint32_t kind, uint32_t id);
uint32_t sausage_sdl_gpu_copy_texture(uint64_t ctx, uint32_t from, uint32_t mipmaps);
uint32_t sausage_sdl_gpu_replace_texture(uint64_t ctx, uint32_t id, uint32_t with);
void sausage_sdl_gpu_begin_screen(uint64_t ctx, SgScreenSize *out, size_t out_len);
uint32_t sausage_sdl_gpu_submit(
    uint64_t ctx,
    const SgPassDesc *passes, size_t pass_count,
    const SgDrawCall *draws, size_t draw_count,
    const SgTextureBind *binds, size_t bind_count,
    const SgBufferWrite *writes, size_t write_count,
    const uint32_t *data, size_t data_count);
uint32_t sausage_sdl_gpu_readback(uint64_t ctx, uint32_t op, uint32_t texture, uint64_t *w, size_t n, uint8_t *out, size_t len);
uint64_t sausage_sdl_gpu_read(uint64_t ctx, uint32_t texture, uint8_t *out, size_t len);
uint32_t sausage_sdl_gpu_timings(uint64_t ctx, SgTiming *out, size_t cap, uint32_t every);
void sausage_sdl_gpu_stats(uint64_t ctx, SgGpuStats *out, size_t out_len);

// The languages that the system's user reads, best first, as "fr-CA\nfr\nen". It needs no session. Returns the length of all of it, of
// which `out` gets the whole lines that fit; 0 when the system does not say. SDL asks the system each time: once is enough.
uint32_t sausage_sdl_preferred_locales(uint8_t *out, size_t out_len);

void sausage_sdl_delay_ms(uint32_t ms);
uint64_t sausage_sdl_ticks_ns(void);
