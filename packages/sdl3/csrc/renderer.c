#include "renderer.h"
#include "shaders_gen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SG_SHADOW_SIZE 2048
#define SG_HDR_FORMAT SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
#define SG_DEPTH_FORMAT SDL_GPU_TEXTUREFORMAT_D32_FLOAT

// The baseline look, until packages/render owns it. Colours are sRGB, linearised at startup.
static const float SG_SKY[3] = { 0xa7 / 255.0f, 0xc4 / 255.0f, 0xdf / 255.0f };
static const float SG_AMBIENT[3] = { 0xb8 / 255.0f, 0xc8 / 255.0f, 0xd8 / 255.0f };
static const float SG_AMBIENT_ENERGY = 0.8f;
static const float SG_SUN_ENERGY = 1.4f;
static const float SG_SUN_PITCH_DEG = 55.0f, SG_SUN_YAW_DEG = -30.0f;

#define SG_MAT_NEAREST 1u // platform.MAT_NEAREST

// frame.hlsli
typedef struct SgFrame {
    float view_proj[16];
    float sun_view_proj[16];
    float eye[4];
    float viewport[4];
    float sun_dir[4];
    float sun_color[4];
    float ambient[4];
    float sky[4];
} SgFrame;

// cbuffer Surface in lit.frag.hlsl
typedef struct SgSurface {
    float shine, pad[3];
} SgSurface;

// Cooked mesh file: header, vertices, u32 indices. The index list is split in two: the outlined surfaces first (they
// also cast shadows), then the bare ones, such as a face under a visor. The magic is the prototype cooker's, whose
// files still load.
// Vertices of a mesh with joints are in the rig's bind pose.
#define SG_MESH_MAGIC 0x324d5347u // "GSM2"
typedef struct SgMeshHeader {
    uint32_t magic, vertex_count, index_count, outlined_index_count, joint_count;
} SgMeshHeader;
typedef struct SgMeshVertex {
    float pos[3], normal[3], uv[2], uv2[2];
    uint8_t joints[4];
    uint16_t weights[4];
} SgMeshVertex;

typedef struct SgMesh {
    SDL_GPUBuffer *vertices, *indices;
    uint32_t index_count, outlined_index_count;
    uint32_t joint_count; // 0: not skinned
} SgMesh;

// cbuffer Draw in mesh.hlsli
typedef struct SgModel {
    float model[16];
    uint32_t first_joint, skinned, pad[2];
} SgModel;

// A buffer refilled every frame, grown as needed.
typedef struct SgStream {
    SDL_GPUBuffer *buffer;
    SDL_GPUTransferBuffer *xfer;
    size_t capacity;
} SgStream;

typedef struct SgTexture {
    SDL_GPUTexture *gpu;
    bool srgb; // sampled as linear
} SgTexture;

struct SgRenderer {
    SDL_GPUDevice *gpu;
    SDL_Window *window;
    uint32_t width, height;
    SDL_GPUSampleCount samples;

    SDL_GPUGraphicsPipeline *sky, *box, *lit, *ink, *line, *box_shadow, *mesh_shadow, *present, *ui;
    SDL_GPUSampler *nearest, *linear, *shadow_cmp;

    // Sized to the output; hdr_ms is NULL without MSAA support.
    SDL_GPUTexture *hdr, *hdr_ms, *depth;
    SDL_GPUTexture *shadow;
    SDL_GPUTexture *offscreen;
    SDL_GPUTransferBuffer *readback;
    uint8_t *pixels;

    SgStream boxes, joints, lines, quads;

    SgMesh *meshes;
    SgTexture *textures; // [0] is white, for "no texture"
    SgMaterialDesc *materials;
    uint32_t mesh_count, texture_count, material_count;

    // This frame's draws and viewports that refer only to things that exist.
    SgDrawMesh *draws;
    SgViewport *panes;
    size_t draw_capacity, pane_capacity;
    SgGpuStats stats;
};

// --- math (column-major, right-handed world, z in 0..1) ---

static float v3_dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

