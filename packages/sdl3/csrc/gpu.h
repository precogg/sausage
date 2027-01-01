#pragma once
// Runs the frames platform.Gpu describes on SDL_GPU. It has no look of its own: it owns resources, checks that a
// frame's parts exist and fit together, and submits them.
//
// The structs and enums match their namesakes in packages/platform/src/gpu.blood field for field;
// packages/sdl3/src/session_tests.blood checks the sizes.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if !__has_include(<SDL3/SDL.h>)
#error "native dependencies are not built: run bun tools/build_deps.ts"
#endif
#include <SDL3/SDL.h>

#define SG_SCREEN 0x7fffffffu

enum { SG_FMT_NONE, SG_FMT_RGBA8, SG_FMT_RGBA8_SRGB, SG_FMT_RGBA16F, SG_FMT_DEPTH32, SG_FMT_R8, SG_FMT_RG8, SG_FMT_RG11B10F, SG_FMT_DEPTH_STENCIL, SG_FMT_SCREEN, SG_FMT_RG16F, SG_FMT_COUNT };
enum { SG_TEX_SAMPLED = 1, SG_TEX_TARGET = 2, SG_TEX_TRANSIENT = 4 };
enum { SG_BUF_VERTEX = 1, SG_BUF_INDEX = 2, SG_BUF_STORAGE = 4 };
enum { SG_BLEND_NONE, SG_BLEND_PREMULTIPLIED, SG_BLEND_ALPHA, SG_BLEND_ADDITIVE, SG_BLEND_MULTIPLY, SG_BLEND_PREMULTIPLIED_ADDITIVE, SG_BLEND_COUNT };
enum { SG_STENCIL_OFF, SG_STENCIL_INSIDE, SG_STENCIL_PUSH, SG_STENCIL_POP, SG_STENCIL_COUNT };
enum { SG_COMPARE_LESS, SG_COMPARE_LESS_EQUAL, SG_COMPARE_GREATER, SG_COMPARE_GREATER_EQUAL, SG_COMPARE_ALWAYS, SG_COMPARE_COUNT };
enum { SG_ADAPTER_UNKNOWN, SG_ADAPTER_INTEGRATED, SG_ADAPTER_DISCRETE, SG_ADAPTER_VIRTUAL, SG_ADAPTER_CPU };
enum { SG_LOAD_CLEAR, SG_LOAD_LOAD, SG_LOAD_DISCARD };
enum { SG_BUFFER, SG_TEXTURE, SG_SAMPLER, SG_SHADER, SG_PIPELINE, SG_KIND_COUNT };

typedef struct SgTextureDesc { uint32_t width, height, format, samples, mipmaps, usage, layers; } SgTextureDesc;
typedef struct SgBufferDesc { uint32_t bytes, usage; } SgBufferDesc;
typedef struct SgSamplerDesc { uint32_t linear, repeat, compare, anisotropy; float max_lod; } SgSamplerDesc;
// `format` is platform.ShaderFormat's: SPIR-V, DXIL, MSL.
enum { SG_SHADER_SPIRV, SG_SHADER_DXIL, SG_SHADER_MSL, SG_SHADER_FORMAT_COUNT };
typedef struct SgShaderDesc { uint32_t stage, samplers, storage_buffers, uniform_buffers, format; } SgShaderDesc;
typedef struct SgVertexAttr { uint32_t location, buffer, format, offset; } SgVertexAttr;
typedef struct SgPipelineDesc {
    uint32_t vertex, fragment;
    uint32_t color, depth, samples;
    uint32_t topology, cull, blend;
    uint32_t depth_test, depth_write;
    float depth_bias_slope;
    uint32_t strides[3], per_instance[3];
    uint32_t stencil;
    uint32_t depth_compare;
    float depth_bias;
    uint32_t view_mask; // SDL_GPU has no views, so anything but 0 is refused
} SgPipelineDesc;
// How a pipeline is: in `ms`, what the driver took once it is known.
enum { SG_PIPELINE_REFUSED, SG_PIPELINE_PENDING, SG_PIPELINE_MADE };
typedef struct SgPipelineState { uint32_t progress; float ms; } SgPipelineState;
typedef struct SgWords { uint32_t at, count; } SgWords;
typedef struct SgBufferWrite { uint32_t buffer; SgWords words; } SgBufferWrite;
typedef struct SgTextureBind { uint32_t texture, sampler; } SgTextureBind;
typedef struct SgPassDesc {
    uint32_t color, resolve, depth;
    uint32_t color_load, depth_load;
    uint32_t keep_color, keep_depth;
    float clear_color[4];
    float clear_depth;
    float view[4];
    uint32_t first_draw, draw_count;
    uint8_t label[24];
    uint32_t view_mask;
} SgPassDesc;
typedef struct SgDrawCall {
    uint32_t pipeline;
    uint32_t vertices[3];
    uint32_t indices, storage[2];
    uint32_t first_bind, bind_count;
    uint32_t vertex_first_bind, vertex_bind_count;
    SgWords vertex_data[3], fragment_data[2];
    uint32_t count, instances, first, first_instance;
    uint32_t clip[4];
    uint32_t stencil_ref;
    float view[4];
} SgDrawCall;
// `driver` is platform.GpuDriver's.
enum { SG_DRIVER_NONE, SG_DRIVER_VULKAN, SG_DRIVER_D3D12, SG_DRIVER_METAL };
typedef struct SgGpuCaps { uint32_t samples, sample_mask, driver, shader_format, packed_sample_mask, max_views, layered_sample_mask; } SgGpuCaps;
typedef struct SgScreenSize { uint32_t width, height, ready, failed; } SgScreenSize;

