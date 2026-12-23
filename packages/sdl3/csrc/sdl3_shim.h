#pragma once
#include <stddef.h>
#include <stdint.h>

// The structs match their namesakes in packages/platform/src/types.blood and packages/sdl3/src/ffi.blood field for
// field. packages/sdl3/src/session_tests.blood checks the sizes.

typedef struct SgCamera {
    float eye_x, eye_y, eye_z;
    float target_x, target_y, target_z;
    float fov_deg;
} SgCamera;

typedef struct SgViewport {
    float x, y, w, h;
    SgCamera camera;
} SgViewport;

typedef struct SgDrawBox {
    float pos_x, pos_y, pos_z;
    float rot_x, rot_y, rot_z, rot_w;
    float hx, hy, hz;
    float r, g, b, a;
} SgDrawBox;

typedef struct SgMaterialDesc {
    uint32_t tex[4]; // load_png/load_rgba handles
    uint32_t flags;
    float p[4];
} SgMaterialDesc;

typedef struct SgDrawMesh {
    uint32_t mesh;
    uint32_t material;
    float pos_x, pos_y, pos_z;
    float rot_x, rot_y, rot_z, rot_w;
    float scale;
    uint32_t first_joint;
    uint32_t inst[4];
    float param[4];
} SgDrawMesh;

typedef struct SgJointMatrix {
    float rows[3][4];
} SgJointMatrix;

typedef struct SgDebugLine {
    float ax, ay, az;
    float bx, by, bz;
    float r, g, b, a;
} SgDebugLine;

typedef struct SgUiQuad {
    float x, y, w, h;
    float r, g, b, a;
    float br, bg, bb, ba;
    float border_px;
    float radius;
    uint32_t tex;
} SgUiQuad;

#define SG_SEATS 4

typedef struct SgSeatInput {
    uint32_t active;
    float move_x, move_y;
    float look_x, look_y;
    uint32_t buttons;
    uint32_t ui_buttons;
    float mouse_x, mouse_y;
    uint32_t mouse_down;
} SgSeatInput;

typedef struct SgInputFrame {
    SgSeatInput seats[SG_SEATS];
    uint32_t quit;
    uint32_t view_w;
    uint32_t view_h;
} SgInputFrame;

typedef struct SgGpuStats {
    uint32_t width, height, msaa;
    uint32_t meshes, textures, materials;
    uint32_t frames;
    // The last frame: what was drawn, and what was left out for a bad handle, joint range or viewport.
    uint32_t viewports, boxes, draws, lines, ui_quads;
    uint32_t skipped_viewports, skipped_draws, skipped_ui_quads;
} SgGpuStats;

typedef struct SgFrameData {
    const SgViewport *viewports;
    size_t viewport_count;
    const SgDrawBox *boxes;
    size_t box_count;
    const SgDrawMesh *meshes;
    size_t mesh_count;
    const SgJointMatrix *joints;
    size_t joint_count;
    const SgDebugLine *lines;
    size_t line_count;
    const SgUiQuad *ui_quads;
    size_t ui_count;
} SgFrameData;

// Records why something failed, for sausage_sdl_error, and prints it. Returns 0.
uint32_t sg_fail(const char *code, const char *why);

// Sizes of the structs above that cross the boundary, in order of appearance.
void sausage_sdl_layout(uint32_t *out, size_t out_count);

// The last failure as "code\nwhy", then forgotten. Returns its length, 0 when there was none.
uint64_t sausage_sdl_error(uint8_t *out, size_t out_len);

// headless != 0 renders offscreen: no display, and no input devices but virtual pads.
uint64_t sausage_sdl_create(const uint8_t *title, size_t title_len, uint32_t width, uint32_t height, uint32_t headless);
void sausage_sdl_destroy(uint64_t ctx);

void sausage_sdl_poll_input(uint64_t ctx, SgInputFrame *out, size_t out_len);
// A gamepad without hardware, seen by SDL as a real one. Returns its slot, or 0.
uint32_t sausage_sdl_pad_attach(uint64_t ctx);
void sausage_sdl_pad_set(uint64_t ctx, uint32_t slot, const SgSeatInput *state, size_t count);
void sausage_sdl_pad_detach(uint64_t ctx, uint32_t slot);

// Loaders copy what they are given and return a handle, or 0.
uint32_t sausage_sdl_load_mesh(uint64_t ctx, const uint8_t *data, size_t len);
uint32_t sausage_sdl_load_png(uint64_t ctx, const uint8_t *data, size_t len, uint32_t srgb, uint32_t mipmaps);
uint32_t sausage_sdl_load_rgba(uint64_t ctx, const uint8_t *rgba, size_t len, uint32_t width);
uint32_t sausage_sdl_add_material(uint64_t ctx, const SgMaterialDesc *material, size_t count);
uint32_t sausage_sdl_render_frame(
    uint64_t ctx,
    const SgViewport *viewports, size_t viewport_count,
    const SgDrawBox *boxes, size_t box_count,
    const SgDrawMesh *meshes, size_t mesh_count,
    const SgJointMatrix *joints, size_t joint_count,
    const SgDebugLine *lines, size_t line_count,
    const SgUiQuad *ui_quads, size_t ui_count);

// The last headless frame: RGBA8 rows, top first. Returns the bytes written.
uint64_t sausage_sdl_read_pixels(uint64_t ctx, uint8_t *out, size_t out_len);
uint32_t sausage_sdl_save_png(uint64_t ctx, const uint8_t *path, size_t path_len);
void sausage_sdl_stats(uint64_t ctx, SgGpuStats *out, size_t out_len);

void sausage_sdl_delay_ms(uint32_t ms);
uint64_t sausage_sdl_ticks_ns(void);