static void v3_cross(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static void v3_normalize(float v[3]) {
    float len = sqrtf(v3_dot(v, v));
    if (len > 1e-6f) { v[0] /= len; v[1] /= len; v[2] /= len; }
}

static void mat4_mul(const float a[16], const float b[16], float out[16]) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            out[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
}

// Rotation part of a view looking along -back.
static void view_basis(const float back[3], float right[3], float up[3]) {
    float world_up[3] = { 0, 1, 0 };
    v3_cross(world_up, back, right);
    v3_normalize(right);
    v3_cross(back, right, up);
}

static void view_matrix(const float right[3], const float up[3], const float back[3], const float eye[3], float m[16]) {
    for (int i = 0; i < 3; ++i) {
        m[i * 4 + 0] = right[i];
        m[i * 4 + 1] = up[i];
        m[i * 4 + 2] = back[i];
        m[i * 4 + 3] = 0;
    }
    m[12] = -v3_dot(right, eye);
    m[13] = -v3_dot(up, eye);
    m[14] = -v3_dot(back, eye);
    m[15] = 1;
}

static void camera_view_proj(const SgCamera *cam, float aspect, float out[16]) {
    float eye[3] = { cam->eye_x, cam->eye_y, cam->eye_z };
    float back[3] = { cam->eye_x - cam->target_x, cam->eye_y - cam->target_y, cam->eye_z - cam->target_z };
    float right[3], up[3], view[16], proj[16] = { 0 };
    v3_normalize(back);
    view_basis(back, right, up);
    view_matrix(right, up, back, eye, view);
    const float near = 0.1f, far = 200.0f;
    float t = 1.0f / tanf(cam->fov_deg * 0.5f * SDL_PI_F / 180.0f);
    proj[0] = t / aspect;
    proj[5] = t;
    proj[10] = far / (near - far);
    proj[11] = -1.0f;
    proj[14] = near * far / (near - far);
    mat4_mul(proj, view, out);
}

// An orthographic box around what the camera looks at, snapped to whole texels so shadows don't crawl as it moves.
static void sun_view_proj(const SgCamera *cam, const float to_sun[3], float out[16], float *texel_m) {
    float d[3] = { cam->eye_x - cam->target_x, cam->eye_y - cam->target_y, cam->eye_z - cam->target_z };
    float radius = SDL_clamp(ceilf(sqrtf(v3_dot(d, d)) * 1.2f), 3.0f, 60.0f);
    float texel = 2.0f * radius / SG_SHADOW_SIZE;
    float right[3], up[3], view[16], proj[16] = { 0 };
    float target[3] = { cam->target_x, cam->target_y, cam->target_z };
    view_basis(to_sun, right, up);
    view_matrix(right, up, to_sun, target, view);
    view[12] = roundf(view[12] / texel) * texel;
    view[13] = roundf(view[13] / texel) * texel;
    float depth = radius + 20.0f;
    proj[0] = proj[5] = 1.0f / radius;
    proj[10] = -0.5f / depth;
    proj[14] = 0.5f;
    proj[15] = 1.0f;
    mat4_mul(proj, view, out);
    *texel_m = texel;
}

static float srgb_to_linear(float c) { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }

// --- GPU objects ---

static SDL_GPUShader *make_shader(SgRenderer *r, const SgShaderBlob *blob) {
    SDL_GPUShaderCreateInfo info = {
        .code = blob->code,
        .code_size = blob->size,
        .entrypoint = "main",
        .format = SDL_GPU_SHADERFORMAT_SPIRV,
        .stage = blob->stage,
        .num_samplers = blob->num_samplers,
        .num_storage_buffers = blob->num_storage_buffers,
        .num_uniform_buffers = blob->num_uniform_buffers,
    };
    return SDL_CreateGPUShader(r->gpu, &info);
}

static const SDL_GPUVertexBufferDescription BOX_BUFFER = {
    .pitch = sizeof(SgDrawBox), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE,
};
static const SDL_GPUVertexAttribute BOX_ATTRS[] = {
    { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(SgDrawBox, pos_x) },
    { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(SgDrawBox, rot_x) },
    { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(SgDrawBox, hx) },
    { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(SgDrawBox, r) },
};
static const SDL_GPUVertexBufferDescription MESH_BUFFER = { .pitch = sizeof(SgMeshVertex) };
static const SDL_GPUVertexAttribute MESH_ATTRS[] = {
    { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(SgMeshVertex, pos) },
    { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(SgMeshVertex, normal) },
    { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(SgMeshVertex, uv) },
    { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(SgMeshVertex, uv2) },
    { 4, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4, offsetof(SgMeshVertex, joints) },
    { 5, 0, SDL_GPU_VERTEXELEMENTFORMAT_USHORT4_NORM, offsetof(SgMeshVertex, weights) },
};
static const SDL_GPUVertexBufferDescription LINE_BUFFER = {
    .pitch = sizeof(SgDebugLine), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE,
};
static const SDL_GPUVertexAttribute LINE_ATTRS[] = {
    { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(SgDebugLine, ax) },
    { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(SgDebugLine, bx) },
    { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(SgDebugLine, r) },
};
static const SDL_GPUVertexBufferDescription UI_BUFFER = {
    .pitch = sizeof(SgUiQuad), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE,
};
static const SDL_GPUVertexAttribute UI_ATTRS[] = {
    { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(SgUiQuad, x) },
    { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(SgUiQuad, r) },
    { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(SgUiQuad, br) },
    { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(SgUiQuad, border_px) },
};

typedef enum SgPass { SG_PASS_SHADOW, SG_PASS_SCENE, SG_PASS_OUTPUT } SgPass;

typedef struct SgPipelineDesc {
    const SgShaderBlob *vert, *frag;
    const SDL_GPUVertexBufferDescription *buffer; // NULL: vertices come from the vertex id
    const SDL_GPUVertexAttribute *attrs;
    uint32_t attr_count;
    SgPass pass;
    SDL_GPUCullMode cull;
    SDL_GPUTextureFormat output; // SG_PASS_OUTPUT only
    bool blend;   // premultiplied alpha
    bool on_top;  // ignores depth
    bool lines;
} SgPipelineDesc;

static SDL_GPUGraphicsPipeline *make_pipeline(SgRenderer *r, SgPipelineDesc d) {
    SDL_GPUShader *vs = make_shader(r, d.vert), *fs = make_shader(r, d.frag);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs && fs) {
        SDL_GPUColorTargetDescription color = { .format = d.pass == SG_PASS_SCENE ? SG_HDR_FORMAT : d.output };
        if (d.blend) {
            color.blend_state = (SDL_GPUColorTargetBlendState){
                .enable_blend = true,
                .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .color_blend_op = SDL_GPU_BLENDOP_ADD,
                .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
            };
        }
        bool depth = d.pass != SG_PASS_OUTPUT;
        SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .vertex_input_state = {
                .vertex_buffer_descriptions = d.buffer,
                .num_vertex_buffers = d.buffer ? 1 : 0,
                .vertex_attributes = d.attrs,
                .num_vertex_attributes = d.attr_count,
            },
            .primitive_type = d.lines ? SDL_GPU_PRIMITIVETYPE_LINELIST : SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = {
                .cull_mode = d.cull,
                .enable_depth_bias = d.pass == SG_PASS_SHADOW,
                .depth_bias_slope_factor = d.pass == SG_PASS_SHADOW ? 1.5f : 0.0f,
                .enable_depth_clip = true,
            },
            .multisample_state.sample_count = d.pass == SG_PASS_SCENE ? r->samples : SDL_GPU_SAMPLECOUNT_1,
            .depth_stencil_state = {
                .enable_depth_test = depth && !d.on_top,
                .enable_depth_write = depth && !d.on_top,
                .compare_op = SDL_GPU_COMPAREOP_LESS,
            },
            .target_info = {
                .color_target_descriptions = &color,
                .num_color_targets = d.pass == SG_PASS_SHADOW ? 0 : 1,
                .has_depth_stencil_target = depth,
                .depth_stencil_format = SG_DEPTH_FORMAT,
            },
        };
        pipeline = SDL_CreateGPUGraphicsPipeline(r->gpu, &info);
    }
    if (!pipeline) sg_fail("gpu.pipeline_failed", SDL_GetError());
    SDL_ReleaseGPUShader(r->gpu, vs);
    SDL_ReleaseGPUShader(r->gpu, fs);
    return pipeline;
}

