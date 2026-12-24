#include "gpu.h"

#include <stdlib.h>
#include <string.h>

#define SLOT_BITS 16
#define SLOT_MASK 0xffffu
#define MAX_GENERATION 0x3fffu // keeps ids below SG_SCREEN and out of gpu.Graph's transient range

typedef struct Buffer { SDL_GPUBuffer *gpu; SgBufferDesc desc; } Buffer;
typedef struct Texture { SDL_GPUTexture *gpu; SgTextureDesc desc; uint32_t cycled_in; } Texture;
typedef struct Shader { SDL_GPUShader *gpu; SgShaderDesc desc; } Shader;
// `job` is there until the pipeline is, and `gpu` from then on. One that the driver refused keeps its job, which says why.
typedef struct Pipeline { SDL_GPUGraphicsPipeline *gpu; struct Job *job; SgPipelineDesc desc; SgShaderDesc vertex, fragment; float ms; } Pipeline;

typedef struct Slot {
    uint32_t generation;
    bool alive;
    union { Buffer buffer; Texture texture; SDL_GPUSampler *sampler; Shader shader; Pipeline pipeline; } as;
} Slot;

typedef struct Table { Slot *slots; uint32_t count, alive; } Table;

#define MAX_THREADS 4

typedef enum JobState { JOB_WAITING, JOB_RUNNING, JOB_ENDED } JobState;

// One pipeline to make. It holds copies of all that takes, so that whoever makes it looks at nothing else.
typedef struct Job {
    struct Job *next;  // in the queue
    struct Job *other; // of all jobs, for the owner's thread alone
    JobState state;    // under the lock, as are the results until it is JOB_ENDED
    bool dropped;      // nobody wants it any more; for the owner's thread alone

    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUVertexAttribute attributes[16];
    SDL_GPUVertexBufferDescription buffers[2];
    SDL_GPUColorTargetDescription color;

    SDL_GPUGraphicsPipeline *made;
    float ms;
    char why[160];
} Job;

typedef struct Workers {
    SDL_Thread *threads[MAX_THREADS];
    uint32_t count;
    SDL_Mutex *lock;
    SDL_Condition *work, *ended;
    Job *first, **end; // waiting
    bool held, quit;
} Workers;

struct SgGpu {
    SDL_GPUDevice *dev;
    SDL_Window *window;
    SDL_GPUTextureFormat screen_format;
    SDL_GPUTextureFormat stencil_format; // INVALID when the device has none
    uint32_t samples, sample_mask;
    uint32_t present_mode;
    bool present_mode_waits; // for the acquired image to be shown
    Table tables[SG_KIND_COUNT];

    Texture screen; // headless: a real texture; windowed: the image acquired by begin_screen
    SDL_GPUCommandBuffer *acquired;

    SDL_GPUTransferBuffer *upload;
    size_t upload_capacity;
    SgGpuStats stats;
    SgWords pushed[2][3]; // of this frame, by stage and slot

    Workers workers;
    Job *jobs;
    SDL_GPUShader **gone; // released while a job may still need them
    uint32_t gone_count, gone_room;
};

static void release_shader(SgGpu *g, SDL_GPUShader *shader);
static void drop_job(SgGpu *g, Job *j);

// --- handles ---

static uint32_t add_slot(SgGpu *g, uint32_t kind, Slot value) {
    Table *t = &g->tables[kind];
    uint32_t i = 0;
    while (i < t->count && (t->slots[i].alive || t->slots[i].generation >= MAX_GENERATION)) i++;
    if (i == t->count) {
        Slot *grown = i < SLOT_MASK ? realloc(t->slots, (i + 1) * sizeof(Slot)) : NULL;
        if (!grown) return 0;
        t->slots = grown;
        t->slots[i].generation = 0;
        t->count++;
    }
    value.generation = t->slots[i].generation + 1;
    value.alive = true;
    t->slots[i] = value;
    t->alive++;
    return value.generation << SLOT_BITS | i;
}

static Slot *find(SgGpu *g, uint32_t kind, uint32_t id) {
    Table *t = &g->tables[kind];
    uint32_t i = id & SLOT_MASK;
    return id && i < t->count && t->slots[i].alive && t->slots[i].generation == id >> SLOT_BITS ? &t->slots[i] : NULL;
}

static Buffer *buffer_of(SgGpu *g, uint32_t id) { Slot *s = find(g, SG_BUFFER, id); return s ? &s->as.buffer : NULL; }
static Texture *texture_of(SgGpu *g, uint32_t id) {
    if (id == SG_SCREEN) return g->screen.gpu ? &g->screen : NULL;
    Slot *s = find(g, SG_TEXTURE, id);
    return s ? &s->as.texture : NULL;
}

static void free_slot(SgGpu *g, uint32_t kind, Slot *s) {
    switch (kind) {
        case SG_BUFFER: SDL_ReleaseGPUBuffer(g->dev, s->as.buffer.gpu); break;
        case SG_TEXTURE: SDL_ReleaseGPUTexture(g->dev, s->as.texture.gpu); break;
        case SG_SAMPLER: SDL_ReleaseGPUSampler(g->dev, s->as.sampler); break;
        case SG_SHADER: release_shader(g, s->as.shader.gpu); break;
        case SG_PIPELINE:
            if (s->as.pipeline.job) drop_job(g, s->as.pipeline.job);
            SDL_ReleaseGPUGraphicsPipeline(g->dev, s->as.pipeline.gpu);
            break;
    }
    s->alive = false;
    g->tables[kind].alive--;
}

void sg_gpu_release(SgGpu *g, uint32_t kind, uint32_t id) {
    Slot *s = kind < SG_KIND_COUNT ? find(g, kind, id) : NULL;
    if (s) free_slot(g, kind, s);
}

bool sg_gpu_replace_texture(SgGpu *g, uint32_t id, uint32_t with) {
    Slot *old = find(g, SG_TEXTURE, id), *new = find(g, SG_TEXTURE, with);
    if (!old || !new || old == new) return sg_fail("texture.unknown", "there is no such texture to replace");
    SDL_ReleaseGPUTexture(g->dev, old->as.texture.gpu); // frames on their way still finish with it
    old->as = new->as;
    new->alive = false;
    g->tables[SG_TEXTURE].alive--;
    return true;
}

// --- formats ---

static const char *FORMAT_NAMES[SG_FMT_COUNT] = { "None", "Rgba8", "Rgba8Srgb", "Rgba16Float", "Depth32", "R8", "Rg8", "Rg11b10Float", "DepthStencil", "Screen" };
static const char *format_name(uint32_t f) { return f < SG_FMT_COUNT ? FORMAT_NAMES[f] : "unknown"; }

static SDL_GPUTextureFormat sdl_format(const SgGpu *g, uint32_t f) {
    switch (f) {
        case SG_FMT_RGBA8: return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        case SG_FMT_RGBA8_SRGB: return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
        case SG_FMT_RGBA16F: return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        case SG_FMT_DEPTH32: return SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        case SG_FMT_R8: return SDL_GPU_TEXTUREFORMAT_R8_UNORM;
        case SG_FMT_RG8: return SDL_GPU_TEXTUREFORMAT_R8G8_UNORM;
        case SG_FMT_RG11B10F: return SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT;
        case SG_FMT_DEPTH_STENCIL: return g->stencil_format;
        case SG_FMT_SCREEN: return g->screen_format;
        default: return SDL_GPU_TEXTUREFORMAT_INVALID;
    }
}

