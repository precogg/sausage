/* The game library's own copy of the table's address, and one call through it per function. */
#include "sausage_api.h"

static const SausageApi *g;

/* 0 when the runner's table is not the one this library was compiled for. */
uint32_t sausage_guest_bind(uint64_t api) {
    const SausageApi *a = (const SausageApi *)(uintptr_t)api;
    if (!a || a->size != sizeof *a || a->version != SAUSAGE_API_VERSION) return 0;
    g = a;
    return 1;
}

uint32_t sausage_guest_load_mesh(const uint8_t *cooked, size_t len) { return g->load_mesh(g->ctx, cooked, len); }
uint32_t sausage_guest_load_png(const uint8_t *png, size_t len, uint32_t srgb, uint32_t mipmaps) { return g->load_png(g->ctx, png, len, srgb, mipmaps); }
void sausage_guest_prepare_png(const uint8_t *png, size_t len) { g->prepare_png(g->ctx, png, len); }
uint32_t sausage_guest_load_rgba(const uint8_t *rgba, size_t len, uint32_t width, uint32_t mipmaps) { return g->load_rgba(g->ctx, rgba, len, width, mipmaps); }
uint32_t sausage_guest_load_rgba_linear(const uint8_t *rgba, size_t len, uint32_t width, uint32_t mipmaps) { return g->load_rgba_linear(g->ctx, rgba, len, width, mipmaps); }
uint32_t sausage_guest_replace_rgba(uint32_t id, const uint8_t *rgba, size_t len, uint32_t width, uint32_t mipmaps) { return g->replace_rgba(g->ctx, id, rgba, len, width, mipmaps); }
uint32_t sausage_guest_add_target(uint32_t width, uint32_t height) { return g->add_target(g->ctx, width, height); }
uint32_t sausage_guest_add_mipped_target(uint32_t width, uint32_t height) { return g->add_mipped_target(g->ctx, width, height); }
uint32_t sausage_guest_add_surface(const uint8_t *cooked, size_t len) { return g->add_surface(g->ctx, cooked, len); }
uint32_t sausage_guest_add_surface_pair(const uint8_t *v, size_t nv, const uint8_t *f, size_t nf) { return g->add_surface_pair(g->ctx, v, nv, f, nf); }
uint32_t sausage_guest_reload_surface_vertex(uint32_t surface, const uint8_t *v, size_t nv) { return g->reload_surface_vertex(g->ctx, surface, v, nv); }
uint32_t sausage_guest_reload_surface(uint32_t surface, const uint8_t *cooked, size_t len) { return g->reload_surface(g->ctx, surface, cooked, len); }
uint32_t sausage_guest_add_material(const void *desc, size_t count) { return g->add_material(g->ctx, desc, count); }
uint32_t sausage_guest_update_material(uint32_t id, const void *desc, size_t count) { return g->update_material(g->ctx, id, desc, count); }
uint32_t sausage_guest_render_frame(SAUSAGE_FRAME_PARAMS) { return g->render_frame(g->ctx, SAUSAGE_FRAME_ARGS); }
uint32_t sausage_guest_render_to(uint32_t target, SAUSAGE_FRAME_PARAMS) { return g->render_to(g->ctx, target, SAUSAGE_FRAME_ARGS); }
uint32_t sausage_guest_capture_target(uint32_t op, uint32_t target, uint64_t *words, size_t count, uint8_t *out, size_t len) {
    return g->capture_target(g->ctx, op, target, words, count, out, len);
}
uint32_t sausage_guest_render_to_keep(uint32_t target, SAUSAGE_FRAME_PARAMS) { return g->render_to_keep(g->ctx, target, SAUSAGE_FRAME_ARGS); }
uint32_t sausage_guest_render_stereo(SAUSAGE_EYES_PARAMS) { return g->render_stereo(g->ctx, SAUSAGE_EYES_ARGS); }
void sausage_guest_keep_shared(void) { g->keep_shared(g->ctx); }