static SDL_GPUTexture *make_target(
    SgRenderer *r, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage, uint32_t w, uint32_t h, SDL_GPUSampleCount samples) {
    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = format,
        .usage = usage,
        .width = w,
        .height = h,
        .layer_count_or_depth = 1,
        .num_levels = 1,
        .sample_count = samples,
    };
    return SDL_CreateGPUTexture(r->gpu, &info);
}

static bool resize_targets(SgRenderer *r, uint32_t w, uint32_t h) {
    SDL_ReleaseGPUTexture(r->gpu, r->hdr);
    SDL_ReleaseGPUTexture(r->gpu, r->hdr_ms);
    SDL_ReleaseGPUTexture(r->gpu, r->depth);
    bool msaa = r->samples != SDL_GPU_SAMPLECOUNT_1;
    r->hdr = make_target(r, SG_HDR_FORMAT, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, w, h, SDL_GPU_SAMPLECOUNT_1);
    r->hdr_ms = msaa ? make_target(r, SG_HDR_FORMAT, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, w, h, r->samples) : NULL;
    r->depth = make_target(r, SG_DEPTH_FORMAT, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, w, h, r->samples);
    r->width = w;
    r->height = h;
    return r->hdr && r->depth && (r->hdr_ms || !msaa);
}

static SDL_GPUTransferBuffer *make_transfer(SgRenderer *r, SDL_GPUTransferBufferUsage usage, size_t size) {
    SDL_GPUTransferBufferCreateInfo info = { .usage = usage, .size = (Uint32)size };
    return SDL_CreateGPUTransferBuffer(r->gpu, &info);
}

static SDL_GPUBuffer *make_buffer(SgRenderer *r, SDL_GPUBufferUsageFlags usage, size_t size) {
    SDL_GPUBufferCreateInfo info = { .usage = usage, .size = (Uint32)size };
    return SDL_CreateGPUBuffer(r->gpu, &info);
}

static bool reserve_stream(SgRenderer *r, SgStream *s, SDL_GPUBufferUsageFlags usage, size_t bytes) {
    if (bytes <= s->capacity) return true;
    size_t capacity = SDL_max(bytes, SDL_max(s->capacity * 2, 16384));
    SDL_ReleaseGPUBuffer(r->gpu, s->buffer);
    SDL_ReleaseGPUTransferBuffer(r->gpu, s->xfer);
    s->buffer = make_buffer(r, usage, capacity);
    s->xfer = make_transfer(r, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, capacity);
    s->capacity = s->buffer && s->xfer ? capacity : 0;
    return s->capacity != 0;
}

static void fill_stream(SgRenderer *r, SDL_GPUCopyPass *copy, SgStream *s, const void *data, size_t bytes) {
    if (!bytes) return;
    memcpy(SDL_MapGPUTransferBuffer(r->gpu, s->xfer, true), data, bytes);
    SDL_UnmapGPUTransferBuffer(r->gpu, s->xfer);
    SDL_UploadToGPUBuffer(copy, &(SDL_GPUTransferBufferLocation){ s->xfer, 0 }, &(SDL_GPUBufferRegion){ s->buffer, 0, (Uint32)bytes }, true);
}

static void free_stream(SgRenderer *r, SgStream *s) {
    SDL_ReleaseGPUBuffer(r->gpu, s->buffer);
    SDL_ReleaseGPUTransferBuffer(r->gpu, s->xfer);
}

static bool create_objects(SgRenderer *r, SDL_GPUTextureFormat output) {
    bool ok = true;
#define PIPELINE(field, ...) ok = (r->field = make_pipeline(r, (SgPipelineDesc){ __VA_ARGS__ })) && ok
#define BOXES .buffer = &BOX_BUFFER, .attrs = BOX_ATTRS, .attr_count = SDL_arraysize(BOX_ATTRS)
#define MESHES .buffer = &MESH_BUFFER, .attrs = MESH_ATTRS, .attr_count = SDL_arraysize(MESH_ATTRS)
#define LINES .buffer = &LINE_BUFFER, .attrs = LINE_ATTRS, .attr_count = SDL_arraysize(LINE_ATTRS)
#define UI .buffer = &UI_BUFFER, .attrs = UI_ATTRS, .attr_count = SDL_arraysize(UI_ATTRS)
    PIPELINE(box_shadow, &SG_BOX_VERT, &SG_DEPTH_FRAG, BOXES, .pass = SG_PASS_SHADOW, .cull = SDL_GPU_CULLMODE_BACK);
    PIPELINE(mesh_shadow, &SG_MESH_VERT, &SG_DEPTH_FRAG, MESHES, .pass = SG_PASS_SHADOW, .cull = SDL_GPU_CULLMODE_BACK);
    PIPELINE(sky, &SG_FULLSCREEN_VERT, &SG_SKY_FRAG, .pass = SG_PASS_SCENE, .on_top = true);
    PIPELINE(box, &SG_BOX_VERT, &SG_BOX_FRAG, BOXES, .pass = SG_PASS_SCENE, .cull = SDL_GPU_CULLMODE_BACK);
    PIPELINE(lit, &SG_MESH_VERT, &SG_LIT_FRAG, MESHES, .pass = SG_PASS_SCENE, .cull = SDL_GPU_CULLMODE_BACK);
    PIPELINE(ink, &SG_INK_VERT, &SG_INK_FRAG, MESHES, .pass = SG_PASS_SCENE, .cull = SDL_GPU_CULLMODE_FRONT);
    PIPELINE(line, &SG_LINE_VERT, &SG_LINE_FRAG, LINES, .pass = SG_PASS_SCENE, .blend = true, .on_top = true, .lines = true);
    PIPELINE(present, &SG_FULLSCREEN_VERT, &SG_PRESENT_FRAG, .pass = SG_PASS_OUTPUT, .output = output);
    PIPELINE(ui, &SG_UI_VERT, &SG_UI_FRAG, UI, .pass = SG_PASS_OUTPUT, .output = output, .blend = true);
#undef PIPELINE
#undef BOXES
#undef MESHES
#undef LINES
#undef UI

    const SDL_GPUSamplerAddressMode clamp = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    SDL_GPUSamplerCreateInfo s = { .address_mode_u = clamp, .address_mode_v = clamp, .address_mode_w = clamp };
    ok = (r->nearest = SDL_CreateGPUSampler(r->gpu, &s)) && ok;
    s.min_filter = s.mag_filter = SDL_GPU_FILTER_LINEAR;
    s.enable_compare = true;
    s.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    ok = (r->shadow_cmp = SDL_CreateGPUSampler(r->gpu, &s)) && ok;
    s.enable_compare = false;
    s.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    s.max_lod = 16.0f;
    ok = (r->linear = SDL_CreateGPUSampler(r->gpu, &s)) && ok;

    ok = (r->shadow = make_target(
              r, SG_DEPTH_FORMAT, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
              SG_SHADOW_SIZE, SG_SHADOW_SIZE, SDL_GPU_SAMPLECOUNT_1)) && ok;
    ok = resize_targets(r, r->width, r->height) && ok;
    if (!r->window) {
        size_t bytes = (size_t)r->width * r->height * 4;
        ok = (r->offscreen = make_target(r, output, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, r->width, r->height, SDL_GPU_SAMPLECOUNT_1)) && ok;
        ok = (r->readback = make_transfer(r, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes)) && ok;
        ok = (r->pixels = calloc(1, bytes)) && ok;
    }
    return ok;
}

