#pragma once
#include "gpu.h"

// The structs match their namesakes in packages/platform/src/types.blood and packages/sdl3/src/ffi.blood field for
// field. packages/sdl3/src/session_tests.blood checks the sizes.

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

// Sizes of the structs that cross the boundary, in the order the test lists them.
void sausage_sdl_layout(uint32_t *out, size_t out_count);

// The last failure as "code\nwhy", then forgotten. Returns its length, 0 when there was none.
uint64_t sausage_sdl_error(uint8_t *out, size_t out_len);

// headless != 0 renders offscreen: no display, and no input devices but virtual pads.
uint64_t sausage_sdl_create(const uint8_t *title, size_t title_len, uint32_t width, uint32_t height, uint32_t headless);
void sausage_sdl_destroy(uint64_t ctx);

void sausage_sdl_poll_input(uint64_t ctx, SgInputFrame *out, size_t out_len);
// A gamepad without hardware, seen by SDL as a real one. Returns its slot, or 0.
uint32_t sausage_sdl_take_function_keys(uint64_t ctx);
void sausage_sdl_flash(uint64_t ctx);
uint32_t sausage_sdl_pad_attach(uint64_t ctx);
void sausage_sdl_pad_set(uint64_t ctx, uint32_t slot, const SgSeatInput *state, size_t count);
void sausage_sdl_pad_detach(uint64_t ctx, uint32_t slot);

// platform.Gpu; see gpu.h.
uint32_t sausage_sdl_gpu_samples(uint64_t ctx);
uint32_t sausage_sdl_gpu_buffer(uint64_t ctx, const SgBufferDesc *desc, size_t desc_count, const uint8_t *data, size_t len);
uint32_t sausage_sdl_gpu_texture(uint64_t ctx, const SgTextureDesc *desc, size_t desc_count, const uint8_t *data, size_t len);
uint32_t sausage_sdl_gpu_texture_from_png(uint64_t ctx, const uint8_t *png, size_t len, uint32_t srgb, uint32_t mipmaps);
uint32_t sausage_sdl_gpu_sampler(uint64_t ctx, const SgSamplerDesc *desc, size_t desc_count);
uint32_t sausage_sdl_gpu_shader(uint64_t ctx, const SgShaderDesc *desc, size_t desc_count, const uint8_t *code, size_t len);
uint32_t sausage_sdl_gpu_pipeline(uint64_t ctx, const SgPipelineDesc *desc, size_t desc_count, const SgVertexAttr *attrs, size_t attr_count);
void sausage_sdl_gpu_release(uint64_t ctx, uint32_t kind, uint32_t id);
uint32_t sausage_sdl_gpu_replace_texture(uint64_t ctx, uint32_t id, uint32_t with);
void sausage_sdl_gpu_begin_screen(uint64_t ctx, SgScreenSize *out, size_t out_len);
uint32_t sausage_sdl_gpu_submit(
    uint64_t ctx,
    const SgPassDesc *passes, size_t pass_count,
    const SgDrawCall *draws, size_t draw_count,
    const SgTextureBind *binds, size_t bind_count,
    const SgBufferWrite *writes, size_t write_count,
    const uint32_t *data, size_t data_count);
uint64_t sausage_sdl_gpu_read(uint64_t ctx, uint32_t texture, uint8_t *out, size_t len);
void sausage_sdl_gpu_stats(uint64_t ctx, SgGpuStats *out, size_t out_len);

void sausage_sdl_delay_ms(uint32_t ms);
uint64_t sausage_sdl_ticks_ns(void);