void sausage_guest_poll(void *input_frame, size_t count) { g->poll(g->ctx, input_frame, count); }
uint32_t sausage_guest_bind_keys(const void *bindings, size_t count) { return g->bind_keys(g->ctx, bindings, count); }
void sausage_guest_take_touches(uint32_t on) { g->take_touches(g->ctx, on); }
uint32_t sausage_guest_key_label(uint32_t scancode, uint8_t *out, size_t out_len) { return g->key_label(g->ctx, scancode, out, out_len); }

uint32_t sausage_guest_add_static_box(float px, float py, float pz, float hx, float hy, float hz, float friction) {
    return g->add_static_box(g->ctx, px, py, pz, hx, hy, hz, friction);
}
uint32_t sausage_guest_add_dynamic_box(float px, float py, float pz, float hx, float hy, float hz, float mass, float friction, float restitution) {
    return g->add_dynamic_box(g->ctx, px, py, pz, hx, hy, hz, mass, friction, restitution);
}
uint32_t sausage_guest_add_upright_box(float px, float py, float pz, float hx, float hy, float hz, float mass, float friction) {
    return g->add_upright_box(g->ctx, px, py, pz, hx, hy, hz, mass, friction);
}
void sausage_guest_step(float dt) { g->step(g->ctx, dt); }
uint32_t sausage_guest_capture(const uint32_t *ids, size_t id_count, void *out, size_t out_count) { return g->capture(g->ctx, ids, id_count, out, out_count); }
uint32_t sausage_guest_capture_contacts(void *out, size_t out_count) { return g->capture_contacts(g->ctx, out, out_count); }
void sausage_guest_flush(const void *cmds, size_t count) { g->flush(g->ctx, cmds, count); }
uint32_t sausage_guest_overlap_sphere(float cx, float cy, float cz, float radius, uint32_t exclude_id, uint32_t *out_ids, size_t out_count) {
    return g->overlap_sphere(g->ctx, cx, cy, cz, radius, exclude_id, out_ids, out_count);
}
uint32_t sausage_guest_add_bodies(const void *descs, size_t descs_count, const void *parts, size_t parts_count, uint32_t *out_ids, size_t out_ids_count) { return g->add_bodies(g->ctx, descs, descs_count, parts, parts_count, out_ids, out_ids_count); }
uint32_t sausage_guest_remove_bodies(const uint32_t *ids, size_t ids_count) { return g->remove_bodies(g->ctx, ids, ids_count); }
void sausage_guest_clear(void) { g->clear(g->ctx); }
void sausage_guest_change_bodies(const void *changes, size_t changes_count) { g->change_bodies(g->ctx, changes, changes_count); }
void sausage_guest_set_pairs(const void *rules, size_t rules_count) { g->set_pairs(g->ctx, rules, rules_count); }
uint32_t sausage_guest_add_joints(const void *descs, size_t descs_count, uint32_t *out_ids, size_t out_ids_count) { return g->add_joints(g->ctx, descs, descs_count, out_ids, out_ids_count); }
uint32_t sausage_guest_remove_joints(const uint32_t *ids, size_t ids_count) { return g->remove_joints(g->ctx, ids, ids_count); }
void sausage_guest_drive_joints(const void *drives, size_t drives_count) { g->drive_joints(g->ctx, drives, drives_count); }
uint32_t sausage_guest_capture_joints(const uint32_t *ids, size_t ids_count, void *out, size_t out_count) { return g->capture_joints(g->ctx, ids, ids_count, out, out_count); }
uint32_t sausage_guest_capture_mass(const uint32_t *ids, size_t ids_count, void *out, size_t out_count) { return g->capture_mass(g->ctx, ids, ids_count, out, out_count); }
uint32_t sausage_guest_capture_shapes(void *out, size_t out_count) { return g->capture_shapes(g->ctx, out, out_count); }
uint32_t sausage_guest_cast(const void *casts, size_t casts_count, void *hits, size_t hits_count) { return g->cast(g->ctx, casts, casts_count, hits, hits_count); }

