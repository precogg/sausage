/*
 * The functions a reloadable game library calls in the runner, one per bridged service method. The runner fills the
 * table (packages/runner/csrc/table.c); the library gets it when it opens (packages/guest/csrc/guest.c).
 *
 * Every function takes `ctx` first. A slice is a pointer and a count; `void` ones point at the `@repr(C)` type of the
 * same name in packages/platform. Raise SAUSAGE_API_VERSION on a change that keeps the table's size, or changes such a type.
 */
#ifndef SAUSAGE_API_H
#define SAUSAGE_API_H

#include <stddef.h>
#include <stdint.h>

#define SAUSAGE_API_VERSION 2u

/* What one frame draws. */
#define SAUSAGE_FRAME_PARAMS \
    const void *viewports, size_t viewport_count, const void *boxes, size_t box_count, const void *meshes, size_t mesh_count, \
    const void *joints, size_t joint_count, const void *lines, size_t line_count, const void *quads, size_t quad_count
#define SAUSAGE_FRAME_ARGS \
    viewports, viewport_count, boxes, box_count, meshes, mesh_count, joints, joint_count, lines, line_count, quads, quad_count

typedef struct SausageApi {
    uint32_t size; /* sizeof(SausageApi) */
    uint32_t version;
    uint64_t ctx;

    uint32_t (*load_mesh)(uint64_t ctx, const uint8_t *cooked, size_t len);
    uint32_t (*load_png)(uint64_t ctx, const uint8_t *png, size_t len, uint32_t srgb, uint32_t mipmaps);
    uint32_t (*load_rgba)(uint64_t ctx, const uint8_t *rgba, size_t len, uint32_t width);
    uint32_t (*add_target)(uint64_t ctx, uint32_t width, uint32_t height);
    uint32_t (*add_surface)(uint64_t ctx, const uint8_t *cooked, size_t len);
    uint32_t (*reload_surface)(uint64_t ctx, uint32_t surface, const uint8_t *cooked, size_t len);
    uint32_t (*add_material)(uint64_t ctx, const void *desc, size_t count);
    uint32_t (*render_frame)(uint64_t ctx, SAUSAGE_FRAME_PARAMS);
    uint32_t (*render_to)(uint64_t ctx, uint32_t target, SAUSAGE_FRAME_PARAMS);

    void (*poll)(uint64_t ctx, void *input_frame, size_t count);

    uint32_t (*add_static_box)(uint64_t ctx, float px, float py, float pz, float hx, float hy, float hz, float friction);
    uint32_t (*add_dynamic_box)(uint64_t ctx, float px, float py, float pz, float hx, float hy, float hz, float mass, float friction, float restitution);
    uint32_t (*add_upright_box)(uint64_t ctx, float px, float py, float pz, float hx, float hy, float hz, float mass, float friction);
    void (*step)(uint64_t ctx, float dt);
    uint32_t (*capture)(uint64_t ctx, const uint32_t *ids, size_t id_count, void *out, size_t out_count);
    uint32_t (*capture_contacts)(uint64_t ctx, void *out, size_t out_count);
    void (*flush)(uint64_t ctx, const void *cmds, size_t count);
    uint32_t (*overlap_sphere)(uint64_t ctx, float cx, float cy, float cz, float radius, uint32_t exclude_id, uint32_t *out_ids, size_t out_count);
    uint32_t (*add_bodies)(uint64_t ctx, const void *descs, size_t descs_count, const void *parts, size_t parts_count, uint32_t *out_ids, size_t out_ids_count);
    uint32_t (*remove_bodies)(uint64_t ctx, const uint32_t *ids, size_t ids_count);
    void (*change_bodies)(uint64_t ctx, const void *changes, size_t changes_count);
    void (*set_pairs)(uint64_t ctx, const void *rules, size_t rules_count);
    uint32_t (*add_joints)(uint64_t ctx, const void *descs, size_t descs_count, uint32_t *out_ids, size_t out_ids_count);
    uint32_t (*remove_joints)(uint64_t ctx, const uint32_t *ids, size_t ids_count);
    void (*drive_joints)(uint64_t ctx, const void *drives, size_t drives_count);
    uint32_t (*capture_joints)(uint64_t ctx, const uint32_t *ids, size_t ids_count, void *out, size_t out_count);
    uint32_t (*capture_mass)(uint64_t ctx, const uint32_t *ids, size_t ids_count, void *out, size_t out_count);
    uint32_t (*capture_shapes)(uint64_t ctx, void *out, size_t out_count);
    uint32_t (*cast)(uint64_t ctx, const void *casts, size_t casts_count, void *hits, size_t hits_count);

    uint32_t (*load_sound)(uint64_t ctx, const uint8_t *file, size_t len);
    uint32_t (*load_samples)(uint64_t ctx, const float *samples, size_t count, uint32_t channels, uint32_t rate);
    float (*sound_seconds)(uint64_t ctx, uint32_t sound);
    uint32_t (*play_cue)(uint64_t ctx, const void *cue, size_t count);
    void (*stop_voice)(uint64_t ctx, uint32_t voice, float fade);
    void (*adjust_voices)(uint64_t ctx, const void *changes, size_t count);
    void (*set_bus_gain)(uint64_t ctx, uint32_t bus, float gain);
    void (*set_listeners)(uint64_t ctx, const void *ears, size_t count);

    /* First without `out`: reads the asset and returns its length. Then with it: copies those bytes, once. */
    uint64_t (*asset)(uint64_t ctx, const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len);

    void (*text_input)(uint64_t ctx, uint32_t on, const void *area, size_t area_count);
    uint32_t (*clipboard_get)(uint64_t ctx, uint8_t *out, size_t out_len);
    uint32_t (*clipboard_set)(uint64_t ctx, const uint8_t *text, size_t len);
    uint32_t (*open_url)(uint64_t ctx, const uint8_t *url, size_t len);
    uint32_t (*new_files)(uint64_t ctx, uint32_t most);
    uint32_t (*take_file)(uint64_t ctx, uint8_t *out, size_t out_len);
} SausageApi;

#endif