static bool is_depth(uint32_t f) { return f == SG_FMT_DEPTH32 || f == SG_FMT_DEPTH_STENCIL; }
static uint32_t pixel_bytes(uint32_t f) { return f == SG_FMT_RGBA16F ? 8 : f == SG_FMT_R8 ? 1 : f == SG_FMT_RG8 ? 2 : 4; }
static SDL_GPUSampleCount sample_count(uint32_t n) {
    return n == 8 ? SDL_GPU_SAMPLECOUNT_8 : n == 4 ? SDL_GPU_SAMPLECOUNT_4 : n == 2 ? SDL_GPU_SAMPLECOUNT_2 : SDL_GPU_SAMPLECOUNT_1;
}
// 1, 2, 4 and 8 are bits of the mask, and other numbers are not a count.
static bool has_samples(const SgGpu *g, uint32_t n) { return n && !(n & (n - 1)) && (n & g->sample_mask); }

// --- making pipelines ---
//
// The driver can take longer over one than a frame lasts, so threads of our own do it. SDL's Vulkan backend allows that
// (3.4.22, SDL_gpu_vulkan.c: its caches of layouts have locks, its counts of references are atomic, and the call to the
// driver is outside of any lock), although its documentation does not promise it. Look again when SDL is updated.
//
// Only the thread that owns the SgGpu touches the tables. A worker gets a Job and gives it back.

static void make(SgGpu *g, Job *j) {
    const Uint64 start = SDL_GetTicksNS();
    j->made = SDL_CreateGPUGraphicsPipeline(g->dev, &j->info);
    j->ms = (float)((double)(SDL_GetTicksNS() - start) / 1.0e6);
    // SDL keeps an error for each thread.
    if (!j->made) SDL_strlcpy(j->why, SDL_GetError(), sizeof(j->why));
}

static Job *next_job(Workers *w, Job **at) {
    Job *j = *at;
    *at = j->next;
    if (w->end == &j->next) w->end = at;
    j->state = JOB_RUNNING;
    return j;
}

static int SDLCALL work(void *userdata) {
    SgGpu *g = userdata;
    Workers *w = &g->workers;
    SDL_LockMutex(w->lock);
    for (;;) {
        while (!w->quit && (w->held || !w->first)) SDL_WaitCondition(w->work, w->lock);
        if (w->quit) break;
        Job *j = next_job(w, &w->first);
        SDL_UnlockMutex(w->lock);
        make(g, j);
        SDL_LockMutex(w->lock);
        j->state = JOB_ENDED;
        SDL_BroadcastCondition(w->ended);
    }
    SDL_UnlockMutex(w->lock);
    return 0;
}

// With no threads at all, each pipeline is made where it is asked for.
static void start_workers(SgGpu *g) {
    Workers *w = &g->workers;
    w->end = &w->first;
    w->lock = SDL_CreateMutex();
    w->work = SDL_CreateCondition();
    w->ended = SDL_CreateCondition();
    if (!w->lock || !w->work || !w->ended) return;
    // SAUSAGE_PIPELINE_THREADS=0 is for a driver that does not bear them, and for measuring.
    const char *wanted = SDL_getenv("SAUSAGE_PIPELINE_THREADS");
    const int count = wanted ? SDL_clamp(SDL_atoi(wanted), 0, MAX_THREADS) : SDL_clamp(SDL_GetNumLogicalCPUCores() / 2, 1, MAX_THREADS);
    for (int i = 0; i < count; ++i) {
        SDL_Thread *t = SDL_CreateThread(work, "sausage pipelines", g);
        if (t) w->threads[w->count++] = t;
    }
}

static void stop_workers(SgGpu *g) {
    Workers *w = &g->workers;
    if (w->count) {
        SDL_LockMutex(w->lock);
        w->quit = true;
        SDL_BroadcastCondition(w->work);
        SDL_UnlockMutex(w->lock);
        for (uint32_t i = 0; i < w->count; ++i) SDL_WaitThread(w->threads[i], NULL);
    }
    SDL_DestroyCondition(w->ended);
    SDL_DestroyCondition(w->work);
    SDL_DestroyMutex(w->lock);
    *w = (Workers){ 0 };
}

static JobState state_of(SgGpu *g, const Job *j) {
    if (!g->workers.count) return j->state;
    SDL_LockMutex(g->workers.lock);
    const JobState state = j->state;
    SDL_UnlockMutex(g->workers.lock);
    return state;
}

static bool needs_shader(SgGpu *g, const SDL_GPUShader *shader) {
    for (const Job *j = g->jobs; j; j = j->other)
        if ((j->info.vertex_shader == shader || j->info.fragment_shader == shader) && state_of(g, j) != JOB_ENDED) return true;
    return false;
}

// SDL counts a shader as used only from when a pipeline is begun, so one that a job still waits with has to stay.
static void release_shader(SgGpu *g, SDL_GPUShader *shader) {
    if (needs_shader(g, shader)) {
        if (g->gone_count == g->gone_room) {
            const uint32_t room = g->gone_room ? g->gone_room * 2 : 64;
            SDL_GPUShader **grown = realloc(g->gone, room * sizeof(*grown));
            if (!grown) return; // it stays until the device goes
            g->gone = grown;
            g->gone_room = room;
        }
        g->gone[g->gone_count++] = shader;
        return;
    }
    SDL_ReleaseGPUShader(g->dev, shader);
}

static void free_job(SgGpu *g, Job *j) {
    Job **at = &g->jobs;
    while (*at != j) at = &(*at)->other;
    *at = j->other;
    free(j);
}

// Lets go of what was kept for jobs that have ended.
static void tidy(SgGpu *g) {
    for (Job *j = g->jobs, *other; j; j = other) {
        other = j->other;
        if (!j->dropped || state_of(g, j) != JOB_ENDED) continue;
        SDL_ReleaseGPUGraphicsPipeline(g->dev, j->made);
        free_job(g, j);
    }
    uint32_t kept = 0;
    for (uint32_t i = 0; i < g->gone_count; ++i) {
        if (needs_shader(g, g->gone[i])) g->gone[kept++] = g->gone[i];
        else SDL_ReleaseGPUShader(g->dev, g->gone[i]);
    }
    g->gone_count = kept;
}

// Takes it out of the queue, if no thread has it yet. The caller then makes it, or throws it away.
static bool take_back(SgGpu *g, Job *j) {
    Workers *w = &g->workers;
    if (!w->count) return false;
    SDL_LockMutex(w->lock);
    const bool waits = j->state == JOB_WAITING;
    if (waits) {
        Job **at = &w->first;
        while (*at != j) at = &(*at)->next;
        next_job(w, at);
    }
    SDL_UnlockMutex(w->lock);
    return waits;
}

static void drop_job(SgGpu *g, Job *j) {
    j->dropped = true;
    if (take_back(g, j)) j->state = JOB_ENDED; // and it made nothing
    tidy(g);
}

static void start_job(SgGpu *g, Job *j) {
    Workers *w = &g->workers;
    j->other = g->jobs;
    g->jobs = j;
    if (!w->count) {
        make(g, j);
        j->state = JOB_ENDED;
        return;
    }
    SDL_LockMutex(w->lock);
    *w->end = j;
    w->end = &j->next;
    SDL_SignalCondition(w->work);
    SDL_UnlockMutex(w->lock);
}

// Whether the pipeline is there, or was refused. With `wait` it always is: this thread makes one that no other has begun.
static bool settle(SgGpu *g, Pipeline *p, bool wait) {
    Job *j = p->job;
    if (!j) return true;
    Workers *w = &g->workers;
    if (wait && take_back(g, j)) {
        make(g, j);
        j->state = JOB_ENDED;
    } else if (w->count) {
        SDL_LockMutex(w->lock);
        while (wait && j->state != JOB_ENDED) SDL_WaitCondition(w->ended, w->lock);
        const bool ended = j->state == JOB_ENDED;
        SDL_UnlockMutex(w->lock);
        if (!ended) return false;
    }
    p->ms = j->ms;
    if (j->made) {
        p->gpu = j->made;
        p->job = NULL;
        free_job(g, j);
    }
    return true;
}