SgRenderer *sg_renderer_create(SDL_Window *window, uint32_t width, uint32_t height) {
    SgRenderer *r = calloc(1, sizeof(SgRenderer));
    r->width = width;
    r->height = height;
    // SAUSAGE_GPU_DEBUG=1 turns on SDL_GPU's own checks, plus the Vulkan validation layers when they are installed.
    r->gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, SDL_getenv("SAUSAGE_GPU_DEBUG") != NULL, "vulkan");
    if (!r->gpu) {
        sg_fail("gpu.no_device", SDL_GetError());
        sg_renderer_destroy(r);
        return NULL;
    }
    SDL_GPUTextureFormat output = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    if (window) {
        if (!SDL_ClaimWindowForGPUDevice(r->gpu, window)) {
            sg_fail("gpu.no_swapchain", SDL_GetError());
            sg_renderer_destroy(r);
            return NULL;
        }
        r->window = window;
        output = SDL_GetGPUSwapchainTextureFormat(r->gpu, window);
    }
    r->samples = SDL_GPUTextureSupportsSampleCount(r->gpu, SG_HDR_FORMAT, SDL_GPU_SAMPLECOUNT_4)
            && SDL_GPUTextureSupportsSampleCount(r->gpu, SG_DEPTH_FORMAT, SDL_GPU_SAMPLECOUNT_4)
        ? SDL_GPU_SAMPLECOUNT_4
        : SDL_GPU_SAMPLECOUNT_1;
    const uint8_t white[4] = { 255, 255, 255, 255 };
    // Takes slot 0, so that "no texture" can be bound and handles start at 1.
    bool ok = create_objects(r, output);
    sg_renderer_load_rgba(r, white, sizeof(white), 1);
    if (!ok || r->texture_count != 1) {
        sg_fail("gpu.setup_failed", SDL_GetError());
        sg_renderer_destroy(r);
        return NULL;
    }
    return r;
}

void sg_renderer_destroy(SgRenderer *r) {
    if (!r) return;
    if (r->gpu) {
        SDL_WaitForGPUIdle(r->gpu);
        for (uint32_t i = 0; i < r->mesh_count; ++i) {
            SDL_ReleaseGPUBuffer(r->gpu, r->meshes[i].vertices);
            SDL_ReleaseGPUBuffer(r->gpu, r->meshes[i].indices);
        }
        for (uint32_t i = 0; i < r->texture_count; ++i) SDL_ReleaseGPUTexture(r->gpu, r->textures[i].gpu);
        SDL_GPUGraphicsPipeline *pipelines[] = { r->sky, r->box, r->lit, r->ink, r->line, r->box_shadow, r->mesh_shadow, r->present, r->ui };
        for (size_t i = 0; i < SDL_arraysize(pipelines); ++i) SDL_ReleaseGPUGraphicsPipeline(r->gpu, pipelines[i]);
        SDL_GPUSampler *samplers[] = { r->nearest, r->linear, r->shadow_cmp };
        for (size_t i = 0; i < SDL_arraysize(samplers); ++i) SDL_ReleaseGPUSampler(r->gpu, samplers[i]);
        SDL_GPUTexture *targets[] = { r->hdr, r->hdr_ms, r->depth, r->shadow, r->offscreen };
        for (size_t i = 0; i < SDL_arraysize(targets); ++i) SDL_ReleaseGPUTexture(r->gpu, targets[i]);
        free_stream(r, &r->boxes);
        free_stream(r, &r->joints);
        free_stream(r, &r->lines);
        free_stream(r, &r->quads);
        SDL_ReleaseGPUTransferBuffer(r->gpu, r->readback);
        if (r->window) SDL_ReleaseWindowFromGPUDevice(r->gpu, r->window);
        SDL_DestroyGPUDevice(r->gpu);
    }
    free(r->meshes);
    free(r->textures);
    free(r->materials);
    free(r->draws);
    free(r->panes);
    free(r->pixels);
    free(r);
}

// --- assets ---