uint32_t sausage_guest_load_sound(const uint8_t *file, size_t len) { return g->load_sound(g->ctx, file, len); }
uint32_t sausage_guest_load_samples(const float *samples, size_t count, uint32_t channels, uint32_t rate) { return g->load_samples(g->ctx, samples, count, channels, rate); }
float sausage_guest_sound_seconds(uint32_t sound) { return g->sound_seconds(g->ctx, sound); }
uint32_t sausage_guest_play_cue(const void *cue, size_t count) { return g->play_cue(g->ctx, cue, count); }
void sausage_guest_stop_voice(uint32_t voice, float fade) { g->stop_voice(g->ctx, voice, fade); }
void sausage_guest_stop_all(float fade) { g->stop_all(g->ctx, fade); }
void sausage_guest_adjust_voices(const void *changes, size_t count) { g->adjust_voices(g->ctx, changes, count); }
uint32_t sausage_guest_apply_bus_rack(const void *rack, size_t rack_count) { return g->apply_bus_rack(g->ctx, rack, rack_count); }
void sausage_guest_apply_bus_mix(const void *mix, size_t mix_count) { g->apply_bus_mix(g->ctx, mix, mix_count); }
uint64_t sausage_guest_mix_frame(void) { return g->mix_frame(g->ctx); }
void sausage_guest_stop_at(uint32_t voice, float fade, uint64_t stop_frame) { g->stop_at(g->ctx, voice, fade, stop_frame); }
uint32_t sausage_guest_open_pcm_stream(uint32_t channels, uint32_t rate, const void *desc, size_t desc_count) { return g->open_pcm_stream(g->ctx, channels, rate, desc, desc_count); }
uint32_t sausage_guest_open_ogg_stream(const uint8_t *file, size_t file_count, const void *desc, size_t desc_count, const void *playback, size_t playback_count) { return g->open_ogg_stream(g->ctx, file, file_count, desc, desc_count, playback, playback_count); }
uint32_t sausage_guest_push_pcm(uint32_t stream, const float *samples, size_t samples_count) { return g->push_pcm(g->ctx, stream, samples, samples_count); }
uint32_t sausage_guest_stream_room(uint32_t stream) { return g->stream_room(g->ctx, stream); }
void sausage_guest_set_stream_gain(uint32_t stream, float gain, float fade_s) { g->set_stream_gain(g->ctx, stream, gain, fade_s); }
void sausage_guest_close_stream(uint32_t stream, float fade_s, uint64_t stop_frame) { g->close_stream(g->ctx, stream, fade_s, stop_frame); }
void sausage_guest_set_bus_gain(uint32_t bus, float gain) { g->set_bus_gain(g->ctx, bus, gain); }
void sausage_guest_set_listeners(const void *ears, size_t count) { g->set_listeners(g->ctx, ears, count); }

uint64_t sausage_guest_asset(const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len) { return g->asset(g->ctx, name, name_len, out, out_len); }
uint32_t sausage_guest_asset_has(const uint8_t *name, size_t name_len) { return g->asset_has(g->ctx, name, name_len); }
void sausage_guest_asset_stat(const uint8_t *name, size_t name_len, void *out, size_t out_count) { g->asset_stat(g->ctx, name, name_len, out, out_count); }
uint64_t sausage_guest_asset_try(const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len) { return g->asset_try(g->ctx, name, name_len, out, out_len); }
uint64_t sausage_guest_asset_range(const uint8_t *name, size_t name_len, uint64_t offset, uint8_t *out, size_t out_len) { return g->asset_range(g->ctx, name, name_len, offset, out, out_len); }
uint64_t sausage_guest_asset_list(const uint8_t *pattern, size_t pattern_len, uint8_t *out, size_t out_len) { return g->asset_list(g->ctx, pattern, pattern_len, out, out_len); }
void sausage_guest_asset_sim_digest(uint8_t *out, size_t out_len) { g->asset_sim_digest(g->ctx, out, out_len); }
uint64_t sausage_guest_asset_sim_packs(uint8_t *out, size_t out_len) { return g->asset_sim_packs(g->ctx, out, out_len); }
uint64_t sausage_guest_load_ask(const uint8_t *name, size_t name_len) { return g->load_ask(g->ctx, name, name_len); }
uint32_t sausage_guest_load_next(uint64_t max_bytes, uint32_t alone, void *head, size_t head_count) { return g->load_next(g->ctx, max_bytes, alone, head, head_count); }
void sausage_guest_load_take(uint8_t *out, size_t out_len) { g->load_take(g->ctx, out, out_len); }
void sausage_guest_load_cancel(uint64_t token) { g->load_cancel(g->ctx, token); }