SgPipelineState sg_gpu_pipeline_state(SgGpu *g, uint32_t id, bool wait) {
    Slot *s = find(g, SG_PIPELINE, id);
    if (!s) {
        sg_fail("pipeline.unknown", "there is no such pipeline");
        return (SgPipelineState){ SG_PIPELINE_REFUSED, 0.0f };
    }
    Pipeline *p = &s->as.pipeline;
    if (!settle(g, p, wait)) return (SgPipelineState){ SG_PIPELINE_PENDING, 0.0f };
    if (g->gone_count) tidy(g);
    if (p->gpu) return (SgPipelineState){ SG_PIPELINE_MADE, p->ms };
    sg_fail("pipeline.failed", "%s", p->job->why);
    return (SgPipelineState){ SG_PIPELINE_REFUSED, p->ms };
}

void sg_gpu_hold_pipelines(SgGpu *g, bool on) {
    Workers *w = &g->workers;
    if (!w->count) return;
    SDL_LockMutex(w->lock);
    w->held = on;
    SDL_BroadcastCondition(w->work);
    SDL_UnlockMutex(w->lock);
}

// --- device ---

SgGpuCaps sg_gpu_caps(const SgGpu *g) { return (SgGpuCaps){ g->samples, g->sample_mask }; }

SgGpu *sg_gpu_create(SDL_Window *window, uint32_t width, uint32_t height) {
    SgGpu *g = calloc(1, sizeof(SgGpu));
    // SAUSAGE_GPU_DEBUG=1 turns on SDL_GPU's own checks, plus the Vulkan validation layers when they are installed.
    g->dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, SDL_getenv("SAUSAGE_GPU_DEBUG") != NULL, "vulkan");
    if (!g->dev) {
        sg_fail("gpu.no_device", "%s", SDL_GetError());
        sg_gpu_destroy(g);
        return NULL;
    }
    start_workers(g);
    g->sample_mask = 1;
    for (uint32_t n = 2; n <= 8; n *= 2)
        if (SDL_GPUTextureSupportsSampleCount(g->dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, sample_count(n))
            && SDL_GPUTextureSupportsSampleCount(g->dev, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, sample_count(n))) g->sample_mask |= n;
    g->samples = g->sample_mask & 4 ? 4 : g->sample_mask & 2 ? 2 : 1;
    // A device has at least one of these, and many have only the second.
    static const SDL_GPUTextureFormat STENCILS[] = { SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT };
    for (size_t i = 0; i < SDL_arraysize(STENCILS) && g->stencil_format == SDL_GPU_TEXTUREFORMAT_INVALID; ++i)
        if (SDL_GPUTextureSupportsFormat(g->dev, STENCILS[i], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) g->stencil_format = STENCILS[i];
    g->screen.desc = (SgTextureDesc){ .width = width, .height = height, .format = SG_FMT_SCREEN, .samples = 1, .usage = SG_TEX_TARGET };
    if (window) {
        if (!SDL_ClaimWindowForGPUDevice(g->dev, window)) {
            sg_fail("gpu.no_swapchain", "%s", SDL_GetError());
            sg_gpu_destroy(g);
            return NULL;
        }
        g->window = window;
        g->screen_format = SDL_GetGPUSwapchainTextureFormat(g->dev, window);
        return g;
    }
    g->screen_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    g->screen.gpu = SDL_CreateGPUTexture(g->dev, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D, .format = g->screen_format, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = width, .height = height, .layer_count_or_depth = 1, .num_levels = 1,
    });
    if (!g->screen.gpu) {
        sg_fail("gpu.no_screen", "%s", SDL_GetError());
        sg_gpu_destroy(g);
        return NULL;
    }
    return g;
}

void sg_gpu_destroy(SgGpu *g) {
    if (!g) return;
    if (g->dev) {
        stop_workers(g); // what waits is not begun any more; `drop_job` finds the rest as they were left
        for (Job *j = g->jobs; j; j = j->other) j->state = JOB_ENDED;
        if (g->acquired) SDL_SubmitGPUCommandBuffer(g->acquired); // an acquired image cannot be cancelled
        SDL_WaitForGPUIdle(g->dev);
        for (uint32_t kind = 0; kind < SG_KIND_COUNT; ++kind)
            for (uint32_t i = 0; i < g->tables[kind].count; ++i)
                if (g->tables[kind].slots[i].alive) free_slot(g, kind, &g->tables[kind].slots[i]);
        tidy(g);
        SDL_ReleaseGPUTransferBuffer(g->dev, g->upload);
        if (g->window) SDL_ReleaseWindowFromGPUDevice(g->dev, g->window);
        else SDL_ReleaseGPUTexture(g->dev, g->screen.gpu);
        SDL_DestroyGPUDevice(g->dev);
    }
    for (uint32_t kind = 0; kind < SG_KIND_COUNT; ++kind) free(g->tables[kind].slots);
    free(g->gone);
    free(g);
}

SgGpuStats sg_gpu_stats(const SgGpu *g) {
    SgGpuStats s = g->stats;
    s.width = g->screen.desc.width;
    s.height = g->screen.desc.height;
    s.samples = g->samples;
    s.buffers = g->tables[SG_BUFFER].alive;
    s.textures = g->tables[SG_TEXTURE].alive;
    s.samplers = g->tables[SG_SAMPLER].alive;
    s.shaders = g->tables[SG_SHADER].alive;
    s.pipelines = g->tables[SG_PIPELINE].alive;
    return s;
}

// --- present mode ---

static const SDL_GPUPresentMode PRESENT_MODES[] = { SDL_GPU_PRESENTMODE_VSYNC, SDL_GPU_PRESENTMODE_MAILBOX, SDL_GPU_PRESENTMODE_IMMEDIATE };

static bool apply_present_mode(SgGpu *g) {
    g->present_mode_waits = false;
    return SDL_SetGPUSwapchainParameters(g->dev, g->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, PRESENT_MODES[g->present_mode])
        || sg_fail("window.no_present_mode", "%s", SDL_GetError());
}

uint32_t sg_gpu_present_mode(const SgGpu *g) { return g->present_mode; }

bool sg_gpu_set_present_mode(SgGpu *g, uint32_t mode) {
    static const char *NAMES[] = { "VSync", "Mailbox", "Immediate" };
    if (!g->window || mode >= SDL_arraysize(PRESENT_MODES)) return false;
    if (mode == g->present_mode) return true;
    if (!SDL_WindowSupportsGPUPresentMode(g->dev, g->window, PRESENT_MODES[mode]))
        return sg_fail("window.no_present_mode", "the driver cannot show frames with %s here, so %s stays", NAMES[mode], NAMES[g->present_mode]);
    const uint32_t old = g->present_mode;
    g->present_mode = mode;
    // This makes a new swapchain, which must not happen while an image of the old one is being drawn to.
    g->present_mode_waits = g->acquired != NULL;
    if (g->present_mode_waits || apply_present_mode(g)) return true;
    g->present_mode = old;
    return false;
}

// --- resources ---

static SDL_GPUTransferBuffer *transfer_with(SgGpu *g, const void *data, size_t len) {
    SDL_GPUTransferBuffer *t = SDL_CreateGPUTransferBuffer(g->dev, &(SDL_GPUTransferBufferCreateInfo){ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, (Uint32)len, 0 });
    void *mapped = t ? SDL_MapGPUTransferBuffer(g->dev, t, false) : NULL;
    if (!mapped) {
        SDL_ReleaseGPUTransferBuffer(g->dev, t);
        return NULL;
    }
    memcpy(mapped, data, len);
    SDL_UnmapGPUTransferBuffer(g->dev, t);
    return t;
}