// Grow an array by one zeroed element and return its new count.
#define SG_APPEND(array, count, value)                                      \
    do {                                                                    \
        (array) = realloc((array), ((count) + 1) * sizeof(*(array)));       \
        (array)[(count)++] = (value);                                       \
    } while (0)

uint32_t sg_renderer_load_mesh(SgRenderer *r, const uint8_t *data, size_t len) {
    SgMeshHeader h;
    if (len < sizeof(h)) return sg_fail("mesh.bad_format", "truncated header");
    memcpy(&h, data, sizeof(h));
    if (h.magic != SG_MESH_MAGIC) return sg_fail("mesh.bad_format", "not a cooked mesh");
    size_t vbytes = (size_t)h.vertex_count * sizeof(SgMeshVertex), ibytes = (size_t)h.index_count * 4;
    if (!h.vertex_count || !h.index_count || h.outlined_index_count > h.index_count || len != sizeof(h) + vbytes + ibytes)
        return sg_fail("mesh.bad_format", "sizes do not add up");
    const uint8_t *index_bytes = data + sizeof(h) + vbytes;
    for (uint32_t i = 0; i < h.index_count; ++i) {
        uint32_t index;
        memcpy(&index, index_bytes + (size_t)i * 4, 4);
        if (index >= h.vertex_count) return sg_fail("mesh.bad_format", "index out of range");
    }
    for (uint32_t i = 0; h.joint_count && i < h.vertex_count; ++i) {
        const uint8_t *joints = data + sizeof(h) + (size_t)i * sizeof(SgMeshVertex) + offsetof(SgMeshVertex, joints);
        for (int k = 0; k < 4; ++k)
            if (joints[k] >= h.joint_count) return sg_fail("mesh.bad_format", "joint out of range");
    }

    SgMesh mesh = {
        .vertices = make_buffer(r, SDL_GPU_BUFFERUSAGE_VERTEX, vbytes),
        .indices = make_buffer(r, SDL_GPU_BUFFERUSAGE_INDEX, ibytes),
        .index_count = h.index_count,
        .outlined_index_count = h.outlined_index_count,
        .joint_count = h.joint_count,
    };
    SDL_GPUTransferBuffer *xfer = make_transfer(r, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, vbytes + ibytes);
    void *mapped = xfer ? SDL_MapGPUTransferBuffer(r->gpu, xfer, false) : NULL;
    if (!mesh.vertices || !mesh.indices || !mapped) {
        SDL_ReleaseGPUBuffer(r->gpu, mesh.vertices);
        SDL_ReleaseGPUBuffer(r->gpu, mesh.indices);
        SDL_ReleaseGPUTransferBuffer(r->gpu, xfer);
        return sg_fail("mesh.upload_failed", SDL_GetError());
    }
    memcpy(mapped, data + sizeof(h), vbytes + ibytes);
    SDL_UnmapGPUTransferBuffer(r->gpu, xfer);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->gpu);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUBuffer(copy, &(SDL_GPUTransferBufferLocation){ xfer, 0 }, &(SDL_GPUBufferRegion){ mesh.vertices, 0, (Uint32)vbytes }, false);
    SDL_UploadToGPUBuffer(copy, &(SDL_GPUTransferBufferLocation){ xfer, (Uint32)vbytes }, &(SDL_GPUBufferRegion){ mesh.indices, 0, (Uint32)ibytes }, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(r->gpu, xfer);
    SG_APPEND(r->meshes, r->mesh_count, mesh);
    return r->mesh_count;
}

static uint32_t upload_texture(SgRenderer *r, const uint8_t *rgba, size_t pitch, uint32_t w, uint32_t h, bool srgb, bool mipmaps) {
    uint32_t levels = 1;
    if (mipmaps)
        for (uint32_t size = SDL_max(w, h); size > 1; size >>= 1) levels++;
    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = srgb ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        // Mipmaps are generated by blitting, which needs the texture to be a render target.
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (mipmaps ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0),
        .width = w,
        .height = h,
        .layer_count_or_depth = 1,
        .num_levels = levels,
    };
    size_t row = (size_t)w * 4;
    SDL_GPUTexture *texture = SDL_CreateGPUTexture(r->gpu, &info);
    SDL_GPUTransferBuffer *xfer = make_transfer(r, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, row * h);
    uint8_t *mapped = xfer ? SDL_MapGPUTransferBuffer(r->gpu, xfer, false) : NULL;
    if (!texture || !mapped) {
        SDL_ReleaseGPUTexture(r->gpu, texture);
        SDL_ReleaseGPUTransferBuffer(r->gpu, xfer);
        return sg_fail("texture.upload_failed", SDL_GetError());
    }
    for (uint32_t y = 0; y < h; ++y) memcpy(mapped + y * row, rgba + y * pitch, row);
    SDL_UnmapGPUTransferBuffer(r->gpu, xfer);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->gpu);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUTexture(
        copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = xfer },
        &(SDL_GPUTextureRegion){ .texture = texture, .w = w, .h = h, .d = 1 }, false);
    SDL_EndGPUCopyPass(copy);
    if (levels > 1) SDL_GenerateMipmapsForGPUTexture(cmd, texture);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(r->gpu, xfer);
    SG_APPEND(r->textures, r->texture_count, ((SgTexture){ texture, srgb }));
    return r->texture_count - 1;
}

uint32_t sg_renderer_load_png(SgRenderer *r, const uint8_t *data, size_t len, bool srgb, bool mipmaps) {
    SDL_Surface *png = SDL_LoadPNG_IO(SDL_IOFromConstMem(data, len), true);
    SDL_Surface *rgba = png ? SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32) : NULL;
    SDL_DestroySurface(png);
    if (!rgba) return sg_fail("texture.bad_png", SDL_GetError());
    uint32_t id = upload_texture(r, rgba->pixels, (size_t)rgba->pitch, (uint32_t)rgba->w, (uint32_t)rgba->h, srgb, mipmaps);
    SDL_DestroySurface(rgba);
    return id;
}