void sausage_guest_text_input(uint32_t on, const void *area, size_t area_count) { g->text_input(g->ctx, on, area, area_count); }
uint32_t sausage_guest_clipboard_get(uint8_t *out, size_t out_len) { return g->clipboard_get(g->ctx, out, out_len); }
uint32_t sausage_guest_clipboard_set(const uint8_t *text, size_t len) { return g->clipboard_set(g->ctx, text, len); }
uint32_t sausage_guest_open_url(const uint8_t *url, size_t len) { return g->open_url(g->ctx, url, len); }
uint32_t sausage_guest_new_files(uint32_t most) { return g->new_files(g->ctx, most); }
uint32_t sausage_guest_take_file(uint8_t *out, size_t out_len) { return g->take_file(g->ctx, out, out_len); }

uint32_t sausage_guest_capture_overlaps(void *out, size_t out_count) { return g->capture_overlaps(g->ctx, out, out_count); }
void sausage_guest_set_bus_lowpass(uint32_t bus, float cutoff_hz, float ramp_s) { g->set_bus_lowpass(g->ctx, bus, cutoff_hz, ramp_s); }
void sausage_guest_unload_sound(uint32_t sound) { g->unload_sound(g->ctx, sound); }
uint32_t sausage_guest_add_convex_hull(const void *points, size_t points_count, float convex_radius) { return g->add_convex_hull(g->ctx, points, points_count, convex_radius); }
uint32_t sausage_guest_add_triangle_mesh(const void *vertices, size_t vertices_count, const uint32_t *indices, size_t indices_count) { return g->add_triangle_mesh(g->ctx, vertices, vertices_count, indices, indices_count); }
uint32_t sausage_guest_add_heightfield(const float *samples, size_t samples_count, uint32_t sample_count, const void *place, size_t place_count) { return g->add_heightfield(g->ctx, samples, samples_count, sample_count, place, place_count); }
uint32_t sausage_guest_remove_colliders(const uint32_t *ids, size_t ids_count) { return g->remove_colliders(g->ctx, ids, ids_count); }
uint32_t sausage_guest_capture_collider(uint32_t id, void *out, size_t out_count) { return g->capture_collider(g->ctx, id, out, out_count); }
void sausage_guest_release(uint32_t kind, uint32_t id) { g->release(g->ctx, kind, id); }
uint32_t sausage_guest_add_text_fx(const uint8_t *cooked, size_t len) { return g->add_text_fx(g->ctx, cooked, len); }
uint32_t sausage_guest_reload_text_fx(uint32_t fx, const uint8_t *cooked, size_t len) { return g->reload_text_fx(g->ctx, fx, cooked, len); }
void sausage_guest_set_frame_extras(const void *particles, size_t particle_count, const void *ribbons, size_t ribbon_count, const void *spans, size_t span_count, const void *decals, size_t decal_count, const void *glyphs, size_t glyph_count) { g->set_frame_extras(g->ctx, particles, particle_count, ribbons, ribbon_count, spans, span_count, decals, decal_count, glyphs, glyph_count); }
void sausage_guest_set_frame_light(const void *light, size_t light_count) { g->set_frame_light(g->ctx, light, light_count); }
void sausage_guest_set_frame_look(const void *world, size_t world_count, const void *post, size_t post_count) { g->set_frame_look(g->ctx, world, world_count, post, post_count); }
void sausage_guest_set_frame_lights(const void *lights, size_t light_count) { g->set_frame_lights(g->ctx, lights, light_count); }
uint32_t sausage_guest_keep_poses(const void *joints, size_t joint_count, uint32_t row_joints) { return g->keep_poses(g->ctx, joints, joint_count, row_joints); }
uint32_t sausage_guest_keep_meshes(const void *meshes, size_t mesh_count, const void *parts, size_t part_count, uint32_t poses) { return g->keep_meshes(g->ctx, meshes, mesh_count, parts, part_count, poses); }
void sausage_guest_set_frame_kept(const void *draws, size_t draw_count) { g->set_frame_kept(g->ctx, draws, draw_count); }
void sausage_guest_set_frame_kept_live(const void *values, size_t value_count) { g->set_frame_kept_live(g->ctx, values, value_count); }
void sausage_guest_set_frame_shapes(const float *weights, size_t weight_count) { g->set_frame_shapes(g->ctx, weights, weight_count); }
uint32_t sausage_guest_set_quality(const void *quality, size_t quality_count) { return g->set_quality(g->ctx, quality, quality_count); }
uint32_t sausage_guest_prepare_pipeline(const void *use, size_t use_count) { return g->prepare_pipeline(g->ctx, use, use_count); }
uint32_t sausage_guest_prepare_quality(const void *quality, size_t quality_count) { return g->prepare_quality(g->ctx, quality, quality_count); }
uint32_t sausage_guest_finish_pipelines(void) { return g->finish_pipelines(g->ctx); }
void sausage_guest_graphics_caps(void *out, size_t out_count) { g->graphics_caps(g->ctx, out, out_count); }
void sausage_guest_set_ui_draws(const void *cmds, size_t cmd_count, const void *quads, size_t quad_count, const void *verts, size_t vert_count, const uint32_t *indices, size_t index_count, const void *glyphs, size_t glyph_count) { g->set_ui_draws(g->ctx, cmds, cmd_count, quads, quad_count, verts, vert_count, indices, index_count, glyphs, glyph_count); }
uint32_t sausage_guest_add_ui_fx(const uint8_t *cooked, size_t len) { return g->add_ui_fx(g->ctx, cooked, len); }
uint32_t sausage_guest_reload_ui_fx(uint32_t fx, const uint8_t *cooked, size_t len) { return g->reload_ui_fx(g->ctx, fx, cooked, len); }
uint32_t sausage_guest_bake_target(uint32_t target, uint32_t mipmaps) { return g->bake_target(g->ctx, target, mipmaps); }
uint32_t sausage_guest_add_post_fx(const uint8_t *cooked, size_t len) { return g->add_post_fx(g->ctx, cooked, len); }
uint32_t sausage_guest_reload_post_fx(uint32_t fx, const uint8_t *cooked, size_t len) { return g->reload_post_fx(g->ctx, fx, cooked, len); }
void sausage_guest_set_frame_post_fx(const void *draws, size_t draw_count) { g->set_frame_post_fx(g->ctx, draws, draw_count); }
uint32_t sausage_guest_add_data_fx(const uint8_t *cooked, size_t len) { return g->add_data_fx(g->ctx, cooked, len); }
uint32_t sausage_guest_reload_data_fx(uint32_t fx, const uint8_t *cooked, size_t len) { return g->reload_data_fx(g->ctx, fx, cooked, len); }
uint32_t sausage_guest_add_data_target(const void *desc, size_t desc_count) { return g->add_data_target(g->ctx, desc, desc_count); }
uint32_t sausage_guest_render_shader_to(uint32_t target, uint32_t shader, const void *textures, size_t texture_count, const float *params, size_t param_count) { return g->render_shader_to(g->ctx, target, shader, textures, texture_count, params, param_count); }
uint32_t sausage_guest_window_events(void *out, size_t out_count) { return g->window_events(g->ctx, out, out_count); }
uint32_t sausage_guest_displays(void *out, size_t out_count) { return g->displays(g->ctx, out, out_count); }
void sausage_guest_window_state(void *out, size_t out_count) { g->window_state(g->ctx, out, out_count); }
uint32_t sausage_guest_set_mode(uint32_t mode, uint32_t width, uint32_t height, uint32_t display) { return g->set_mode(g->ctx, mode, width, height, display); }
uint32_t sausage_guest_set_rect(const void *rect, size_t rect_count) { return g->set_rect(g->ctx, rect, rect_count); }
uint32_t sausage_guest_set_present_mode(uint32_t mode) { return g->set_present_mode(g->ctx, mode); }
void sausage_guest_set_cursor_mode(const void *mode, size_t mode_count) { g->set_cursor_mode(g->ctx, mode, mode_count); }
uint32_t sausage_guest_create_cursor(const uint8_t *rgba, size_t len, uint32_t width, uint32_t height, uint32_t hot_x, uint32_t hot_y) { return g->create_cursor(g->ctx, rgba, len, width, height, hot_x, hot_y); }
uint32_t sausage_guest_cursor_variant(uint32_t id, const uint8_t *rgba, size_t len, uint32_t width, uint32_t height) { return g->cursor_variant(g->ctx, id, rgba, len, width, height); }
void sausage_guest_set_cursor(uint32_t id) { g->set_cursor(g->ctx, id); }
void sausage_guest_set_system_cursor(uint32_t kind) { g->set_system_cursor(g->ctx, kind); }
void sausage_guest_intercept_close(uint32_t on) { g->intercept_close(g->ctx, on); }
void sausage_guest_confirm_close(void) { g->confirm_close(g->ctx); }
void sausage_guest_flash(uint32_t kind) { g->flash(g->ctx, kind); }
void sausage_guest_keep_awake(uint32_t on) { g->keep_awake(g->ctx, on); }
void sausage_guest_set_title(const uint8_t *title, size_t len) { g->set_title(g->ctx, title, len); }
uint32_t sausage_guest_set_icon(const uint8_t *rgba, size_t len, uint32_t width, uint32_t height) { return g->set_icon(g->ctx, rgba, len, width, height); }
void sausage_guest_set_rumble(const void *seats, size_t seat_count) { g->set_rumble(g->ctx, seats, seat_count); }
void sausage_guest_own_seats(void) { g->own_seats(g->ctx); }
uint32_t sausage_guest_raw_pads(void *out, size_t out_count) { return g->raw_pads(g->ctx, out, out_count); }
void sausage_guest_seated(const void *frame, size_t frame_count, const uint32_t *rumble_pads, size_t rumble_count) { g->seated(g->ctx, frame, frame_count, rumble_pads, rumble_count); }
void sausage_guest_host_facts(void *out, size_t out_count) { g->host_facts(g->ctx, out, out_count); }
uint64_t sausage_guest_keeper_tick(uint32_t key, uint8_t *into, size_t into_len) { return g->keeper_tick(g->ctx, key, into, into_len); }
void sausage_guest_keeper_keep_tick(uint32_t key, const uint8_t *data, size_t len) { g->keeper_keep_tick(g->ctx, key, data, len); }
uint32_t sausage_guest_keeper_note(uint32_t key, const uint8_t *data, size_t len) { return g->keeper_note(g->ctx, key, data, len); }
uint32_t sausage_guest_keeper_noted(uint32_t key, uint8_t *into, size_t into_len) { return g->keeper_noted(g->ctx, key, into, into_len); }
uint64_t sausage_guest_ext(const uint8_t *name, size_t name_len, uint32_t abi) { return g->ext(g->ctx, name, name_len, abi); }
void sausage_guest_telemetry_flush(uint32_t phase) { g->telemetry_flush(g->ctx, phase); }
uint64_t sausage_guest_telemetry(void) { return (uint64_t)(uintptr_t)g->telemetry; }