typedef struct SgGpuStats {
    uint32_t width, height, samples;
    uint32_t buffers, textures, samplers, shaders, pipelines; // alive
    uint32_t frames;
    // The last frame.
    uint32_t passes, draws, data_words;
    uint32_t refused;
} SgGpuStats;

typedef struct SgFrame {
    const SgPassDesc *passes;
    size_t pass_count;
    const SgDrawCall *draws;
    size_t draw_count;
    const SgTextureBind *binds;
    size_t bind_count;
    const SgBufferWrite *writes;
    size_t write_count;
    const uint32_t *data;
    size_t data_count;
} SgFrame;

// Records why something failed, for sausage_sdl_error, and prints it. Returns 0.
uint32_t sg_fail(const char *code, const char *fmt, ...) SDL_PRINTF_VARARG_FUNC(2);

typedef struct SgGpu SgGpu;

// window == NULL makes the screen a texture that can be read back.
// `shaders` has a bit for each format the shaders have code in, 1 << SG_SHADER_*. The driver is SAUSAGE_GPU_DRIVER's, or
// Vulkan, or when there is no Vulkan another one the shaders can run on (ADR 0069).
SgGpu *sg_gpu_create(SDL_Window *window, uint32_t width, uint32_t height, uint32_t shaders);
void sg_gpu_destroy(SgGpu *g);
typedef struct SgTiming {
    uint32_t frame;
    float ms;
    uint8_t label[24];
} SgTiming;
uint32_t sg_gpu_timings(SgGpu *g, SgTiming *out, size_t cap, uint32_t every);
SgGpuStats sg_gpu_stats(const SgGpu *g);
SgGpuCaps sg_gpu_caps(const SgGpu *g);
// Why the drivers tried before the one that runs are not there, as text: empty when the first one tried opened.
uint64_t sg_gpu_passed(const SgGpu *g, uint8_t *out, size_t len);

enum { SG_PRESENT_VSYNC, SG_PRESENT_MAILBOX, SG_PRESENT_IMMEDIATE };
uint32_t sg_gpu_present_mode(const SgGpu *g);
// False, and nothing changes, when the driver has no such mode for the window.
bool sg_gpu_set_present_mode(SgGpu *g, uint32_t mode);

uint32_t sg_gpu_buffer(SgGpu *g, const SgBufferDesc *desc, const uint8_t *data, size_t len);
uint32_t sg_gpu_texture(SgGpu *g, const SgTextureDesc *desc, const uint8_t *data, size_t len);
uint32_t sg_gpu_texture_from_png(SgGpu *g, const uint8_t *png, size_t len, bool srgb, bool mipmaps);
// Starts decoding a PNG on a background thread so a subsequent `sg_gpu_texture_from_png` with the same bytes avoids waiting.
void sg_gpu_prepare_png(SgGpu *g, const uint8_t *png, size_t len);
// The largest level of a texture, bit for bit, into a new one that only shaders read. The GPU does it, after all that was submitted.
uint32_t sg_gpu_copy_texture(SgGpu *g, uint32_t from, bool mipmaps);
uint32_t sg_gpu_sampler(SgGpu *g, const SgSamplerDesc *desc);
uint32_t sg_gpu_shader(SgGpu *g, const SgShaderDesc *desc, const uint8_t *code, size_t len);
// Checks it, and has a thread make it. The id can be drawn with and released at once, and so can the shaders.
uint32_t sg_gpu_pipeline(SgGpu *g, const SgPipelineDesc *desc, const SgVertexAttr *attrs, size_t attr_count);
SgPipelineState sg_gpu_pipeline_state(SgGpu *g, uint32_t id, bool wait);
// For tests: while it is on, no thread begins another pipeline.
void sg_gpu_hold_pipelines(SgGpu *g, bool on);
// For headless sessions: replaces the offscreen screen texture with a new size and resets frame counters.
bool sg_gpu_resize_headless(SgGpu *g, uint32_t width, uint32_t height);
void sg_gpu_release(SgGpu *g, uint32_t kind, uint32_t id);
// `id` now names what `with` named, and `with` nothing. What `id` named is released.
bool sg_gpu_replace_texture(SgGpu *g, uint32_t id, uint32_t with);

SgScreenSize sg_gpu_begin_screen(SgGpu *g);
// Without a window it waits while a few frames are unfinished. With `gpu.out_of_memory` no pass was run.
bool sg_gpu_submit(SgGpu *g, const SgFrame *f);
uint32_t sg_gpu_readback(SgGpu *g, uint32_t op, uint32_t id, uint64_t *w, uint8_t *out, size_t len);
size_t sg_gpu_read(SgGpu *g, uint32_t texture, uint8_t *out, size_t len);