uint32_t sg_renderer_load_rgba(SgRenderer *r, const uint8_t *rgba, size_t len, uint32_t width) {
    size_t row = (size_t)width * 4;
    if (!row || !len || len % row) return sg_fail("texture.bad_size", "size is not a whole number of rows");
    return upload_texture(r, rgba, row, width, (uint32_t)(len / row), true, false);
}

// The built-in shader reads one texture and p0. The other slots are for a game's own shaders, which this renderer
// cannot take yet, so using them is refused instead of ignored.
uint32_t sg_renderer_add_material(SgRenderer *r, const SgMaterialDesc *m) {
    if (m->tex[0] >= r->texture_count) return sg_fail("material.unknown_texture", "tex_0 is not a loaded texture");
    if (m->tex[1] || m->tex[2] || m->tex[3] || m->p[1] != 0.0f || m->p[2] != 0.0f || m->p[3] != 0.0f || m->flags & ~SG_MAT_NEAREST)
        return sg_fail("material.unused_slot", "the built-in shader reads only tex_0, p0 and MAT_NEAREST");
    if (!(m->p[0] >= 0.0f && m->p[0] <= 1.0f)) return sg_fail("material.out_of_range", "p0 is shine, 0 to 1");
    SG_APPEND(r->materials, r->material_count, *m);
    return r->material_count;
}

// --- frame ---

// Whether everything a draw refers to exists.
static bool known(const SgRenderer *r, const SgDrawMesh *d, size_t joint_count) {
    return d->mesh - 1 < r->mesh_count && d->material - 1 < r->material_count
        && (size_t)d->first_joint + r->meshes[d->mesh - 1].joint_count <= joint_count;
}

static void push_model(const SgRenderer *r, SDL_GPUCommandBuffer *cmd, const SgDrawMesh *d) {
    float x = d->rot_x, y = d->rot_y, z = d->rot_z, w = d->rot_w, s = d->scale;
    SgModel m = {
        .model = {
            s * (1 - 2 * (y * y + z * z)), s * 2 * (x * y + z * w), s * 2 * (x * z - y * w), 0,
            s * 2 * (x * y - z * w), s * (1 - 2 * (x * x + z * z)), s * 2 * (y * z + x * w), 0,
            s * 2 * (x * z + y * w), s * 2 * (y * z - x * w), s * (1 - 2 * (x * x + y * y)), 0,
            d->pos_x, d->pos_y, d->pos_z, 1,
        },
        .first_joint = d->first_joint,
        .skinned = r->meshes[d->mesh - 1].joint_count != 0,
    };
    SDL_PushGPUVertexUniformData(cmd, 1, &m, sizeof(m));
}

static SDL_GPUTextureSamplerBinding base_texture(const SgRenderer *r, const SgDrawMesh *d) {
    const SgMaterialDesc *m = &r->materials[d->material - 1];
    return (SDL_GPUTextureSamplerBinding){ r->textures[m->tex[0]].gpu, m->flags & SG_MAT_NEAREST ? r->nearest : r->linear };
}

static void bind_mesh(SDL_GPURenderPass *pass, const SgMesh *mesh) {
    SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ mesh->vertices, 0 }, 1);
    SDL_BindGPUIndexBuffer(pass, &(SDL_GPUBufferBinding){ mesh->indices, 0 }, SDL_GPU_INDEXELEMENTSIZE_32BIT);
}

static void draw_boxes(SgRenderer *r, SDL_GPURenderPass *pass, SDL_GPUGraphicsPipeline *pipeline, size_t count) {
    if (!count) return;
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ r->boxes.buffer, 0 }, 1);
    SDL_DrawGPUPrimitives(pass, 36, (Uint32)count, 0, 0);
}

