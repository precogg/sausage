/* The table handed to every game library. Its functions are the exports in src/exports.blood. */
#include "../../guest/csrc/sausage_api.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <poll.h>
#include <unistd.h>
#endif

/*
 * A test that needs no game links this file without the exports. An ELF linker drops the unused table and forgives that;
 * the one for Windows does not, unless the names are weak. The runner itself has them all, as src/raw.blood asks for each.
 */
#ifdef _WIN32
#pragma clang attribute push(__attribute__((weak)), apply_to = function)
#endif
uint32_t sausage_runner_load_mesh(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_load_png(uint64_t, const uint8_t *, size_t, uint32_t, uint32_t);
void sausage_runner_prepare_png(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_load_rgba(uint64_t, const uint8_t *, size_t, uint32_t, uint32_t);
uint32_t sausage_runner_load_rgba_linear(uint64_t, const uint8_t *, size_t, uint32_t, uint32_t);
uint32_t sausage_runner_replace_rgba(uint64_t, uint32_t, const uint8_t *, size_t, uint32_t, uint32_t);
uint32_t sausage_runner_add_target(uint64_t, uint32_t, uint32_t);
uint32_t sausage_runner_add_mipped_target(uint64_t, uint32_t, uint32_t);
uint32_t sausage_runner_add_surface(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_add_surface_pair(uint64_t, const uint8_t *, size_t, const uint8_t *, size_t);
uint32_t sausage_runner_reload_surface_vertex(uint64_t, uint32_t, const uint8_t *, size_t);
uint32_t sausage_runner_reload_surface(uint64_t, uint32_t, const uint8_t *, size_t);
uint32_t sausage_runner_add_material(uint64_t, const void *, size_t);
uint32_t sausage_runner_update_material(uint64_t, uint32_t, const void *, size_t);
uint32_t sausage_runner_render_frame(uint64_t, SAUSAGE_FRAME_PARAMS);
uint32_t sausage_runner_render_to(uint64_t, uint32_t, SAUSAGE_FRAME_PARAMS);
uint32_t sausage_runner_capture_target(uint64_t ctx, uint32_t op, uint32_t target, uint64_t *words, size_t count, uint8_t *out, size_t len);
uint32_t sausage_runner_render_to_keep(uint64_t, uint32_t, SAUSAGE_FRAME_PARAMS);
uint32_t sausage_runner_render_stereo(uint64_t, SAUSAGE_EYES_PARAMS);
void sausage_runner_keep_shared(uint64_t);
void sausage_runner_poll(uint64_t, void *, size_t);
uint32_t sausage_runner_bind_keys(uint64_t, const void *, size_t);
void sausage_runner_take_touches(uint64_t, uint32_t);
uint32_t sausage_runner_key_label(uint64_t, uint32_t, uint8_t *, size_t);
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
void sausage_runner_clear(uint64_t);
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
void sausage_runner_stop_all(uint64_t, float);
void sausage_runner_adjust_voices(uint64_t, const void *, size_t);
uint32_t sausage_runner_apply_bus_rack(uint64_t ctx, const void *rack, size_t rack_count);
void sausage_runner_apply_bus_mix(uint64_t ctx, const void *mix, size_t mix_count);
uint64_t sausage_runner_mix_frame(uint64_t ctx);
void sausage_runner_stop_at(uint64_t ctx, uint32_t voice, float fade, uint64_t stop_frame);
uint32_t sausage_runner_open_pcm_stream(uint64_t ctx, uint32_t channels, uint32_t rate, const void *desc, size_t desc_count);
uint32_t sausage_runner_open_ogg_stream(uint64_t ctx, const uint8_t *file, size_t file_count, const void *desc, size_t desc_count, const void *playback, size_t playback_count);
uint32_t sausage_runner_push_pcm(uint64_t ctx, uint32_t stream, const float *samples, size_t samples_count);
uint32_t sausage_runner_stream_room(uint64_t ctx, uint32_t stream);
void sausage_runner_set_stream_gain(uint64_t ctx, uint32_t stream, float gain, float fade_s);
void sausage_runner_close_stream(uint64_t ctx, uint32_t stream, float fade_s, uint64_t stop_frame);
void sausage_runner_set_bus_gain(uint64_t, uint32_t, float);
void sausage_runner_set_listeners(uint64_t, const void *, size_t);
uint64_t sausage_runner_asset(uint64_t, const uint8_t *, size_t, uint8_t *, size_t);
uint32_t sausage_runner_asset_has(uint64_t, const uint8_t *, size_t);
void sausage_runner_asset_stat(uint64_t, const uint8_t *, size_t, void *, size_t);
uint64_t sausage_runner_asset_try(uint64_t, const uint8_t *, size_t, uint8_t *, size_t);
uint64_t sausage_runner_asset_range(uint64_t, const uint8_t *, size_t, uint64_t, uint8_t *, size_t);
uint64_t sausage_runner_asset_list(uint64_t, const uint8_t *, size_t, uint8_t *, size_t);
void sausage_runner_asset_sim_digest(uint64_t, uint8_t *, size_t);
uint64_t sausage_runner_asset_sim_packs(uint64_t, uint8_t *, size_t);
uint64_t sausage_runner_load_ask(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_load_next(uint64_t, uint64_t, uint32_t, void *, size_t);
void sausage_runner_load_take(uint64_t, uint8_t *, size_t);
void sausage_runner_load_cancel(uint64_t, uint64_t);
void sausage_runner_text_input(uint64_t, uint32_t, const void *, size_t);
uint32_t sausage_runner_clipboard_get(uint64_t, uint8_t *, size_t);
uint32_t sausage_runner_clipboard_set(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_open_url(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_new_files(uint64_t, uint32_t);
uint32_t sausage_runner_take_file(uint64_t, uint8_t *, size_t);

uint32_t sausage_runner_capture_overlaps(uint64_t, void *, size_t);
void sausage_runner_set_bus_lowpass(uint64_t, uint32_t, float, float);
void sausage_runner_unload_sound(uint64_t, uint32_t);
uint32_t sausage_runner_add_convex_hull(uint64_t, const void *, size_t, float);
uint32_t sausage_runner_add_triangle_mesh(uint64_t, const void *, size_t, const uint32_t *, size_t);
uint32_t sausage_runner_add_heightfield(uint64_t, const float *, size_t, uint32_t, const void *, size_t);
uint32_t sausage_runner_remove_colliders(uint64_t, const uint32_t *, size_t);
uint32_t sausage_runner_capture_collider(uint64_t, uint32_t, void *, size_t);
void sausage_runner_release(uint64_t, uint32_t, uint32_t);
uint32_t sausage_runner_add_text_fx(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_reload_text_fx(uint64_t, uint32_t, const uint8_t *, size_t);
void sausage_runner_set_frame_light(uint64_t, const void *, size_t);
void sausage_runner_set_frame_look(uint64_t, const void *, size_t, const void *, size_t);
void sausage_runner_set_frame_lights(uint64_t, const void *, size_t);
uint32_t sausage_runner_keep_poses(uint64_t, const void *, size_t, uint32_t);
uint32_t sausage_runner_keep_meshes(uint64_t, const void *, size_t, const void *, size_t, uint32_t);
void sausage_runner_set_frame_kept(uint64_t, const void *, size_t);
void sausage_runner_set_frame_kept_live(uint64_t, const void *, size_t);
void sausage_runner_set_frame_shapes(uint64_t, const float *, size_t);
uint32_t sausage_runner_set_quality(uint64_t, const void *, size_t);
uint32_t sausage_runner_prepare_pipeline(uint64_t, const void *, size_t);
uint32_t sausage_runner_prepare_quality(uint64_t, const void *, size_t);
uint32_t sausage_runner_finish_pipelines(uint64_t);
void sausage_runner_graphics_caps(uint64_t, void *, size_t);
void sausage_runner_set_ui_draws(uint64_t, const void *, size_t, const void *, size_t, const void *, size_t, const uint32_t *, size_t, const void *, size_t);
uint32_t sausage_runner_add_ui_fx(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_reload_ui_fx(uint64_t, uint32_t, const uint8_t *, size_t);
uint32_t sausage_runner_bake_target(uint64_t, uint32_t, uint32_t);
uint32_t sausage_runner_add_post_fx(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_reload_post_fx(uint64_t, uint32_t, const uint8_t *, size_t);
void sausage_runner_set_frame_post_fx(uint64_t, const void *, size_t);
uint32_t sausage_runner_add_data_fx(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_reload_data_fx(uint64_t, uint32_t, const uint8_t *, size_t);
uint32_t sausage_runner_add_data_target(uint64_t, const void *, size_t);
uint32_t sausage_runner_render_shader_to(uint64_t, uint32_t, uint32_t, const void *, size_t, const float *, size_t);
void sausage_runner_set_frame_extras(uint64_t, const void *, size_t, const void *, size_t, const void *, size_t, const void *, size_t, const void *, size_t);
uint32_t sausage_runner_window_events(uint64_t, void *, size_t);
uint32_t sausage_runner_displays(uint64_t, void *, size_t);
void sausage_runner_window_state(uint64_t, void *, size_t);
uint32_t sausage_runner_set_mode(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t);
uint32_t sausage_runner_set_rect(uint64_t, const void *, size_t);
uint32_t sausage_runner_set_present_mode(uint64_t, uint32_t);
void sausage_runner_set_cursor_mode(uint64_t, const void *, size_t);
uint32_t sausage_runner_create_cursor(uint64_t, const uint8_t *, size_t, uint32_t, uint32_t, uint32_t, uint32_t);
uint32_t sausage_runner_cursor_variant(uint64_t, uint32_t, const uint8_t *, size_t, uint32_t, uint32_t);
void sausage_runner_set_cursor(uint64_t, uint32_t);
void sausage_runner_set_system_cursor(uint64_t, uint32_t);
void sausage_runner_intercept_close(uint64_t, uint32_t);
void sausage_runner_confirm_close(uint64_t);
void sausage_runner_flash(uint64_t, uint32_t);
void sausage_runner_keep_awake(uint64_t, uint32_t);
void sausage_runner_set_title(uint64_t, const uint8_t *, size_t);
uint32_t sausage_runner_set_icon(uint64_t, const uint8_t *, size_t, uint32_t, uint32_t);
void sausage_runner_set_rumble(uint64_t, const void *, size_t);
void sausage_runner_own_seats(uint64_t);
uint32_t sausage_runner_raw_pads(uint64_t, void *, size_t);
void sausage_runner_seated(uint64_t, const void *, size_t, const uint32_t *, size_t);
void sausage_runner_host_facts(uint64_t, void *, size_t);
uint64_t sausage_runner_keeper_tick(uint64_t, uint32_t, uint8_t *, size_t);
void sausage_runner_keeper_keep_tick(uint64_t, uint32_t, const uint8_t *, size_t);
uint32_t sausage_runner_keeper_note(uint64_t, uint32_t, const uint8_t *, size_t);
uint32_t sausage_runner_keeper_noted(uint64_t, uint32_t, uint8_t *, size_t);
uint64_t sausage_runner_ext(uint64_t, const uint8_t *, size_t, uint32_t);
void sausage_runner_telemetry_flush(uint64_t, uint32_t);
#ifdef _WIN32
#pragma clang attribute pop
#endif

static SausageTelemetry g_telemetry;

static SausageApi g_api = {
    .size = sizeof(SausageApi),
    .version = SAUSAGE_API_VERSION,
    .load_mesh = sausage_runner_load_mesh,
    .load_png = sausage_runner_load_png,
    .prepare_png = sausage_runner_prepare_png,
    .load_rgba = sausage_runner_load_rgba,
    .load_rgba_linear = sausage_runner_load_rgba_linear,
    .replace_rgba = sausage_runner_replace_rgba,
    .add_target = sausage_runner_add_target,
    .add_mipped_target = sausage_runner_add_mipped_target,
    .add_surface = sausage_runner_add_surface,
    .add_surface_pair = sausage_runner_add_surface_pair,
    .reload_surface_vertex = sausage_runner_reload_surface_vertex,
    .reload_surface = sausage_runner_reload_surface,
    .add_material = sausage_runner_add_material,
    .update_material = sausage_runner_update_material,
    .render_frame = sausage_runner_render_frame,
    .render_to = sausage_runner_render_to,
    .capture_target = sausage_runner_capture_target,
    .render_to_keep = sausage_runner_render_to_keep,
    .render_stereo = sausage_runner_render_stereo,
    .keep_shared = sausage_runner_keep_shared,
    .poll = sausage_runner_poll,
    .bind_keys = sausage_runner_bind_keys,
    .take_touches = sausage_runner_take_touches,
    .key_label = sausage_runner_key_label,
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
    .clear = sausage_runner_clear,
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
    .stop_all = sausage_runner_stop_all,
    .adjust_voices = sausage_runner_adjust_voices,
    .apply_bus_rack = sausage_runner_apply_bus_rack,
    .apply_bus_mix = sausage_runner_apply_bus_mix,
    .mix_frame = sausage_runner_mix_frame,
    .stop_at = sausage_runner_stop_at,
    .open_pcm_stream = sausage_runner_open_pcm_stream,
    .open_ogg_stream = sausage_runner_open_ogg_stream,
    .push_pcm = sausage_runner_push_pcm,
    .stream_room = sausage_runner_stream_room,
    .set_stream_gain = sausage_runner_set_stream_gain,
    .close_stream = sausage_runner_close_stream,
    .set_bus_gain = sausage_runner_set_bus_gain,
    .set_listeners = sausage_runner_set_listeners,
    .asset = sausage_runner_asset,
    .asset_has = sausage_runner_asset_has,
    .asset_stat = sausage_runner_asset_stat,
    .asset_try = sausage_runner_asset_try,
    .asset_range = sausage_runner_asset_range,
    .asset_list = sausage_runner_asset_list,
    .asset_sim_digest = sausage_runner_asset_sim_digest,
    .asset_sim_packs = sausage_runner_asset_sim_packs,
    .load_ask = sausage_runner_load_ask,
    .load_next = sausage_runner_load_next,
    .load_take = sausage_runner_load_take,
    .load_cancel = sausage_runner_load_cancel,
    .text_input = sausage_runner_text_input,
    .clipboard_get = sausage_runner_clipboard_get,
    .clipboard_set = sausage_runner_clipboard_set,
    .open_url = sausage_runner_open_url,
    .new_files = sausage_runner_new_files,
    .take_file = sausage_runner_take_file,
    .capture_overlaps = sausage_runner_capture_overlaps,
    .set_bus_lowpass = sausage_runner_set_bus_lowpass,
    .unload_sound = sausage_runner_unload_sound,
    .add_convex_hull = sausage_runner_add_convex_hull,
    .add_triangle_mesh = sausage_runner_add_triangle_mesh,
    .add_heightfield = sausage_runner_add_heightfield,
    .remove_colliders = sausage_runner_remove_colliders,
    .capture_collider = sausage_runner_capture_collider,
    .release = sausage_runner_release,
    .add_text_fx = sausage_runner_add_text_fx,
    .reload_text_fx = sausage_runner_reload_text_fx,
    .set_frame_extras = sausage_runner_set_frame_extras,
    .set_frame_light = sausage_runner_set_frame_light,
    .set_frame_look = sausage_runner_set_frame_look,
    .set_frame_lights = sausage_runner_set_frame_lights,
    .keep_poses = sausage_runner_keep_poses,
    .keep_meshes = sausage_runner_keep_meshes,
    .set_frame_kept = sausage_runner_set_frame_kept,
    .set_frame_kept_live = sausage_runner_set_frame_kept_live,
    .set_frame_shapes = sausage_runner_set_frame_shapes,
    .set_quality = sausage_runner_set_quality,
    .prepare_pipeline = sausage_runner_prepare_pipeline,
    .prepare_quality = sausage_runner_prepare_quality,
    .finish_pipelines = sausage_runner_finish_pipelines,
    .graphics_caps = sausage_runner_graphics_caps,
    .set_ui_draws = sausage_runner_set_ui_draws,
    .add_ui_fx = sausage_runner_add_ui_fx,
    .reload_ui_fx = sausage_runner_reload_ui_fx,
    .bake_target = sausage_runner_bake_target,
    .add_post_fx = sausage_runner_add_post_fx,
    .reload_post_fx = sausage_runner_reload_post_fx,
    .set_frame_post_fx = sausage_runner_set_frame_post_fx,
    .add_data_fx = sausage_runner_add_data_fx,
    .reload_data_fx = sausage_runner_reload_data_fx,
    .add_data_target = sausage_runner_add_data_target,
    .render_shader_to = sausage_runner_render_shader_to,
    .window_events = sausage_runner_window_events,
    .displays = sausage_runner_displays,
    .window_state = sausage_runner_window_state,
    .set_mode = sausage_runner_set_mode,
    .set_rect = sausage_runner_set_rect,
    .set_present_mode = sausage_runner_set_present_mode,
    .set_cursor_mode = sausage_runner_set_cursor_mode,
    .create_cursor = sausage_runner_create_cursor,
    .cursor_variant = sausage_runner_cursor_variant,
    .set_cursor = sausage_runner_set_cursor,
    .set_system_cursor = sausage_runner_set_system_cursor,
    .intercept_close = sausage_runner_intercept_close,
    .confirm_close = sausage_runner_confirm_close,
    .flash = sausage_runner_flash,
    .keep_awake = sausage_runner_keep_awake,
    .set_title = sausage_runner_set_title,
    .set_icon = sausage_runner_set_icon,
    .set_rumble = sausage_runner_set_rumble,
    .own_seats = sausage_runner_own_seats,
    .raw_pads = sausage_runner_raw_pads,
    .seated = sausage_runner_seated,
    .host_facts = sausage_runner_host_facts,
    .keeper_tick = sausage_runner_keeper_tick,
    .keeper_keep_tick = sausage_runner_keeper_keep_tick,
    .keeper_note = sausage_runner_keeper_note,
    .keeper_noted = sausage_runner_keeper_noted,
    .ext = sausage_runner_ext,
    .telemetry_flush = sausage_runner_telemetry_flush,
    .telemetry = &g_telemetry,
};

uint64_t sausage_runner_table(uint64_t ctx) {
    g_api.ctx = ctx;
    return (uint64_t)(uintptr_t)&g_api;
}

uint64_t sausage_runner_telemetry(void) { return (uint64_t)(uintptr_t)&g_telemetry; }

/* What the runner itself calls of an optional module, whose table begins with a SausageExt. */
static const SausageExt *ext_of(uint64_t table) { return (const SausageExt *)(uintptr_t)table; }
uint32_t sausage_runner_module_abi(uint64_t table) { return ext_of(table)->abi; }
void sausage_runner_module_frame(uint64_t table) { ext_of(table)->frame(); }
uint64_t sausage_runner_module_view(uint64_t table, uint8_t *out, size_t out_len) { return ext_of(table)->view(out, out_len); }
uint64_t sausage_runner_module_problem(uint64_t table, uint8_t *out, size_t out_len) { return ext_of(table)->problem(out, out_len); }
uint32_t sausage_runner_module_asks(uint64_t table) { return ext_of(table)->run != NULL; }
void sausage_runner_module_run(uint64_t table, uint32_t how) { if (ext_of(table)->run) ext_of(table)->run(how); }

uint32_t sausage_runner_module_views(uint64_t table) { return ext_of(table)->views ? ext_of(table)->views() : 0; }
void sausage_runner_module_input(uint64_t table, void *input_frame, size_t count, uint32_t heard) { if (ext_of(table)->input) ext_of(table)->input(input_frame, count, heard); }
size_t sausage_runner_module_panels(uint64_t table, void *out, size_t out_len) { return ext_of(table)->panels ? ext_of(table)->panels(out, out_len) : 0; }
size_t sausage_runner_module_lines(uint64_t table, void *out, size_t out_len) { return ext_of(table)->lines ? ext_of(table)->lines(out, out_len) : 0; }

/* A module for tests that has a link open, and in its view the last 4096 times it was told how the game runs, as digits. */
static char g_runs[4096];
static size_t g_n_runs;
static void test_frame(void) {}
static uint64_t test_view(uint8_t *out, size_t out_len) {
    char text[sizeof g_runs + 32];
    size_t n = (size_t)snprintf(text, sizeof text, "{\"links\":[1],\"runs\":\"%.*s\"}", (int)g_n_runs, g_runs);
    if (out_len) memcpy(out, text, n < out_len ? n : out_len);
    return n;
}
static uint64_t test_problem(uint8_t *out, size_t out_len) { (void)out, (void)out_len; return 0; }
static void test_run(uint32_t how) {
    if (g_n_runs == sizeof g_runs) g_n_runs = 0;
    g_runs[g_n_runs++] = (char)('0' + how);
}
static const SausageExt g_test_module = { sizeof(SausageExt), 1, test_frame, test_view, test_problem, test_run };
uint64_t sausage_runner_test_module(void) {
    g_n_runs = 0;
    return (uint64_t)(uintptr_t)&g_test_module;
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