uint32_t sg_gpu_buffer(SgGpu *g, const SgBufferDesc *d, const uint8_t *data, size_t len) {
    if (!d->bytes || len > d->bytes) return sg_fail("gpu.bad_buffer", "%zu bytes of data for a buffer of %u", len, d->bytes);
    SDL_GPUBufferUsageFlags usage = (d->usage & SG_BUF_VERTEX ? SDL_GPU_BUFFERUSAGE_VERTEX : 0)
        | (d->usage & SG_BUF_INDEX ? SDL_GPU_BUFFERUSAGE_INDEX : 0)
        | (d->usage & SG_BUF_STORAGE ? SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ : 0);
    if (!usage) return sg_fail("gpu.bad_buffer", "the buffer has no usage");
    Buffer b = { SDL_CreateGPUBuffer(g->dev, &(SDL_GPUBufferCreateInfo){ usage, d->bytes, 0 }), *d };
    if (!b.gpu) return sg_fail("gpu.out_of_memory", "%s", SDL_GetError());
    if (len) {
        SDL_GPUTransferBuffer *t = transfer_with(g, data, len);
        SDL_GPUCommandBuffer *cmd = t ? SDL_AcquireGPUCommandBuffer(g->dev) : NULL;
        if (!cmd) {
            SDL_ReleaseGPUTransferBuffer(g->dev, t);
            SDL_ReleaseGPUBuffer(g->dev, b.gpu);
            return sg_fail("gpu.out_of_memory", "%s", SDL_GetError());
        }
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_UploadToGPUBuffer(copy, &(SDL_GPUTransferBufferLocation){ t, 0 }, &(SDL_GPUBufferRegion){ b.gpu, 0, (Uint32)len }, false);
        SDL_EndGPUCopyPass(copy);
        SDL_SubmitGPUCommandBuffer(cmd);
        SDL_ReleaseGPUTransferBuffer(g->dev, t);
    }
    return add_slot(g, SG_BUFFER, (Slot){ .as.buffer = b });
}

uint32_t sg_gpu_texture(SgGpu *g, const SgTextureDesc *d, const uint8_t *data, size_t len) {
    const bool depth = is_depth(d->format), multisampled = d->samples > 1;
    if (!d->width || !d->height || d->width > 16384 || d->height > 16384)
        return sg_fail("texture.bad_size", "%ux%u is not a texture size", d->width, d->height);
    if (d->format == SG_FMT_NONE || d->format >= SG_FMT_SCREEN) return sg_fail("texture.bad_format", "a texture cannot be %s", format_name(d->format));
    if (!has_samples(g, d->samples)) return sg_fail("texture.bad_format", "%u samples are not supported here", d->samples);
    if (multisampled && (d->usage & SG_TEX_SAMPLED || d->mipmaps || len)) return sg_fail("texture.bad_format", "a multisampled texture can only be drawn to");
    if (!(d->usage & (SG_TEX_SAMPLED | SG_TEX_TARGET))) return sg_fail("texture.bad_format", "the texture has no usage");
    if (d->format == SG_FMT_DEPTH_STENCIL && (multisampled || d->usage & SG_TEX_SAMPLED)) return sg_fail("texture.bad_format", "a stencil has one sample per pixel and cannot be sampled");
    if (d->format == SG_FMT_DEPTH_STENCIL && !g->stencil_format) return sg_fail("texture.bad_format", "this device has no stencil");
    if (depth && (d->mipmaps || len)) return sg_fail("texture.bad_format", "a depth texture starts empty and has no mipmaps");
    const size_t row = (size_t)d->width * pixel_bytes(d->format);
    if (len && len != row * d->height) return sg_fail("texture.bad_size", "%zu bytes for %ux%u %s", len, d->width, d->height, format_name(d->format));

    uint32_t levels = 1;
    if (d->mipmaps)
        for (uint32_t size = SDL_max(d->width, d->height); size > 1; size >>= 1) levels++;
    SDL_GPUTextureUsageFlags usage = d->usage & SG_TEX_SAMPLED ? SDL_GPU_TEXTUREUSAGE_SAMPLER : 0;
    if (depth) usage |= SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    // Mipmaps are made by blitting, which needs the texture to be a target.
    else if (d->usage & SG_TEX_TARGET || levels > 1) usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    Texture t = { .desc = *d };
    t.gpu = SDL_CreateGPUTexture(g->dev, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D, .format = sdl_format(g, d->format), .usage = usage,
        .width = d->width, .height = d->height, .layer_count_or_depth = 1, .num_levels = levels,
        .sample_count = sample_count(d->samples),
    });
    if (!t.gpu) return sg_fail("gpu.out_of_memory", "%s", SDL_GetError());
    if (len) {
        SDL_GPUTransferBuffer *xfer = transfer_with(g, data, len);
        SDL_GPUCommandBuffer *cmd = xfer ? SDL_AcquireGPUCommandBuffer(g->dev) : NULL;
        if (!cmd) {
            SDL_ReleaseGPUTransferBuffer(g->dev, xfer);
            SDL_ReleaseGPUTexture(g->dev, t.gpu);
            return sg_fail("gpu.out_of_memory", "%s", SDL_GetError());
        }
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_UploadToGPUTexture(
            copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = xfer },
            &(SDL_GPUTextureRegion){ .texture = t.gpu, .w = d->width, .h = d->height, .d = 1 }, false);
        SDL_EndGPUCopyPass(copy);
        if (levels > 1) SDL_GenerateMipmapsForGPUTexture(cmd, t.gpu);
        SDL_SubmitGPUCommandBuffer(cmd);
        SDL_ReleaseGPUTransferBuffer(g->dev, xfer);
    }
    return add_slot(g, SG_TEXTURE, (Slot){ .as.texture = t });
}

