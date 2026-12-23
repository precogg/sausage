/* The table handed to every game library. Its functions are the exports in src/exports.blood. */
#include "../../guest/csrc/sausage_api.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <poll.h>
#include <unistd.h>
#endif

uint32_t sausage_runner_load_mesh(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_load_png(uint64_t, const uint8_t *, size_t, uint32_t, uint32_t);
uint32_t sausage_runner_load_rgba(uint64_t, const uint8_t *, size_t, uint32_t);
uint32_t sausage_runner_add_target(uint64_t, uint32_t, uint32_t);
uint32_t sausage_runner_add_surface(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_reload_surface(uint64_t, uint32_t, const uint8_t *, size_t);
uint32_t sausage_runner_add_material(uint64_t, const void *, size_t);
uint32_t sausage_runner_render_frame(uint64_t, SAUSAGE_FRAME_PARAMS);
uint32_t sausage_runner_render_to(uint64_t, uint32_t, SAUSAGE_FRAME_PARAMS);
void sausage_runner_poll(uint64_t, void *, size_t);
uint32_t sausage_runner_add_static_box(uint64_t, float, float, float, float, float, float, float);
uint32_t sausage_runner_add_dynamic_box(uint64_t, float, float, float, float, float, float, float, float, float);
uint32_t sausage_runner_add_upright_box(uint64_t, float, float, float, float, float, float, float, float);
void sausage_runner_step(uint64_t, float);
uint32_t sausage_runner_capture(uint64_t, const uint32_t *, size_t, void *, size_t);
uint32_t sausage_runner_capture_contacts(uint64_t, void *, size_t);
void sausage_runner_flush(uint64_t, const void *, size_t);
uint32_t sausage_runner_overlap_sphere(uint64_t, float, float, float, float, uint32_t, uint32_t *, size_t);
uint32_t sausage_runner_add_bodies(uint64_t, const void *, size_t, const void *, size_t, uint32_t *, size_t);
uint32_t sausage_runner_remove_bodies(uint64_t, const uint32_t *, size_t);
void sausage_runner_change_bodies(uint64_t, const void *, size_t);
void sausage_runner_set_pairs(uint64_t, const void *, size_t);
uint32_t sausage_runner_add_joints(uint64_t, const void *, size_t, uint32_t *, size_t);
uint32_t sausage_runner_remove_joints(uint64_t, const uint32_t *, size_t);
void sausage_runner_drive_joints(uint64_t, const void *, size_t);
uint32_t sausage_runner_capture_joints(uint64_t, const uint32_t *, size_t, void *, size_t);
uint32_t sausage_runner_capture_mass(uint64_t, const uint32_t *, size_t, void *, size_t);
uint32_t sausage_runner_capture_shapes(uint64_t, void *, size_t);
uint32_t sausage_runner_cast(uint64_t, const void *, size_t, void *, size_t);
uint32_t sausage_runner_load_sound(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_load_samples(uint64_t, const float *, size_t, uint32_t, uint32_t);
float sausage_runner_sound_seconds(uint64_t, uint32_t);
uint32_t sausage_runner_play_cue(uint64_t, const void *, size_t);
void sausage_runner_stop_voice(uint64_t, uint32_t, float);
void sausage_runner_adjust_voices(uint64_t, const void *, size_t);
void sausage_runner_set_bus_gain(uint64_t, uint32_t, float);
void sausage_runner_set_listeners(uint64_t, const void *, size_t);
uint64_t sausage_runner_asset(uint64_t, const uint8_t *, size_t, uint8_t *, size_t);
void sausage_runner_text_input(uint64_t, uint32_t, const void *, size_t);
uint32_t sausage_runner_clipboard_get(uint64_t, uint8_t *, size_t);
uint32_t sausage_runner_clipboard_set(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_open_url(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_new_files(uint64_t, uint32_t);
uint32_t sausage_runner_take_file(uint64_t, uint8_t *, size_t);

static SausageApi g_api = {
    .size = sizeof(SausageApi),
    .version = SAUSAGE_API_VERSION,
    .load_mesh = sausage_runner_load_mesh,
    .load_png = sausage_runner_load_png,
    .load_rgba = sausage_runner_load_rgba,
    .add_target = sausage_runner_add_target,
    .add_surface = sausage_runner_add_surface,
    .reload_surface = sausage_runner_reload_surface,
    .add_material = sausage_runner_add_material,
    .render_frame = sausage_runner_render_frame,
    .render_to = sausage_runner_render_to,
    .poll = sausage_runner_poll,
    .add_static_box = sausage_runner_add_static_box,
    .add_dynamic_box = sausage_runner_add_dynamic_box,
    .add_upright_box = sausage_runner_add_upright_box,
    .step = sausage_runner_step,
    .capture = sausage_runner_capture,
    .capture_contacts = sausage_runner_capture_contacts,
    .flush = sausage_runner_flush,
    .overlap_sphere = sausage_runner_overlap_sphere,
    .add_bodies = sausage_runner_add_bodies,
    .remove_bodies = sausage_runner_remove_bodies,
    .change_bodies = sausage_runner_change_bodies,
    .set_pairs = sausage_runner_set_pairs,
    .add_joints = sausage_runner_add_joints,
    .remove_joints = sausage_runner_remove_joints,
    .drive_joints = sausage_runner_drive_joints,
    .capture_joints = sausage_runner_capture_joints,
    .capture_mass = sausage_runner_capture_mass,
    .capture_shapes = sausage_runner_capture_shapes,
    .cast = sausage_runner_cast,
    .load_sound = sausage_runner_load_sound,
    .load_samples = sausage_runner_load_samples,
    .sound_seconds = sausage_runner_sound_seconds,
    .play_cue = sausage_runner_play_cue,
    .stop_voice = sausage_runner_stop_voice,
    .adjust_voices = sausage_runner_adjust_voices,
    .set_bus_gain = sausage_runner_set_bus_gain,
    .set_listeners = sausage_runner_set_listeners,
    .asset = sausage_runner_asset,
    .text_input = sausage_runner_text_input,
    .clipboard_get = sausage_runner_clipboard_get,
    .clipboard_set = sausage_runner_clipboard_set,
    .open_url = sausage_runner_open_url,
    .new_files = sausage_runner_new_files,
    .take_file = sausage_runner_take_file,
};

uint64_t sausage_runner_table(uint64_t ctx) {
    g_api.ctx = ctx;
    return (uint64_t)(uintptr_t)&g_api;
}

/* Whether a read from stdin would return at once, also at its end. */
uint32_t sausage_runner_stdin_ready(void) {
#ifdef _WIN32
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD n = 0;
    /* A console is ready at every key, and a read then waits for the whole line. Nobody types commands: never ready. */
    if (GetConsoleMode(in, &n)) return 0;
    /* A pipe that fails here was closed, which is its end. Files never wait. */
    return GetFileType(in) != FILE_TYPE_PIPE || !PeekNamedPipe(in, NULL, 0, NULL, &n, NULL) || n > 0;
#else
    struct pollfd p = { .fd = STDIN_FILENO, .events = POLLIN };
    return poll(&p, 1, 0) > 0;
#endif
}