static void shadow_pass(SgRenderer *r, SDL_GPUCommandBuffer *cmd, const SgFrame *frame, bool first) {
    SgFrame sun = *frame; // the same vertex shaders, seen from the sun
    memcpy(sun.view_proj, frame->sun_view_proj, sizeof(sun.view_proj));
    SDL_PushGPUVertexUniformData(cmd, 0, &sun, sizeof(sun));
    SDL_GPUDepthStencilTargetInfo target = {
        .texture = r->shadow, .clear_depth = 1.0f, .load_op = SDL_GPU_LOADOP_CLEAR,
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE, .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE, .cycle = first,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &target);
    draw_boxes(r, pass, r->box_shadow, r->stats.boxes);
    SDL_BindGPUGraphicsPipeline(pass, r->mesh_shadow);
    SDL_BindGPUVertexStorageBuffers(pass, 0, &r->joints.buffer, 1);
    for (size_t i = 0; i < r->stats.draws; ++i) {
        const SgMesh *mesh = &r->meshes[r->draws[i].mesh - 1];
        push_model(r, cmd, &r->draws[i]);
        bind_mesh(pass, mesh);
        SDL_DrawGPUIndexedPrimitives(pass, mesh->outlined_index_count, 1, 0, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
}

// Panes share one target: the first pass clears it, the last resolves it.
static void scene_pass(SgRenderer *r, SDL_GPUCommandBuffer *cmd, const SgFrame *frame, const SgViewport *pane, bool first, bool last) {
    SDL_PushGPUVertexUniformData(cmd, 0, frame, sizeof(*frame));
    SDL_PushGPUFragmentUniformData(cmd, 0, frame, sizeof(*frame));
    bool resolve = r->hdr_ms && last;
    SDL_GPUColorTargetInfo color = {
        .texture = r->hdr_ms ? r->hdr_ms : r->hdr,
        .clear_color = { 0.0f, 0.0f, 0.0f, 1.0f },
        .load_op = first ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
        .store_op = resolve ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE,
        .resolve_texture = resolve ? r->hdr : NULL,
        .cycle = first,
        .cycle_resolve_texture = resolve,
    };
    SDL_GPUDepthStencilTargetInfo depth = {
        .texture = r->depth, .clear_depth = 1.0f, .load_op = SDL_GPU_LOADOP_CLEAR,
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE, .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_DONT_CARE, .cycle = first,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &color, 1, &depth);
    float x1 = SDL_min(pane->x + pane->w, (float)r->width), y1 = SDL_min(pane->y + pane->h, (float)r->height);
    SDL_Rect clip = { (int)SDL_max(pane->x, 0.0f), (int)SDL_max(pane->y, 0.0f) };
    clip.w = (int)x1 - clip.x;
    clip.h = (int)y1 - clip.y;
    SDL_SetGPUViewport(pass, &(SDL_GPUViewport){ pane->x, pane->y, pane->w, pane->h, 0.0f, 1.0f });
    SDL_SetGPUScissor(pass, &clip);

    SDL_BindGPUGraphicsPipeline(pass, r->sky);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_GPUTextureSamplerBinding shadow = { r->shadow, r->shadow_cmp };
    SDL_BindGPUFragmentSamplers(pass, 0, &shadow, 1);
    draw_boxes(r, pass, r->box, r->stats.boxes);
    SDL_BindGPUGraphicsPipeline(pass, r->lit);
    SDL_BindGPUVertexStorageBuffers(pass, 0, &r->joints.buffer, 1);
    for (size_t i = 0; i < r->stats.draws; ++i) {
        const SgDrawMesh *d = &r->draws[i];
        const SgMesh *mesh = &r->meshes[d->mesh - 1];
        SgSurface surface = { .shine = r->materials[d->material - 1].p[0] };
        SDL_GPUTextureSamplerBinding textures[] = { shadow, base_texture(r, d) };
        push_model(r, cmd, d);
        SDL_PushGPUFragmentUniformData(cmd, 1, &surface, sizeof(surface));
        SDL_BindGPUFragmentSamplers(pass, 0, textures, SDL_arraysize(textures));
        bind_mesh(pass, mesh);
        SDL_DrawGPUIndexedPrimitives(pass, mesh->index_count, 1, 0, 0, 0);
    }
    SDL_BindGPUGraphicsPipeline(pass, r->ink);
    for (size_t i = 0; i < r->stats.draws; ++i) {
        const SgDrawMesh *d = &r->draws[i];
        const SgMesh *mesh = &r->meshes[d->mesh - 1];
        SDL_GPUTextureSamplerBinding base = base_texture(r, d);
        push_model(r, cmd, d);
        SDL_BindGPUFragmentSamplers(pass, 0, &base, 1);
        bind_mesh(pass, mesh);
        SDL_DrawGPUIndexedPrimitives(pass, mesh->outlined_index_count, 1, 0, 0, 0);
    }
    if (r->stats.lines) {
        SDL_BindGPUGraphicsPipeline(pass, r->line);
        SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ r->lines.buffer, 0 }, 1);
        SDL_DrawGPUPrimitives(pass, 2, r->stats.lines, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
}

static void output_pass(SgRenderer *r, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, const SgUiQuad *quads, size_t quad_count) {
    SDL_GPUColorTargetInfo color = {
        .texture = target, .clear_color = { 0.0f, 0.0f, 0.0f, 1.0f }, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &color, 1, NULL);
    if (r->stats.viewports) {
        SDL_BindGPUGraphicsPipeline(pass, r->present);
        SDL_BindGPUFragmentSamplers(pass, 0, &(SDL_GPUTextureSamplerBinding){ r->hdr, r->nearest }, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    }
    if (quad_count) {
        const float screen[4] = { (float)r->width, (float)r->height };
        SDL_BindGPUGraphicsPipeline(pass, r->ui);
        SDL_PushGPUVertexUniformData(cmd, 0, screen, sizeof(screen));
        SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ r->quads.buffer, 0 }, 1);
    }
    // One draw per run of quads that share a texture, which keeps their order.
    for (size_t start = 0, end; start < quad_count; start = end) {
        uint32_t tex = quads[start].tex;
        for (end = start + 1; end < quad_count && quads[end].tex == tex; ++end) {}
        if (tex >= r->texture_count) {
            r->stats.skipped_ui_quads += (uint32_t)(end - start);
            continue;
        }
        const uint32_t batch[4] = { r->textures[tex].srgb };
        SDL_PushGPUFragmentUniformData(cmd, 0, batch, sizeof(batch));
        SDL_BindGPUFragmentSamplers(pass, 0, &(SDL_GPUTextureSamplerBinding){ r->textures[tex].gpu, r->linear }, 1);
        SDL_DrawGPUPrimitives(pass, 6, (Uint32)(end - start), 0, (Uint32)start);
        r->stats.ui_quads += (uint32_t)(end - start);
    }
    SDL_EndGPURenderPass(pass);
}

static bool read_back(SgRenderer *r, SDL_GPUCommandBuffer *cmd) {
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_DownloadFromGPUTexture(
        copy, &(SDL_GPUTextureRegion){ .texture = r->offscreen, .w = r->width, .h = r->height, .d = 1 },
        &(SDL_GPUTextureTransferInfo){ .transfer_buffer = r->readback });
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!fence) return false;
    SDL_WaitForGPUFences(r->gpu, true, &fence, 1);
    SDL_ReleaseGPUFence(r->gpu, fence);
    const void *mapped = SDL_MapGPUTransferBuffer(r->gpu, r->readback, false);
    if (!mapped) return false;
    memcpy(r->pixels, mapped, (size_t)r->width * r->height * 4);
    SDL_UnmapGPUTransferBuffer(r->gpu, r->readback);
    return true;
}

static bool usable(const SgRenderer *r, const SgViewport *v) {
    const SgCamera *c = &v->camera;
    float d[3] = { c->eye_x - c->target_x, c->eye_y - c->target_y, c->eye_z - c->target_z };
    float reach = v3_dot(d, d); // NaN or infinite when any of them is
    return reach > 1e-8f && reach < 1e12f && c->fov_deg > 0.0f && c->fov_deg < 180.0f
        && v->w >= 1.0f && v->h >= 1.0f && v->w <= 16384.0f && v->h <= 16384.0f
        && v->x < (float)r->width && v->y < (float)r->height && v->x + v->w >= 1.0f && v->y + v->h >= 1.0f;
}

