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

#define SAUSAGE_API_VERSION 55u

/* What one frame draws. */
#define SAUSAGE_EYES_PARAMS \
    const void *eyes, size_t eyes_count, const void *boxes, size_t box_count, const void *meshes, size_t mesh_count, \
    const void *joints, size_t joint_count, const void *lines, size_t line_count
#define SAUSAGE_EYES_ARGS eyes, eyes_count, boxes, box_count, meshes, mesh_count, joints, joint_count, lines, line_count
#define SAUSAGE_FRAME_PARAMS \
    const void *viewports, size_t viewport_count, const void *boxes, size_t box_count, const void *meshes, size_t mesh_count, \
    const void *joints, size_t joint_count, const void *lines, size_t line_count, const void *quads, size_t quad_count
#define SAUSAGE_FRAME_ARGS \
    viewports, viewport_count, boxes, box_count, meshes, mesh_count, joints, joint_count, lines, line_count, quads, quad_count

/*
 * What the game measured and logged since the last `telemetry_flush`. The runner owns the memory and the game writes to
 * it, so a span costs no call, and what a trap interrupted is still there to read. The offsets are also in
 * packages/guest/src/telemetry.blood and packages/runner/src/telemetry.blood.
 */
#define SAUSAGE_TELEMETRY_SPANS 128u
#define SAUSAGE_TELEMETRY_COUNTERS 128u
#define SAUSAGE_TELEMETRY_LOGS 128u
#define SAUSAGE_TELEMETRY_KEPT_LOGS 32u /* the last places are for lines of level Info and above */
#define SAUSAGE_TELEMETRY_DEPTH 16u
typedef struct SausageTelemetry {
    uint64_t mask; /* the channels that record, set by the runner */
    uint64_t tick;
    uint64_t spans, counters, logs; /* how many there are */
    uint64_t dropped;               /* what did not fit */
    uint64_t depth;                 /* open spans; those past SAUSAGE_TELEMETRY_DEPTH are only counted */
    uint64_t allocs;                /* what the game's heap had counted when this phase began */
    uint64_t begun[SAUSAGE_TELEMETRY_DEPTH]; /* nanoseconds */
    uint64_t open[SAUSAGE_TELEMETRY_DEPTH];  /* channel << 16 | span */
    uint64_t lost_logs;                      /* how many of `dropped` were logs */
    uint64_t spare[23];
    struct { uint16_t channel, span, depth, pad; uint32_t us; } span[SAUSAGE_TELEMETRY_SPANS];
    struct { uint16_t channel, metric; float value; } counter[SAUSAGE_TELEMETRY_COUNTERS];
    struct { uint64_t tick; uint32_t level; uint16_t channel, len; uint32_t code; uint8_t msg[256]; } log[SAUSAGE_TELEMETRY_LOGS];
} SausageTelemetry;
_Static_assert(offsetof(SausageTelemetry, span) == 512, "the offsets in telemetry.blood");
_Static_assert(offsetof(SausageTelemetry, counter) == 2048, "the offsets in telemetry.blood");
_Static_assert(offsetof(SausageTelemetry, log) == 3072 && sizeof(((SausageTelemetry *)0)->log[0]) == 280, "the offsets in telemetry.blood");

/*
 * What the table of every optional module begins with (ADR 0074). After it come the module's own functions, which only the
 * module knows: `ext` below hands its game side the address. The runner calls these four itself.
 */