uint32_t sg_gpu_copy_texture(SgGpu *g, uint32_t from, bool mipmaps) {
    const Slot *s = find(g, SG_TEXTURE, from);
    if (!s) return sg_fail("texture.unknown", "there is no such texture to copy");
    const Texture source = s->as.texture; // the slots may move when one is added
    if (source.desc.samples > 1 || source.desc.format == SG_FMT_DEPTH32) return sg_fail("texture.bad_format", "only a plain picture can be copied");
    SgTextureDesc d = source.desc;
    d.mipmaps = mipmaps;
    d.usage = SG_TEX_SAMPLED;
    const uint32_t id = sg_gpu_texture(g, &d, NULL, 0);
    if (!id) return 0;
    SDL_GPUTexture *made = texture_of(g, id)->gpu;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(g->dev);
    if (!cmd) {
        sg_fail("gpu.out_of_memory", "%s", SDL_GetError());
        sg_gpu_release(g, SG_TEXTURE, id);
        return 0;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_CopyGPUTextureToTexture(
        copy, &(SDL_GPUTextureLocation){ .texture = source.gpu }, &(SDL_GPUTextureLocation){ .texture = made }, d.width, d.height, 1, false);
    SDL_EndGPUCopyPass(copy);
    if (mipmaps && (d.width > 1 || d.height > 1)) SDL_GenerateMipmapsForGPUTexture(cmd, made);
    if (!SDL_SubmitGPUCommandBuffer(cmd)) {
        sg_fail("gpu.failed", "%s", SDL_GetError());
        sg_gpu_release(g, SG_TEXTURE, id);
        return 0;
    }
    return id;
}

uint32_t sg_gpu_texture_from_png(SgGpu *g, const uint8_t *png, size_t len, bool srgb, bool mipmaps) {
    SDL_Surface *loaded = SDL_LoadPNG_IO(SDL_IOFromConstMem(png, len), true);
    SDL_Surface *rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : NULL;
    SDL_DestroySurface(loaded);
    if (!rgba) return sg_fail("texture.bad_png", "%s", SDL_GetError());
    const SgTextureDesc d = {
        (uint32_t)rgba->w, (uint32_t)rgba->h, srgb ? SG_FMT_RGBA8_SRGB : SG_FMT_RGBA8, 1, mipmaps, SG_TEX_SAMPLED,
    };
    uint32_t id = 0;
    if (rgba->pitch == rgba->w * 4) id = sg_gpu_texture(g, &d, rgba->pixels, (size_t)rgba->pitch * d.height);
    else sg_fail("texture.bad_png", "SDL padded the rows"); // it never does at 4 bytes a pixel
    SDL_DestroySurface(rgba);
    return id;
}

uint32_t sg_gpu_sampler(SgGpu *g, const SgSamplerDesc *d) {
    const SDL_GPUSamplerAddressMode wrap = d->repeat ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    const SDL_GPUFilter filter = d->linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
    SDL_GPUSampler *s = SDL_CreateGPUSampler(g->dev, &(SDL_GPUSamplerCreateInfo){
        .min_filter = filter, .mag_filter = filter,
        .mipmap_mode = d->linear ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = wrap, .address_mode_v = wrap, .address_mode_w = wrap,
        .enable_compare = d->compare != 0, .compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
        .max_lod = d->linear ? 16.0f : 0.0f,
        .enable_anisotropy = d->linear && d->anisotropy > 1, .max_anisotropy = (float)SDL_min(d->anisotropy, 16u),
    });
    return s ? add_slot(g, SG_SAMPLER, (Slot){ .as.sampler = s }) : sg_fail("gpu.out_of_memory", "%s", SDL_GetError());
}

uint32_t sg_gpu_shader(SgGpu *g, const SgShaderDesc *d, const uint8_t *code, size_t len) {
    const uint32_t SPIRV_MAGIC = 0x07230203;
    // Vulkan reads the code as aligned words.
    uint32_t *words = len >= 20 && len % 4 == 0 ? malloc(len) : NULL;
    if (words) memcpy(words, code, len);
    if (!words || words[0] != SPIRV_MAGIC || d->stage > 1) {
        free(words);
        return sg_fail("shader.bad_code", "not SPIR-V");
    }
    if (d->samplers > 16 || d->storage_buffers > (d->stage ? 0 : 1) || d->uniform_buffers > (d->stage ? 2 : 3)) {
        free(words);
        return sg_fail("shader.too_many_resources", "at most 16 textures, 3 vertex or 2 fragment uniform buffers and, in a vertex shader, 1 storage buffer");
    }
    Shader s = { .desc = *d };
    s.gpu = SDL_CreateGPUShader(g->dev, &(SDL_GPUShaderCreateInfo){
        .code = (const Uint8 *)words, .code_size = len, .entrypoint = "main", .format = SDL_GPU_SHADERFORMAT_SPIRV,
        .stage = d->stage ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX,
        .num_samplers = d->samplers, .num_storage_buffers = d->storage_buffers, .num_uniform_buffers = d->uniform_buffers,
    });
    free(words);
    return s.gpu ? add_slot(g, SG_SHADER, (Slot){ .as.shader = s }) : sg_fail("shader.bad_code", "%s", SDL_GetError());
}

uint32_t sg_gpu_pipeline(SgGpu *g, const SgPipelineDesc *d, const SgVertexAttr *attrs, size_t attr_count) {
    static const struct { SDL_GPUVertexElementFormat format; uint32_t bytes; } FORMATS[] = {
        { SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, 4 }, { SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 8 },
        { SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 12 }, { SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16 },
        { SDL_GPU_VERTEXELEMENTFORMAT_UINT, 4 }, { SDL_GPU_VERTEXELEMENTFORMAT_UINT4, 16 },
        { SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4, 4 }, { SDL_GPU_VERTEXELEMENTFORMAT_USHORT4_NORM, 8 },
    };
    const Slot *vs = find(g, SG_SHADER, d->vertex), *fs = find(g, SG_SHADER, d->fragment);
    if (!vs || !fs || vs->as.shader.desc.stage != 0 || fs->as.shader.desc.stage != 1)
        return sg_fail("pipeline.unknown_shader", "a pipeline needs a live vertex shader and a live fragment shader");
    if (is_depth(d->color) || d->color >= SG_FMT_COUNT || (d->depth != SG_FMT_NONE && !is_depth(d->depth)))
        return sg_fail("pipeline.bad_target", "it cannot draw color to %s with depth in %s", format_name(d->color), format_name(d->depth));
    if (d->color == SG_FMT_NONE && d->depth == SG_FMT_NONE) return sg_fail("pipeline.bad_target", "it draws to nothing");
    if (!has_samples(g, d->samples)) return sg_fail("pipeline.bad_target", "%u samples are not supported here", d->samples);
    if (d->topology > 1 || d->cull > 2 || d->blend >= SG_BLEND_COUNT || d->stencil >= SG_STENCIL_COUNT || d->depth_compare >= SG_COMPARE_COUNT) return sg_fail("pipeline.bad_state", "an unknown topology, cull, blend, stencil or compare mode");
    if (d->depth == SG_FMT_DEPTH_STENCIL ? d->samples != 1 || !g->stencil_format : d->stencil != SG_STENCIL_OFF)
        return sg_fail("pipeline.bad_target", "a stencil needs a DepthStencil target of one sample per pixel");

    SDL_GPUVertexAttribute at[16];
    SDL_GPUVertexBufferDescription buffers[2];
    uint32_t slot_of[2] = { 0 }, buffer_count = 0;
    for (uint32_t i = 0; i < 2; ++i) {
        if (!d->strides[i]) continue;
        slot_of[i] = i;
        buffers[buffer_count++] = (SDL_GPUVertexBufferDescription){
            .slot = i, .pitch = d->strides[i],
            .input_rate = d->per_instance[i] ? SDL_GPU_VERTEXINPUTRATE_INSTANCE : SDL_GPU_VERTEXINPUTRATE_VERTEX,
        };
    }
    if (attr_count > SDL_arraysize(at)) return sg_fail("pipeline.bad_attribute", "%zu attributes; at most 16", attr_count);
    for (size_t i = 0; i < attr_count; ++i) {
        const SgVertexAttr *a = &attrs[i];
        if (a->buffer > 1 || a->format >= SDL_arraysize(FORMATS) || a->location > 15
            || (uint64_t)a->offset + FORMATS[a->format].bytes > d->strides[a->buffer])
            return sg_fail("pipeline.bad_attribute", "attribute %zu does not fit its vertex buffer's stride", i);
        at[i] = (SDL_GPUVertexAttribute){ a->location, slot_of[a->buffer], FORMATS[a->format].format, a->offset };
    }

    SDL_GPUColorTargetDescription color = { .format = sdl_format(g, d->color) };
    // For the color, then for the alpha: what the fragment and what is there are multiplied by.
    static const SDL_GPUBlendFactor FACTORS[SG_BLEND_COUNT][4] = {
        [SG_BLEND_PREMULTIPLIED] = { SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA },
        [SG_BLEND_ALPHA] = { SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA },
        [SG_BLEND_ADDITIVE] = { SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE },
        [SG_BLEND_MULTIPLY] = { SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE },
        [SG_BLEND_PREMULTIPLIED_ADDITIVE] = { SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE },
    };
    const SDL_GPUBlendFactor *by = FACTORS[d->blend];
    if (d->blend) color.blend_state = (SDL_GPUColorTargetBlendState){
        .enable_blend = true,
        .src_color_blendfactor = by[0], .dst_color_blendfactor = by[1], .src_alpha_blendfactor = by[2], .dst_alpha_blendfactor = by[3],
        .color_blend_op = SDL_GPU_BLENDOP_ADD, .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
    };
    if (d->stencil == SG_STENCIL_PUSH || d->stencil == SG_STENCIL_POP) color.blend_state.enable_color_write_mask = true; // of nothing
    const SDL_GPUStencilOpState stencil = {
        .fail_op = SDL_GPU_STENCILOP_KEEP, .depth_fail_op = SDL_GPU_STENCILOP_KEEP, .compare_op = SDL_GPU_COMPAREOP_EQUAL,
        .pass_op = d->stencil == SG_STENCIL_PUSH ? SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP
            : d->stencil == SG_STENCIL_POP ? SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP : SDL_GPU_STENCILOP_KEEP,
    };
    static const SDL_GPUCompareOp COMPARE[SG_COMPARE_COUNT] = {
        SDL_GPU_COMPAREOP_LESS, SDL_GPU_COMPAREOP_LESS_OR_EQUAL, SDL_GPU_COMPAREOP_GREATER, SDL_GPU_COMPAREOP_GREATER_OR_EQUAL, SDL_GPU_COMPAREOP_ALWAYS,
    };
    static const SDL_GPUCullMode CULL[] = { SDL_GPU_CULLMODE_NONE, SDL_GPU_CULLMODE_BACK, SDL_GPU_CULLMODE_FRONT };
    Job *j = calloc(1, sizeof(Job));
    if (!j) return sg_fail("gpu.out_of_memory", "no memory for a pipeline");
    memcpy(j->attributes, at, attr_count * sizeof(at[0]));
    memcpy(j->buffers, buffers, buffer_count * sizeof(buffers[0]));
    j->color = color;
    j->info = (SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = vs->as.shader.gpu,
        .fragment_shader = fs->as.shader.gpu,
        .vertex_input_state = { j->buffers, buffer_count, j->attributes, (Uint32)attr_count },
        .primitive_type = d->topology ? SDL_GPU_PRIMITIVETYPE_LINELIST : SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {
            .cull_mode = CULL[d->cull], .enable_depth_clip = true,
            .enable_depth_bias = d->depth_bias_slope != 0.0f, .depth_bias_slope_factor = d->depth_bias_slope,
        },
        .multisample_state.sample_count = sample_count(d->samples),
        .depth_stencil_state = {
            .enable_depth_test = d->depth_test != 0, .enable_depth_write = d->depth_write != 0, .compare_op = COMPARE[d->depth_compare],
            .enable_stencil_test = d->stencil != SG_STENCIL_OFF, .front_stencil_state = stencil, .back_stencil_state = stencil,
            .compare_mask = 0xff, .write_mask = 0xff,
        },
        .target_info = {
            .color_target_descriptions = &j->color, .num_color_targets = d->color != SG_FMT_NONE,
            .has_depth_stencil_target = d->depth != SG_FMT_NONE, .depth_stencil_format = sdl_format(g, d->depth),
        },
    };
    const uint32_t id = add_slot(g, SG_PIPELINE, (Slot){ .as.pipeline = { .job = j, .desc = *d, .vertex = vs->as.shader.desc, .fragment = fs->as.shader.desc } });
    if (!id) {
        free(j);
        return sg_fail("gpu.out_of_memory", "there are too many pipelines");
    }
    start_job(g, j);
    return id;
}

// --- frames ---

SgScreenSize sg_gpu_begin_screen(SgGpu *g) {
    if (g->window && !g->acquired) {
        g->screen.gpu = NULL;
        g->acquired = SDL_AcquireGPUCommandBuffer(g->dev);
        uint32_t w = 0, h = 0;
        if (!g->acquired || !SDL_WaitAndAcquireGPUSwapchainTexture(g->acquired, g->window, &g->screen.gpu, &w, &h)) {
            sg_fail("gpu.frame_failed", "%s", SDL_GetError());
            if (g->acquired) SDL_CancelGPUCommandBuffer(g->acquired);
            g->acquired = NULL;
        } else if (g->screen.gpu) {
            g->screen.desc.width = w;
            g->screen.desc.height = h;
        } else { // minimised
            SDL_SubmitGPUCommandBuffer(g->acquired);
            g->acquired = NULL;
        }
    }
    return (SgScreenSize){ g->screen.desc.width, g->screen.desc.height, g->screen.gpu != NULL };
}

static bool in_data(const SgFrame *f, SgWords w) { return (uint64_t)w.at + w.count <= f->data_count; }

static bool upload(SgGpu *g, SDL_GPUCommandBuffer *cmd, const SgFrame *f) {
    if (!f->write_count) return true;
    const size_t bytes = f->data_count * 4;
    if (bytes > g->upload_capacity) {
        SDL_ReleaseGPUTransferBuffer(g->dev, g->upload);
        g->upload_capacity = SDL_max(bytes, g->upload_capacity * 2);
        g->upload = SDL_CreateGPUTransferBuffer(g->dev, &(SDL_GPUTransferBufferCreateInfo){ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, (Uint32)g->upload_capacity, 0 });
        if (!g->upload) g->upload_capacity = 0;
    }
    void *mapped = g->upload ? SDL_MapGPUTransferBuffer(g->dev, g->upload, true) : NULL;
    if (!mapped) return sg_fail("gpu.out_of_memory", "%zu bytes of frame data: %s", bytes, SDL_GetError());
    memcpy(mapped, f->data, bytes);
    SDL_UnmapGPUTransferBuffer(g->dev, g->upload);

    bool ok = true;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    for (size_t i = 0; i < f->write_count; ++i) {
        const SgBufferWrite *w = &f->writes[i];
        const Buffer *b = buffer_of(g, w->buffer);
        if (!w->words.count) continue;
        if (!b || !in_data(f, w->words) || (uint64_t)w->words.count * 4 > b->desc.bytes) {
            sg_fail("frame.bad_write", "write %zu names no buffer or does not fit it", i);
            g->stats.refused++;
            ok = false;
            continue;
        }
        SDL_UploadToGPUBuffer(
            copy, &(SDL_GPUTransferBufferLocation){ g->upload, w->words.at * 4 },
            &(SDL_GPUBufferRegion){ b->gpu, 0, w->words.count * 4 }, true);
    }
    SDL_EndGPUCopyPass(copy);
    return ok;
}

typedef struct Targets { const Texture *color, *depth; uint32_t width, height; SDL_Rect clip; } Targets;

// Whether everything the draw names exists and is big enough, so that nothing it does can reach outside its buffers.
// Index values are the one thing taken on trust: whoever made the index buffer has seen them.
static const char *draw_fault(SgGpu *g, const SgFrame *f, const Targets *t, const SgDrawCall *d) {
    Slot *slot = find(g, SG_PIPELINE, d->pipeline);
    if (!slot) return "unknown pipeline";
    Pipeline *p = &slot->as.pipeline;
    settle(g, p, true);
    if (!p->gpu) return "the driver refused the pipeline";
    if (p->desc.color != (t->color ? t->color->desc.format : SG_FMT_NONE)) return "the pipeline is for another color format";
    if (p->desc.depth != (t->depth ? t->depth->desc.format : SG_FMT_NONE)) return "the pipeline is for another depth format";
    if (p->desc.samples != (t->color ? t->color : t->depth)->desc.samples) return "the pipeline is for another sample count";
    for (int i = 0; i < 2; ++i) {
        if (!p->desc.strides[i]) continue;
        const Buffer *b = buffer_of(g, d->vertices[i]);
        if (!b || !(b->desc.usage & SG_BUF_VERTEX)) return "a vertex buffer is missing";
        uint64_t used = p->desc.per_instance[i] ? (uint64_t)d->first_instance + d->instances
            : d->indices ? 0 : (uint64_t)d->first + d->count;
        if (used * p->desc.strides[i] > b->desc.bytes) return "it reads past the end of a vertex buffer";
    }
    if (d->indices) {
        const Buffer *b = buffer_of(g, d->indices);
        if (!b || !(b->desc.usage & SG_BUF_INDEX)) return "the index buffer is missing";
        if (((uint64_t)d->first + d->count) * 4 > b->desc.bytes) return "it reads past the end of the index buffer";
    }
    if (p->vertex.storage_buffers) {
        const Buffer *b = buffer_of(g, d->storage);
        if (!b || !(b->desc.usage & SG_BUF_STORAGE)) return "the storage buffer is missing";
    }
    for (int vertex = 0; vertex <= 1; ++vertex) {
        uint32_t first = vertex ? d->vertex_first_bind : d->first_bind;
        uint32_t count = vertex ? d->vertex_bind_count : d->bind_count;
        uint32_t needed = vertex ? p->vertex.samplers : p->fragment.samplers;
        if (count < needed || (uint64_t)first + count > f->bind_count) return "the shader needs more textures";
        for (uint32_t i = 0; i < needed; ++i) {
            const SgTextureBind *b = &f->binds[first + i];
            const Texture *tex = texture_of(g, b->texture);
            if (!tex || !(tex->desc.usage & SG_TEX_SAMPLED)) return "a texture is missing or cannot be sampled";
            if (tex == t->color || tex == t->depth) return "it samples the texture it draws to";
            if (!find(g, SG_SAMPLER, b->sampler)) return "a sampler is missing";
        }
    }
    for (uint32_t i = 0; i < 3; ++i) {
        if (i < p->vertex.uniform_buffers && (!d->vertex_data[i].count || !in_data(f, d->vertex_data[i]))) return "vertex shader data is missing";
        if (i < p->fragment.uniform_buffers && (!d->fragment_data[i].count || !in_data(f, d->fragment_data[i]))) return "fragment shader data is missing";
    }
    return NULL;
}

static SDL_Rect intersect(SDL_Rect a, const uint32_t c[4]) {
    if (!c[0] && !c[1] && !c[2] && !c[3]) return a;
    int64_t x0 = SDL_max((int64_t)a.x, (int64_t)c[0]), y0 = SDL_max((int64_t)a.y, (int64_t)c[1]);
    int64_t x1 = SDL_min((int64_t)a.x + a.w, (int64_t)c[0] + c[2]), y1 = SDL_min((int64_t)a.y + a.h, (int64_t)c[1] + c[3]);
    return (SDL_Rect){ (int)x0, (int)y0, (int)SDL_max(x1 - x0, 0), (int)SDL_max(y1 - y0, 0) };
}

// Whether these were the last. They are now.
static bool same_words(SgWords *last, SgWords now) {
    if (last->at == now.at && last->count == now.count) return true;
    *last = now;
    return false;
}

static void draw(SgGpu *g, SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, const SgFrame *f, const Targets *t, const SgDrawCall *d) {
    const Pipeline *p = &find(g, SG_PIPELINE, d->pipeline)->as.pipeline;
    SDL_Rect clip = intersect(t->clip, d->clip);
    if (!d->count || !d->instances || !clip.w || !clip.h) return;
    SDL_BindGPUGraphicsPipeline(pass, p->gpu);
    SDL_SetGPUScissor(pass, &clip);
    if (p->desc.stencil) SDL_SetGPUStencilReference(pass, (Uint8)d->stencil_ref);
    for (uint32_t i = 0; i < 2; ++i)
        if (p->desc.strides[i]) SDL_BindGPUVertexBuffers(pass, i, &(SDL_GPUBufferBinding){ buffer_of(g, d->vertices[i])->gpu, 0 }, 1);
    if (p->vertex.storage_buffers) SDL_BindGPUVertexStorageBuffers(pass, 0, &buffer_of(g, d->storage)->gpu, 1);
    if (p->vertex.samplers) {
        SDL_GPUTextureSamplerBinding binds[16];
        for (uint32_t i = 0; i < p->vertex.samplers; ++i) {
            const SgTextureBind *b = &f->binds[d->vertex_first_bind + i];
            binds[i] = (SDL_GPUTextureSamplerBinding){ texture_of(g, b->texture)->gpu, find(g, SG_SAMPLER, b->sampler)->as.sampler };
        }
        SDL_BindGPUVertexSamplers(pass, 0, binds, p->vertex.samplers);
    }
    if (p->fragment.samplers) {
        SDL_GPUTextureSamplerBinding binds[16];
        for (uint32_t i = 0; i < p->fragment.samplers; ++i) {
            const SgTextureBind *b = &f->binds[d->first_bind + i];
            binds[i] = (SDL_GPUTextureSamplerBinding){ texture_of(g, b->texture)->gpu, find(g, SG_SAMPLER, b->sampler)->as.sampler };
        }
        SDL_BindGPUFragmentSamplers(pass, 0, binds, p->fragment.samplers);
    }
    // What is pushed stays until the next push, and the frame's data does not change: most draws share the large block of slot 0.
    for (uint32_t i = 0; i < p->vertex.uniform_buffers; ++i)
        if (!same_words(&g->pushed[0][i], d->vertex_data[i])) SDL_PushGPUVertexUniformData(cmd, i, f->data + d->vertex_data[i].at, d->vertex_data[i].count * 4);
    for (uint32_t i = 0; i < p->fragment.uniform_buffers; ++i)
        if (!same_words(&g->pushed[1][i], d->fragment_data[i])) SDL_PushGPUFragmentUniformData(cmd, i, f->data + d->fragment_data[i].at, d->fragment_data[i].count * 4);
    if (d->indices) {
        SDL_BindGPUIndexBuffer(pass, &(SDL_GPUBufferBinding){ buffer_of(g, d->indices)->gpu, 0 }, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        SDL_DrawGPUIndexedPrimitives(pass, d->count, d->instances, d->first, 0, d->first_instance);
    } else {
        SDL_DrawGPUPrimitives(pass, d->count, d->instances, d->first, d->first_instance);
    }
    g->stats.draws++;
}

static bool drawable(const Texture *t, bool depth) {
    return t && t->desc.usage & SG_TEX_TARGET && is_depth(t->desc.format) == depth;
}

static const char *pass_fault(SgGpu *g, const SgFrame *f, const SgPassDesc *p) {
    const Texture *color = texture_of(g, p->color), *depth = texture_of(g, p->depth), *resolve = texture_of(g, p->resolve);
    if (!p->color && !p->depth) return "it draws to nothing";
    if ((p->color && !drawable(color, false)) || (p->depth && !drawable(depth, true))) return "a target is missing or cannot be drawn to";
    if (color && depth && (color->desc.width != depth->desc.width || color->desc.height != depth->desc.height || color->desc.samples != depth->desc.samples))
        return "color and depth differ in size or samples";
    if (p->resolve && (!drawable(resolve, false) || !color || color->desc.samples == 1 || resolve->desc.samples != 1 || resolve->desc.format != color->desc.format
                       || resolve->desc.width != color->desc.width || resolve->desc.height != color->desc.height))
        return "color cannot be resolved into that texture";
    if (p->color_load > SG_LOAD_DISCARD || p->depth_load > SG_LOAD_DISCARD) return "unknown load operation";
    if ((uint64_t)p->first_draw + p->draw_count > f->draw_count) return "its draws are out of range";
    for (int i = 0; i < 4; ++i)
        if (!(p->view[i] >= -32768.0f && p->view[i] <= 32768.0f)) return "the view is out of range";
    return NULL;
}

// Lets SDL give the pass fresh memory instead of waiting for the last frame's use of the texture. Once a frame is
// enough: later passes follow in order.
static bool may_cycle(SgGpu *g, Texture *t, bool overwritten) {
    if (!overwritten || t == &g->screen || t->cycled_in == g->stats.frames) return false;
    t->cycled_in = g->stats.frames;
    return true;
}

static SDL_GPULoadOp load_op(uint32_t op) {
    return op == SG_LOAD_CLEAR ? SDL_GPU_LOADOP_CLEAR : op == SG_LOAD_LOAD ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE;
}

static bool run_pass(SgGpu *g, SDL_GPUCommandBuffer *cmd, const SgFrame *f, size_t index) {
    const SgPassDesc *p = &f->passes[index];
    const char *fault = pass_fault(g, f, p);
    if (fault) {
        g->stats.refused++;
        return sg_fail("frame.bad_pass", "pass %zu: %s", index, fault);
    }
    Texture *ct = texture_of(g, p->color), *dt = texture_of(g, p->depth), *rt = texture_of(g, p->resolve);
    SDL_GPUColorTargetInfo color = { 0 };
    if (ct) color = (SDL_GPUColorTargetInfo){
        .texture = ct->gpu, .load_op = load_op(p->color_load),
        .clear_color = { p->clear_color[0], p->clear_color[1], p->clear_color[2], p->clear_color[3] },
        .store_op = rt ? (p->keep_color ? SDL_GPU_STOREOP_RESOLVE_AND_STORE : SDL_GPU_STOREOP_RESOLVE)
                       : (p->keep_color ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE),
        .resolve_texture = rt ? rt->gpu : NULL,
        .cycle = may_cycle(g, ct, p->color_load != SG_LOAD_LOAD),
        .cycle_resolve_texture = rt && may_cycle(g, rt, true),
    };
    SDL_GPUDepthStencilTargetInfo depth = { 0 };
    const bool stencil = dt && dt->desc.format == SG_FMT_DEPTH_STENCIL;
    if (dt) depth = (SDL_GPUDepthStencilTargetInfo){
        .texture = dt->gpu, .clear_depth = p->clear_depth, .load_op = load_op(p->depth_load),
        .store_op = p->keep_depth ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE,
        .stencil_load_op = stencil ? load_op(p->depth_load) : SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = stencil && p->keep_depth ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE,
        .cycle = may_cycle(g, dt, p->depth_load != SG_LOAD_LOAD),
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &color, ct != NULL, dt ? &depth : NULL);
    if (!pass) return sg_fail("frame.bad_pass", "pass %zu: %s", index, SDL_GetError());

    const Texture *size = ct ? ct : dt;
    Targets t = { ct, dt, size->desc.width, size->desc.height, { 0, 0, (int)size->desc.width, (int)size->desc.height } };
    const float *v = p->view;
    if (v[2] > 0.0f && v[3] > 0.0f) {
        SDL_SetGPUViewport(pass, &(SDL_GPUViewport){ v[0], v[1], v[2], v[3], 0.0f, 1.0f });
        int x0 = (int)SDL_max(v[0], 0.0f), y0 = (int)SDL_max(v[1], 0.0f);
        int x1 = (int)SDL_min(v[0] + v[2], (float)t.width), y1 = (int)SDL_min(v[1] + v[3], (float)t.height);
        t.clip = (SDL_Rect){ x0, y0, SDL_max(x1 - x0, 0), SDL_max(y1 - y0, 0) };
    }
    bool ok = true;
    for (uint32_t i = 0; i < p->draw_count; ++i) {
        const SgDrawCall *d = &f->draws[p->first_draw + i];
        fault = draw_fault(g, f, &t, d);
        if (!fault) {
            draw(g, cmd, pass, f, &t, d);
            continue;
        }
        g->stats.refused++;
        if (ok) sg_fail("frame.bad_draw", "pass %zu, draw %u: %s", index, i, fault);
        ok = false;
    }
    SDL_EndGPURenderPass(pass);
    g->stats.passes++;
    return ok;
}

bool sg_gpu_submit(SgGpu *g, const SgFrame *f) {
    g->stats = (SgGpuStats){ .frames = g->stats.frames + 1, .data_words = (uint32_t)f->data_count };
    SDL_GPUCommandBuffer *cmd = g->acquired ? g->acquired : SDL_AcquireGPUCommandBuffer(g->dev);
    if (!cmd) return sg_fail("gpu.frame_failed", "%s", SDL_GetError());
    memset(g->pushed, 0, sizeof g->pushed);
    if (g->jobs || g->gone_count) tidy(g);
    bool ok = upload(g, cmd, f);
    for (size_t i = 0; i < f->pass_count; ++i) ok = run_pass(g, cmd, f, i) && ok;
    if (!SDL_SubmitGPUCommandBuffer(cmd)) ok = sg_fail("gpu.frame_failed", "%s", SDL_GetError());
    if (g->acquired) {
        g->acquired = NULL;
        g->screen.gpu = NULL;
        if (g->present_mode_waits) apply_present_mode(g);
    }
    return ok;
}

size_t sg_gpu_read(SgGpu *g, uint32_t id, uint8_t *out, size_t len) {
    const Texture *t = texture_of(g, id);
    if (id == SG_SCREEN && g->window) return sg_fail("gpu.no_capture", "a window keeps no copy of its frames; draw to a texture instead");
    if (!t || t->desc.samples != 1 || (id != SG_SCREEN && t->desc.format != SG_FMT_RGBA8 && t->desc.format != SG_FMT_RGBA8_SRGB))
        return sg_fail("gpu.no_capture", "only a live Rgba8 texture can be read");
    const size_t bytes = (size_t)t->desc.width * t->desc.height * 4;
    if (len < bytes) return sg_fail("gpu.no_capture", "%zu bytes of room for %zu", len, bytes);
    SDL_GPUTransferBuffer *xfer = SDL_CreateGPUTransferBuffer(g->dev, &(SDL_GPUTransferBufferCreateInfo){ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, (Uint32)bytes, 0 });
    SDL_GPUCommandBuffer *cmd = xfer ? SDL_AcquireGPUCommandBuffer(g->dev) : NULL;
    SDL_GPUFence *fence = NULL;
    if (cmd) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_DownloadFromGPUTexture(
            copy, &(SDL_GPUTextureRegion){ .texture = t->gpu, .w = t->desc.width, .h = t->desc.height, .d = 1 },
            &(SDL_GPUTextureTransferInfo){ .transfer_buffer = xfer });
        SDL_EndGPUCopyPass(copy);
        fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    }
    const void *mapped = NULL;
    if (fence && SDL_WaitForGPUFences(g->dev, true, &fence, 1)) mapped = SDL_MapGPUTransferBuffer(g->dev, xfer, false);
    if (mapped) {
        memcpy(out, mapped, bytes);
        SDL_UnmapGPUTransferBuffer(g->dev, xfer);
    } else {
        sg_fail("gpu.no_capture", "%s", SDL_GetError());
    }
    if (fence) SDL_ReleaseGPUFence(g->dev, fence);
    SDL_ReleaseGPUTransferBuffer(g->dev, xfer);
    return mapped ? bytes : 0;
}