// Makes room for `count` elements in a scratch array that only ever grows.
static bool reserve(void **array, size_t *capacity, size_t count, size_t size) {
    if (count <= *capacity) return true;
    void *grown = realloc(*array, count * size);
    if (!grown) return false;
    *array = grown;
    *capacity = count;
    return true;
}

static SgFrame frame_of(const SgViewport *pane) {
    // Pitched down and turned from straight behind the camera's default +Z.
    float pitch = SG_SUN_PITCH_DEG * SDL_PI_F / 180.0f, yaw = SG_SUN_YAW_DEG * SDL_PI_F / 180.0f;
    float to_sun[3] = { sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch) };
    SgFrame frame = {
        .eye = { pane->camera.eye_x, pane->camera.eye_y, pane->camera.eye_z },
        .viewport = { pane->w, pane->h },
        .sun_dir = { to_sun[0], to_sun[1], to_sun[2] },
        .sun_color = { SG_SUN_ENERGY, SG_SUN_ENERGY, SG_SUN_ENERGY, 1.0f / SG_SHADOW_SIZE },
    };
    for (int i = 0; i < 3; ++i) {
        frame.ambient[i] = srgb_to_linear(SG_AMBIENT[i]) * SG_AMBIENT_ENERGY;
        frame.sky[i] = srgb_to_linear(SG_SKY[i]);
    }
    float texel_m;
    camera_view_proj(&pane->camera, pane->w / pane->h, frame.view_proj);
    sun_view_proj(&pane->camera, to_sun, frame.sun_view_proj, &texel_m);
    frame.sun_dir[3] = texel_m * 2.0f;
    return frame;
}

bool sg_renderer_draw(SgRenderer *r, const SgFrameData *f) {
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->gpu);
    if (!cmd) return sg_fail("gpu.frame_failed", SDL_GetError());
    SDL_GPUTexture *target = r->offscreen;
    if (r->window) {
        uint32_t w = 0, h = 0;
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, r->window, &target, &w, &h)) {
            sg_fail("gpu.frame_failed", SDL_GetError());
            SDL_CancelGPUCommandBuffer(cmd);
            return false;
        }
        if (!target) return SDL_SubmitGPUCommandBuffer(cmd); // minimised: nothing to draw into, not an error
        if ((w != r->width || h != r->height) && !resize_targets(r, w, h)) {
            sg_fail("gpu.frame_failed", SDL_GetError());
            SDL_SubmitGPUCommandBuffer(cmd);
            return false;
        }
    }

    // Everything goes up exactly as Blood laid it out. The mesh shaders always bind the joint buffer, so it has to
    // exist even when nothing is skinned.
    const SDL_GPUBufferUsageFlags vertex = SDL_GPU_BUFFERUSAGE_VERTEX;
    if (!reserve_stream(r, &r->boxes, vertex, f->box_count * sizeof(SgDrawBox))
        || !reserve_stream(r, &r->joints, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, SDL_max(f->joint_count, 1) * sizeof(SgJointMatrix))
        || !reserve_stream(r, &r->lines, vertex, f->line_count * sizeof(SgDebugLine))
        || !reserve_stream(r, &r->quads, vertex, f->ui_count * sizeof(SgUiQuad))
        || !reserve((void **)&r->draws, &r->draw_capacity, f->mesh_count, sizeof(SgDrawMesh))
        || !reserve((void **)&r->panes, &r->pane_capacity, f->viewport_count, sizeof(SgViewport))) {
        sg_fail("gpu.out_of_memory", SDL_GetError());
        SDL_SubmitGPUCommandBuffer(cmd);
        return false;
    }
    SgGpuStats *s = &r->stats;
    *s = (SgGpuStats){ .frames = s->frames + 1, .boxes = (uint32_t)f->box_count, .lines = (uint32_t)f->line_count };
    for (size_t i = 0; i < f->mesh_count; ++i) {
        if (known(r, &f->meshes[i], f->joint_count)) r->draws[s->draws++] = f->meshes[i];
        else s->skipped_draws++;
    }
    for (size_t i = 0; i < f->viewport_count; ++i) {
        if (usable(r, &f->viewports[i])) r->panes[s->viewports++] = f->viewports[i];
        else s->skipped_viewports++;
    }

    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    fill_stream(r, copy, &r->boxes, f->boxes, f->box_count * sizeof(SgDrawBox));
    fill_stream(r, copy, &r->joints, f->joints, f->joint_count * sizeof(SgJointMatrix));
    fill_stream(r, copy, &r->lines, f->lines, f->line_count * sizeof(SgDebugLine));
    fill_stream(r, copy, &r->quads, f->ui_quads, f->ui_count * sizeof(SgUiQuad));
    SDL_EndGPUCopyPass(copy);

    for (uint32_t i = 0; i < s->viewports; ++i) {
        SgFrame frame = frame_of(&r->panes[i]);
        shadow_pass(r, cmd, &frame, i == 0);
        scene_pass(r, cmd, &frame, &r->panes[i], i == 0, i + 1 == s->viewports);
    }
    output_pass(r, cmd, target, f->ui_quads, f->ui_count);
    bool ok = r->window ? SDL_SubmitGPUCommandBuffer(cmd) : read_back(r, cmd);
    return ok || sg_fail("gpu.frame_failed", SDL_GetError());
}

SgGpuStats sg_renderer_stats(const SgRenderer *r) {
    SgGpuStats s = r->stats;
    s.width = r->width;
    s.height = r->height;
    s.msaa = r->samples == SDL_GPU_SAMPLECOUNT_4 ? 4 : 1;
    s.meshes = r->mesh_count;
    s.textures = r->texture_count - 1; // without the white one
    s.materials = r->material_count;
    return s;
}

const uint8_t *sg_renderer_pixels(const SgRenderer *r) { return r->pixels; }