typedef struct SausageExt {
    uint32_t size; /* of the module's whole table */
    uint32_t abi;  /* the module's own number, raised when its table changes */
    /* Once a frame, also while the game stands still or was stopped by a trap. */
    void (*frame)(void);
    /* The module as a JSON value, for the state file. Copies what fits, and returns the whole length. */
    uint64_t (*view)(uint8_t *out, size_t out_len);
    /* A core.Diagnostic as JSON about what went wrong since the last, in the same way; 0 for none. It is forgotten once copied. */
    uint64_t (*problem)(uint8_t *out, size_t out_len);
    /*
     * How the game runs from here on: a SAUSAGE_RUN_*, before each tick and `on_reload`. NULL for a module that does not ask;
     * while such a one has links open, no tick is run again only to look at it.
     */
    void (*run)(uint32_t how);
    /*
     * These four are NULL for a module that is no headset (ADR 0121). `views`: for how many eyes at once the GPU has to draw, asked
     * before it is opened. `input`: writes the poses of a platform.InputFrame that the window has just filled, once a frame; `heard` is 0
     * while the keys are not for the game. `lines`: the platform.DebugLine that lie over a picture for both eyes; it returns how many.
     * `panels`: the platform.EyePanel that lie over it as a compositor would show them, asked with each picture that the game draws.
     */
    uint32_t (*views)(void);
    void (*input)(void *input_frame, size_t count, uint32_t heard);
    size_t (*lines)(void *out, size_t out_len);
    size_t (*panels)(void *out, size_t out_len);
} SausageExt;
/* The first three are platform.TickSource. SAUSAGE_RUN_UNDONE: the build that was on trial does not go on, the one before does. */
enum { SAUSAGE_RUN_LIVE, SAUSAGE_RUN_KEPT, SAUSAGE_RUN_TAKEOVER, SAUSAGE_RUN_UNDONE };

typedef struct SausageApi {
    uint32_t size; /* sizeof(SausageApi) */
    uint32_t version;
    uint64_t ctx;

    uint32_t (*load_mesh)(uint64_t ctx, const uint8_t *cooked, size_t len);
    uint32_t (*load_png)(uint64_t ctx, const uint8_t *png, size_t len, uint32_t srgb, uint32_t mipmaps);
    void (*prepare_png)(uint64_t ctx, const uint8_t *png, size_t len);
    uint32_t (*load_rgba)(uint64_t ctx, const uint8_t *rgba, size_t len, uint32_t width, uint32_t mipmaps);
    uint32_t (*load_rgba_linear)(uint64_t ctx, const uint8_t *rgba, size_t len, uint32_t width, uint32_t mipmaps);
    uint32_t (*replace_rgba)(uint64_t ctx, uint32_t id, const uint8_t *rgba, size_t len, uint32_t width, uint32_t mipmaps);
    uint32_t (*add_target)(uint64_t ctx, uint32_t width, uint32_t height);
    uint32_t (*add_mipped_target)(uint64_t ctx, uint32_t width, uint32_t height);
    uint32_t (*add_surface)(uint64_t ctx, const uint8_t *cooked, size_t len);
    uint32_t (*add_surface_pair)(uint64_t, const uint8_t *, size_t, const uint8_t *, size_t);
    uint32_t (*reload_surface_vertex)(uint64_t, uint32_t, const uint8_t *, size_t);
    uint32_t (*reload_surface)(uint64_t ctx, uint32_t surface, const uint8_t *cooked, size_t len);
    uint32_t (*add_material)(uint64_t ctx, const void *desc, size_t count);
    uint32_t (*update_material)(uint64_t ctx, uint32_t id, const void *desc, size_t count);
    uint32_t (*render_frame)(uint64_t ctx, SAUSAGE_FRAME_PARAMS);
    uint32_t (*render_to)(uint64_t ctx, uint32_t target, SAUSAGE_FRAME_PARAMS);
    uint32_t (*capture_target)(uint64_t ctx, uint32_t op, uint32_t target, uint64_t *words, size_t count, uint8_t *out, size_t len);
    uint32_t (*render_to_keep)(uint64_t ctx, uint32_t target, SAUSAGE_FRAME_PARAMS);
    /* One platform.StereoCamera (ADR 0121). */
    uint32_t (*render_stereo)(uint64_t ctx, SAUSAGE_EYES_PARAMS);
    void (*keep_shared)(uint64_t ctx);

    void (*poll)(uint64_t ctx, void *input_frame, size_t count);
    /* platform.KeyBinding; 0 when refused. key_label returns the whole length. */
    uint32_t (*bind_keys)(uint64_t ctx, const void *bindings, size_t count);
    /* Whether platform.InputFrame has the fingers of a touch screen (ADR 0122). */
    void (*take_touches)(uint64_t ctx, uint32_t on);
    uint32_t (*key_label)(uint64_t ctx, uint32_t scancode, uint8_t *out, size_t out_len);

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
    void (*clear)(uint64_t ctx);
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
    void (*stop_all)(uint64_t ctx, float fade);
    void (*adjust_voices)(uint64_t ctx, const void *changes, size_t count);
    uint32_t (*apply_bus_rack)(uint64_t ctx, const void *rack, size_t rack_count);
    void (*apply_bus_mix)(uint64_t ctx, const void *mix, size_t mix_count);
    uint64_t (*mix_frame)(uint64_t ctx);
    void (*stop_at)(uint64_t ctx, uint32_t voice, float fade, uint64_t stop_frame);
    uint32_t (*open_pcm_stream)(uint64_t ctx, uint32_t channels, uint32_t rate, const void *desc, size_t desc_count);
    uint32_t (*open_ogg_stream)(uint64_t ctx, const uint8_t *file, size_t file_count, const void *desc, size_t desc_count, const void *playback, size_t playback_count);
    uint32_t (*push_pcm)(uint64_t ctx, uint32_t stream, const float *samples, size_t samples_count);
    uint32_t (*stream_room)(uint64_t ctx, uint32_t stream);
    void (*set_stream_gain)(uint64_t ctx, uint32_t stream, float gain, float fade_s);
    void (*close_stream)(uint64_t ctx, uint32_t stream, float fade_s, uint64_t stop_frame);
    void (*set_bus_gain)(uint64_t ctx, uint32_t bus, float gain);
    void (*set_listeners)(uint64_t ctx, const void *ears, size_t count);

    /* First without `out`: reads the asset and returns its length. Then with it: copies those bytes, once. */
    uint64_t (*asset)(uint64_t ctx, const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len);
    /* 1 when `asset` would give the file itself, not a stand-in. Reads nothing, and tells of no problem. */
    uint32_t (*asset_has)(uint64_t ctx, const uint8_t *name, size_t name_len);
    /* What is known of an asset: one platform.AssetFacts. */
    void (*asset_stat)(uint64_t ctx, const uint8_t *name, size_t name_len, void *out, size_t out_count);
    /* As `asset`, but never a stand-in. Where bytes are counted here, a number of platform.asset_wire may stand for an error. */
    uint64_t (*asset_try)(uint64_t ctx, const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len);
    /* Fills `out` from byte `offset` of the asset on, and returns how many bytes that were. */
    uint64_t (*asset_range)(uint64_t ctx, const uint8_t *name, size_t name_len, uint64_t offset, uint8_t *out, size_t out_len);
    /* The names that a pattern matches, each after its length in 4 bytes, little end first. In two calls, as `asset`. */
    uint64_t (*asset_list)(uint64_t ctx, const uint8_t *pattern, size_t pattern_len, uint8_t *out, size_t out_len);
    /* `platform.SimFiles.digest`: 32 bytes, or nothing when there is no room for them. */
    void (*asset_sim_digest)(uint64_t ctx, uint8_t *out, size_t out_len);
    /* What platform.sim_packs_in_bytes makes. In two calls, as `asset`. */
    uint64_t (*asset_sim_packs)(uint64_t ctx, uint8_t *out, size_t out_len);
    /* `platform.AssetLoader`. `load_next` reads the next file that was asked for: 0 when there is none, or 1 and a LoadHead.
     * `load_take` then copies its bytes, once. One of more than `max_bytes` is not read and stays the next, unless `alone` is 1: then 0. */
    uint64_t (*load_ask)(uint64_t ctx, const uint8_t *name, size_t name_len);
    uint32_t (*load_next)(uint64_t ctx, uint64_t max_bytes, uint32_t alone, void *head, size_t head_count);
    void (*load_take)(uint64_t ctx, uint8_t *out, size_t out_len);
    void (*load_cancel)(uint64_t ctx, uint64_t token);

    void (*text_input)(uint64_t ctx, uint32_t on, const void *area, size_t area_count);
    uint32_t (*clipboard_get)(uint64_t ctx, uint8_t *out, size_t out_len);
    uint32_t (*clipboard_set)(uint64_t ctx, const uint8_t *text, size_t len);
    uint32_t (*open_url)(uint64_t ctx, const uint8_t *url, size_t len);
    uint32_t (*new_files)(uint64_t ctx, uint32_t most);
    uint32_t (*take_file)(uint64_t ctx, uint8_t *out, size_t out_len);

    uint32_t (*capture_overlaps)(uint64_t ctx, void *out, size_t out_count);
    void (*set_bus_lowpass)(uint64_t ctx, uint32_t bus, float cutoff_hz, float ramp_s);
    void (*unload_sound)(uint64_t ctx, uint32_t sound);

    /* `place` is two vectors: the offset and the scale. */
    uint32_t (*add_convex_hull)(uint64_t ctx, const void *points, size_t points_count, float convex_radius);
    uint32_t (*add_triangle_mesh)(uint64_t ctx, const void *vertices, size_t vertices_count, const uint32_t *indices, size_t indices_count);
    uint32_t (*add_heightfield)(uint64_t ctx, const float *samples, size_t samples_count, uint32_t sample_count, const void *place, size_t place_count);
    uint32_t (*remove_colliders)(uint64_t ctx, const uint32_t *ids, size_t ids_count);
    uint32_t (*capture_collider)(uint64_t ctx, uint32_t id, void *out, size_t out_count);

    /* `kind`: 0 mesh, 1 texture, 2 surface, 3 material, 4 UI effect, 5 kept meshes, 6 kept poses, 7 text effect. */
    void (*release)(uint64_t ctx, uint32_t kind, uint32_t id);
    uint32_t (*add_text_fx)(uint64_t ctx, const uint8_t *cooked, size_t len);
    uint32_t (*reload_text_fx)(uint64_t ctx, uint32_t fx, const uint8_t *cooked, size_t len);
    void (*set_frame_extras)(uint64_t ctx, const void *particles, size_t particle_count, const void *ribbons, size_t ribbon_count, const void *spans, size_t span_count, const void *decals, size_t decal_count, const void *glyphs, size_t glyph_count);
    void (*set_frame_light)(uint64_t ctx, const void *light, size_t light_count);
    void (*set_frame_look)(uint64_t ctx, const void *world, size_t world_count, const void *post, size_t post_count);
    void (*set_frame_lights)(uint64_t ctx, const void *lights, size_t light_count);
    uint32_t (*keep_poses)(uint64_t ctx, const void *joints, size_t joint_count, uint32_t row_joints);
    uint32_t (*keep_meshes)(uint64_t ctx, const void *meshes, size_t mesh_count, const void *parts, size_t part_count, uint32_t poses);
    void (*set_frame_kept)(uint64_t ctx, const void *draws, size_t draw_count);
    void (*set_frame_kept_live)(uint64_t ctx, const void *values, size_t value_count);
    void (*set_frame_shapes)(uint64_t ctx, const float *weights, size_t weight_count);
    uint32_t (*set_quality)(uint64_t ctx, const void *quality, size_t quality_count);
    void (*graphics_caps)(uint64_t ctx, void *out, size_t out_count);
    /* What it gives is platform.PrepareStep.code. */
    uint32_t (*prepare_pipeline)(uint64_t ctx, const void *use, size_t use_count);
    /* The same answers. */
    uint32_t (*prepare_quality)(uint64_t ctx, const void *quality, size_t quality_count);
    uint32_t (*finish_pipelines)(uint64_t ctx);
    void (*set_ui_draws)(uint64_t ctx, const void *cmds, size_t cmd_count, const void *quads, size_t quad_count, const void *verts, size_t vert_count, const uint32_t *indices, size_t index_count, const void *glyphs, size_t glyph_count);
    uint32_t (*add_ui_fx)(uint64_t ctx, const uint8_t *cooked, size_t len);
    uint32_t (*reload_ui_fx)(uint64_t ctx, uint32_t fx, const uint8_t *cooked, size_t len);
    uint32_t (*bake_target)(uint64_t ctx, uint32_t target, uint32_t mipmaps);
    uint32_t (*add_post_fx)(uint64_t ctx, const uint8_t *cooked, size_t len);
    uint32_t (*reload_post_fx)(uint64_t ctx, uint32_t fx, const uint8_t *cooked, size_t len);
    void (*set_frame_post_fx)(uint64_t ctx, const void *draws, size_t draw_count);
    uint32_t (*add_data_fx)(uint64_t ctx, const uint8_t *cooked, size_t len);
    uint32_t (*reload_data_fx)(uint64_t ctx, uint32_t fx, const uint8_t *cooked, size_t len);
    /* One platform.TextureDesc, of which the size, the format and the mipmaps count. */
    uint32_t (*add_data_target)(uint64_t ctx, const void *desc, size_t desc_count);
    /* What it gives is platform.DataDrawStatus.code. */
    uint32_t (*render_shader_to)(uint64_t ctx, uint32_t target, uint32_t shader, const void *textures, size_t texture_count, const float *params, size_t param_count);

    /* The structs of these are those of packages/sdl3/csrc/sdl3_shim.h. Dropped files are not among the events: `new_files` has them. */
    uint32_t (*window_events)(uint64_t ctx, void *out, size_t out_count);
    uint32_t (*displays)(uint64_t ctx, void *out, size_t out_count);
    void (*window_state)(uint64_t ctx, void *out, size_t out_count);
    uint32_t (*set_mode)(uint64_t ctx, uint32_t mode, uint32_t width, uint32_t height, uint32_t display);
    uint32_t (*set_rect)(uint64_t ctx, const void *rect, size_t rect_count);
    uint32_t (*set_present_mode)(uint64_t ctx, uint32_t mode);
    void (*set_cursor_mode)(uint64_t ctx, const void *mode, size_t mode_count);
    uint32_t (*create_cursor)(uint64_t ctx, const uint8_t *rgba, size_t len, uint32_t width, uint32_t height, uint32_t hot_x, uint32_t hot_y);
    uint32_t (*cursor_variant)(uint64_t ctx, uint32_t id, const uint8_t *rgba, size_t len, uint32_t width, uint32_t height);
    void (*set_cursor)(uint64_t ctx, uint32_t id);
    void (*set_system_cursor)(uint64_t ctx, uint32_t kind);
    void (*intercept_close)(uint64_t ctx, uint32_t on);
    void (*confirm_close)(uint64_t ctx);
    void (*flash)(uint64_t ctx, uint32_t kind);
    void (*keep_awake)(uint64_t ctx, uint32_t on);
    void (*set_title)(uint64_t ctx, const uint8_t *title, size_t len);
    uint32_t (*set_icon)(uint64_t ctx, const uint8_t *rgba, size_t len, uint32_t width, uint32_t height);

    void (*set_rumble)(uint64_t ctx, const void *seats, size_t seat_count);

    /*
     * For a game that seats its pads itself (ADR 0072). Its on_reload says so with `own_seats`. `raw_pads` fills the
     * platform.RawPadState of the tick, and returns 1 when the game is to seat them, or 0 when the frame has its seats already,
     * as in a take of before. `seated` hands back what came of it: the platform.InputFrame of the tick and 4 device ids for rumble.
     */
    void (*own_seats)(uint64_t ctx);
    uint32_t (*raw_pads)(uint64_t ctx, void *out, size_t out_count);
    void (*seated)(uint64_t ctx, const void *frame, size_t frame_count, const uint32_t *rumble_pads, size_t rumble_count);

    /* A platform.HostFacts (ADR 0073). */
    void (*host_facts)(uint64_t ctx, void *out, size_t out_count);

    /*
     * platform.Keeper (ADR 0086), with the key of a session in the game. `keeper_tick` returns the platform.TickSource (0 Live,
     * 1 Kept, 2 Takeover) in the upper 32 bits and the whole length in the lower. It and `keeper_noted` write only what fits whole.
     */
    uint64_t (*keeper_tick)(uint64_t ctx, uint32_t key, uint8_t *into, size_t into_len);
    void (*keeper_keep_tick)(uint64_t ctx, uint32_t key, const uint8_t *data, size_t len);
    uint32_t (*keeper_note)(uint64_t ctx, uint32_t key, const uint8_t *data, size_t len);
    uint32_t (*keeper_noted)(uint64_t ctx, uint32_t key, uint8_t *into, size_t into_len);

    /* The SausageExt of the module `name`, or 0 when this runner has none, or one of another abi. The runner tells which. */
    uint64_t (*ext)(uint64_t ctx, const uint8_t *name, size_t name_len, uint32_t abi);
    /* The one call of a tick (`phase` 0), a draw (1), an `on_reload` (2) or a `sausage_game_frame` (3) that hands over what is in
     * `telemetry`. */
    void (*telemetry_flush)(uint64_t ctx, uint32_t phase);
    SausageTelemetry *telemetry;
} SausageApi;

#endif
