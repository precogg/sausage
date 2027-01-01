#include "gpu.h"

#include <float.h>
#include <stdlib.h>
#include <string.h>

#define SLOT_BITS 16
#define SLOT_MASK 0xffffu
#define MAX_GENERATION 0x3fffu // keeps ids below SG_SCREEN and out of gpu.Graph's transient range

typedef struct Buffer { SDL_GPUBuffer *gpu; SgBufferDesc desc; } Buffer;
typedef struct Texture { SDL_GPUTexture *gpu; SgTextureDesc desc; uint32_t cycled_in; bool initialized; } Texture;
typedef struct Shader { SDL_GPUShader *gpu; SgShaderDesc desc; } Shader;
// `job` is there until the pipeline is, and `gpu` from then on. One that the driver refused keeps its job, which says why.
typedef struct Pipeline { SDL_GPUGraphicsPipeline *gpu; struct Job *job; SgPipelineDesc desc; SgShaderDesc vertex, fragment; float ms; } Pipeline;

typedef struct Slot {
    uint32_t generation;
    bool alive;
    union { Buffer buffer; Texture texture; SDL_GPUSampler *sampler; Shader shader; Pipeline pipeline; } as;
} Slot;

typedef struct Table { Slot *slots; uint32_t count, alive; } Table;

#define MAX_THREADS 16

typedef enum JobState { JOB_WAITING, JOB_RUNNING, JOB_ENDED } JobState;

// One pipeline to make. It holds copies of all that takes, so that whoever makes it looks at nothing else.
typedef struct Job {
    struct Job *next;  // in the queue
    struct Job *other; // of all jobs, for the owner's thread alone
    JobState state;    // under the lock, as are the results until it is JOB_ENDED
    bool dropped;      // nobody wants it any more; for the owner's thread alone

    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUVertexAttribute attributes[16];
    SDL_GPUVertexBufferDescription buffers[3];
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

#define PNG_CACHE_SLOTS 16
#define PNG_THREADS 2

typedef enum PngState { PNG_EMPTY, PNG_WAITING, PNG_DECODING, PNG_READY } PngState;

typedef struct PngEntry {
    uint64_t hash;
    size_t len;
    uint8_t *png;
    SDL_Surface *surface;
    PngState state;
    uint64_t seq;
} PngEntry;

typedef struct PngPool {
    SDL_Thread *threads[PNG_THREADS];
    uint32_t count;
    SDL_Mutex *lock;
    SDL_Condition *work, *done;
    PngEntry slots[PNG_CACHE_SLOTS];
    uint64_t seq;
    bool quit;
} PngPool;

// What goes into new buffers and textures passes through one transfer buffer that is kept (ADR 0100). A new one for each is slow, as
// SDL has the system give each its own memory and take it back. It is a ring: an upload has its part until its fence says that the
// GPU has read it. What finds no room gets a buffer of its own, so nothing ever waits, and no more than STAGING_BYTES is kept.
// SDL could swap a buffer in use for another one itself (`cycle`), but it keeps all of these for as long as the buffer lives, and
// when it cannot make one more, it says nothing and gives out the one that is in use.
//
// Two pictures of 1024 by 1024 fit: one is written while the GPU reads the other. The ADR has the times for other sizes.
#ifndef STAGING_BYTES
#define STAGING_BYTES (32u << 20)
#endif
#define STAGING_UPLOADS 256u
#define STAGING_ALIGN 512u // of a picture for Direct3D 12, or SDL copies it once more

typedef struct Staging {
    SDL_GPUTransferBuffer *buffer;
    uint32_t next; // where the next upload goes, if there is room up to the oldest one
    struct { SDL_GPUFence *fence; uint32_t at; } under_way[STAGING_UPLOADS]; // `count` from `first` on, the oldest first
    uint32_t first, count;
} Staging;

// So many frames without a window may wait for the GPU. A window's swapchain holds its frames back; without one nothing did, and
// SDL gives each frame that waits its own copy of all that is cycled, until no memory is left and SDL crashes.
#define HEADLESS_FRAMES 3u

// Query slots and labels travel with the submission. Never wait for a slot or reuse one before its fence.
#ifndef __APPLE__
void *sg_clock_open(SDL_GPUCommandBuffer *, Uint32);
void sg_clock_close(void *);
void sg_clock_mark(void *, SDL_GPUCommandBuffer *, Uint32, Uint32);
bool sg_clock_read(void *, Uint32, Uint32, Uint64 *);
enum { SLOTS = 4, PASSES = 128, MARKS = PASSES + 1 };
typedef struct {
    SDL_GPUFence *fence;
    Uint32 first, count, frame;
    Uint8 labels[PASSES][24];
} Sample;
typedef struct {
    void *pool;
    Sample slots[SLOTS];
    SgTiming last[PASSES];
    Uint32 count, frame;
    Uint32 every;
    bool tried;
} Timings;
#endif

typedef struct Download {
    SDL_GPUTransferBuffer *buffer;
    SDL_GPUFence *fence;
    uint64_t ticket[8], age;
    unsigned state;
} Download;

static SDL_SpinLock session_lock;
static uint64_t last_session;
static void forget_download(SgGpu *g, Download *r);
static void retire_downloads(SgGpu *g, bool frame);

struct SgGpu {
    Download reads[4];
    uint64_t session, bytes, failed, completed, cancelled;
#ifndef __APPLE__
    Timings *timings;
#endif
    SDL_GPUDevice *dev;
    SDL_Window *window;
    SDL_GPUTextureFormat screen_format;
    SDL_GPUTextureFormat stencil_format; // INVALID when the device has none
    uint32_t samples, sample_mask, packed_sample_mask;
    uint32_t driver, shader_format; // SG_DRIVER_* and SG_SHADER_*
    char passed[384]; // why the drivers tried before it are not there; empty when the first one opened
    uint32_t present_mode;
    bool present_mode_waits; // until the pending frame ends
    bool swapchain_broken;   // a frame failed, so it may be gone or keep an image for ever; made anew before the next one
    Table tables[SG_KIND_COUNT];

    Texture screen; // windowed: valid only between begin_screen and submit
    SDL_GPUTexture *private_screen; // owned across Vulkan frames, even when screen.gpu is NULL
    SDL_GPUCommandBuffer *frame_cmd;

    SDL_GPUTransferBuffer *upload;
    size_t upload_capacity;
    Staging staging;
    SDL_GPUFence *headless[HEADLESS_FRAMES]; // of the last frames without a window; the oldest is at `headless_next`, once all are used
    uint32_t headless_next;
    SgGpuStats stats;
    SgWords pushed[2][3]; // of this frame, by stage and slot

    Workers workers;
    PngPool pngs;
    Job *jobs;
    SDL_GPUShader **gone; // released while a job may still need them
    uint32_t gone_count, gone_room;
};

// A device that is gone fails whatever comes next, which has nothing to do with it.
static uint32_t gpu_fail(const char *code) {
    const char *why = SDL_GetError();
    return sg_fail(SDL_strstr(why, "DEVICE_LOST") ? "gpu.device_lost" : code, "%s", why);
}

static void forget_oldest(SgGpu *g);
static void stop_png_pool(SgGpu *g);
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

static const char *FORMAT_NAMES[SG_FMT_COUNT] = { "None", "Rgba8", "Rgba8Srgb", "Rgba16Float", "Depth32", "R8", "Rg8", "Rg11b10Float", "DepthStencil", "Screen", "Rg16Float" };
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
        case SG_FMT_RG16F: return SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT;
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
// (SDL_gpu_vulkan.c at f169bac94, after 3.4.22: its caches of layouts have locks, its counts of references are atomic, and
// the call to the driver is outside of any lock), although its documentation does not promise it. Look again when SDL is
// updated.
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

bool sg_gpu_resize_headless(SgGpu *g, uint32_t width, uint32_t height) {
    if (!g || !g->dev || g->window || width == 0 || height == 0 || width > 16384 || height > 16384)
        return sg_fail("gpu.bad_size", "cannot resize headless screen to %ux%u", width, height);
    if (g->frame_cmd) {
        SDL_SubmitGPUCommandBuffer(g->frame_cmd);
        g->frame_cmd = NULL;
    }
    if (g->screen.desc.width != width || g->screen.desc.height != height) {
        SDL_GPUTexture *next = SDL_CreateGPUTexture(g->dev, &(SDL_GPUTextureCreateInfo){
            .type = SDL_GPU_TEXTURETYPE_2D, .format = g->screen_format, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
            .width = width, .height = height, .layer_count_or_depth = 1, .num_levels = 1,
        });
        if (!next) return sg_fail("gpu.no_screen", "%s", SDL_GetError());
        SDL_ReleaseGPUTexture(g->dev, g->screen.gpu);
        g->screen.gpu = next;
        g->screen.desc.width = width;
        g->screen.desc.height = height;
    }
    g->stats = (SgGpuStats){ 0 };
    return true;
}

// --- device ---

SgGpuCaps sg_gpu_caps(const SgGpu *g) { return (SgGpuCaps){ g->samples, g->sample_mask, g->driver, g->shader_format, g->packed_sample_mask, .max_views = 1 }; }

uint64_t sg_gpu_passed(const SgGpu *g, uint8_t *out, size_t len) {
    const size_t n = SDL_min(SDL_strlen(g->passed), len);
    if (n) SDL_memcpy(out, g->passed, n);
    return n;
}

// The drivers in the order they are tried, with what SDL and SAUSAGE_GPU_DRIVER call them and the code each takes.
static const struct { uint32_t driver; const char *name; const char *also[3]; uint32_t format; SDL_GPUShaderFormat sdl_format; } DRIVERS[] = {
    { SG_DRIVER_VULKAN, "vulkan", { "vk", NULL, NULL }, SG_SHADER_SPIRV, SDL_GPU_SHADERFORMAT_SPIRV },
    { SG_DRIVER_D3D12, "direct3d12", { "d3d12", "dx12", "direct3d" }, SG_SHADER_DXIL, SDL_GPU_SHADERFORMAT_DXIL },
    { SG_DRIVER_METAL, "metal", { "mtl", NULL, NULL }, SG_SHADER_MSL, SDL_GPU_SHADERFORMAT_MSL },
};

// The place in DRIVERS of SAUSAGE_GPU_DRIVER's driver, SDL_arraysize(DRIVERS) when it is not set, or -1 when it is no driver.
static int forced_driver(void) {
    const char *given = SDL_getenv("SAUSAGE_GPU_DRIVER");
    if (!given || !*given) return (int)SDL_arraysize(DRIVERS);
    for (size_t i = 0; i < SDL_arraysize(DRIVERS); ++i) {
        if (SDL_strcasecmp(given, DRIVERS[i].name) == 0) return (int)i;
        for (size_t k = 0; k < SDL_arraysize(DRIVERS[i].also); ++k)
            if (DRIVERS[i].also[k] && SDL_strcasecmp(given, DRIVERS[i].also[k]) == 0) return (int)i;
    }
    return -1;
}

static SDL_GPUDevice *open_driver(size_t i, bool debug) {
    // What was always asked for, so that Vulkan is as it was.
    if (DRIVERS[i].driver == SG_DRIVER_VULKAN) return SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, debug, "vulkan");
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, debug);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, DRIVERS[i].name);
    SDL_SetBooleanProperty(props, DRIVERS[i].format == SG_SHADER_DXIL ? SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXIL_BOOLEAN : SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN, true);
    // bnaga names every varying LOC0, LOC1 and on; SDL's D3D12 would look for TEXCOORD.
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_D3D12_SEMANTIC_NAME_STRING, "LOC");
    SDL_GPUDevice *dev = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    return dev;
}

// Whether the device can be asked about a window at all. The one that SDL's `offscreen` driver makes is seen by nobody and needs
// VK_EXT_headless_surface. The Vulkan loader tells of that when any driver of the machine has it, and hands such a surface to
// the others all the same: NVIDIA's takes it for one of its own and crashes in the first question about it
// (vkGetPhysicalDeviceSurfaceSupportKHR). Mesa has it in all of its drivers. For windows on a screen, SDL has asked the loader
// about each device, which is safe, before it chose one.
static bool can_ask_about_window(SgGpu *g) {
    const char *video = SDL_GetCurrentVideoDriver();
    if (!video || SDL_strcmp(video, "offscreen") != 0) return true;
    const char *info = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(g->dev), SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING, "");
    return g->driver == SG_DRIVER_VULKAN && SDL_strncmp(info, "Mesa", 4) == 0;
}

SgGpu *sg_gpu_create(SDL_Window *window, uint32_t width, uint32_t height, uint32_t shaders) {
    SgGpu *g = calloc(1, sizeof(SgGpu));
    if (g) {
        SDL_LockSpinlock(&session_lock);
        if (last_session != UINT64_MAX) g->session = ++last_session;
        SDL_UnlockSpinlock(&session_lock);
        if (!g->session) { free(g); sg_fail("gpu.no_device", "device identities exhausted"); return NULL; }
    }
    // SAUSAGE_GPU_DEBUG=1 turns on SDL_GPU's own checks, plus the Vulkan validation layers when they are installed.
    const bool debug = SDL_getenv("SAUSAGE_GPU_DEBUG") != NULL;
    const int forced = forced_driver();
    if (forced < 0) {
        sg_fail("gpu.bad_driver", "SAUSAGE_GPU_DRIVER is '%s', which names no driver: vulkan, direct3d12 or metal", SDL_getenv("SAUSAGE_GPU_DRIVER"));
        sg_gpu_destroy(g);
        return NULL;
    }
    // `shaders` 0: not told. Every driver may be tried, and a shader without its code fails as it is made (shader.no_format).
    const bool told = shaders != 0;
    const bool is_forced = forced < (int)SDL_arraysize(DRIVERS);
    if (is_forced && told && !(shaders & (1u << DRIVERS[forced].format))) {
        sg_fail("gpu.no_shaders", "SAUSAGE_GPU_DRIVER is %s, and the shaders have no code for it", DRIVERS[forced].name);
        sg_gpu_destroy(g);
        return NULL;
    }
    for (size_t i = 0; i < SDL_arraysize(DRIVERS) && !g->dev; ++i) {
        if (is_forced ? (int)i != forced : i != 0 && told && !(shaders & (1u << DRIVERS[i].format))) continue;
        g->dev = open_driver(i, debug);
        if (g->dev) { g->driver = DRIVERS[i].driver; g->shader_format = DRIVERS[i].format; break; }
        char why[256];
        SDL_strlcpy(why, SDL_GetError(), sizeof(why));
        // Only a driver that is not on this machine is passed over. One that is there and fails, as when memory runs out
        // or the device is lost, is the answer: another driver would hide it.
        if (is_forced) {
            sg_fail("gpu.no_device", "SAUSAGE_GPU_DRIVER is %s, and it did not open: %s", DRIVERS[i].name, why);
            sg_gpu_destroy(g);
            return NULL;
        }
        if (SDL_GPUSupportsShaderFormats(DRIVERS[i].sdl_format, DRIVERS[i].name)) {
            sg_fail("gpu.no_device", "%s is there and did not open: %s%s%s", DRIVERS[i].name, why, g->passed[0] ? "; before it, " : "", g->passed);
            sg_gpu_destroy(g);
            return NULL;
        }
        const size_t at = SDL_strlen(g->passed);
        SDL_snprintf(g->passed + at, sizeof(g->passed) - at, "%s%s: %s", at ? "; " : "", DRIVERS[i].name, why[0] ? why : "not here");
    }
    if (!g->dev) {
        sg_fail("gpu.no_device", "no driver is here: %s", g->passed);
        sg_gpu_destroy(g);
        return NULL;
    }
    start_workers(g);
    const SDL_GPUTextureFormat packed = SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT;
    if (SDL_GPUTextureSupportsFormat(g->dev, packed, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
        for (uint32_t n = 1; n <= 8; n *= 2)
            if (SDL_GPUTextureSupportsSampleCount(g->dev, packed, sample_count(n))) g->packed_sample_mask |= n;
    }
    g->sample_mask = 1;
    for (uint32_t n = 2; n <= 8; n *= 2)
        if (SDL_GPUTextureSupportsSampleCount(g->dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, sample_count(n))
            && SDL_GPUTextureSupportsSampleCount(g->dev, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, sample_count(n))) g->sample_mask |= n;
    g->samples = g->sample_mask & 4 ? 4 : g->sample_mask & 2 ? 2 : 1;
    // A device has at least one of these, and many have only the second.
    static const SDL_GPUTextureFormat STENCILS[] = { SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT };
    for (size_t i = 0; i < SDL_arraysize(STENCILS) && g->stencil_format == SDL_GPU_TEXTUREFORMAT_INVALID; ++i)
        if (SDL_GPUTextureSupportsFormat(g->dev, STENCILS[i], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) g->stencil_format = STENCILS[i];
    g->screen.desc = (SgTextureDesc){ .width = width, .height = height, .format = SG_FMT_SCREEN, .samples = 1, .usage = SG_TEX_TARGET, .layers = 1 };
    if (window) {
        if (!can_ask_about_window(g)) {
            const char *name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(g->dev), SDL_PROP_GPU_DEVICE_NAME_STRING, "this GPU");
            sg_fail("gpu.unseen_window", "SDL's 'offscreen' video driver gives a window that nobody sees, and the driver of %s cannot draw into one", name);
            sg_gpu_destroy(g);
            return NULL;
        }
        if (!SDL_ClaimWindowForGPUDevice(g->dev, window)) {
            gpu_fail("gpu.no_swapchain");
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
    stop_png_pool(g);
    if (g->dev) {
        stop_workers(g); // what waits is not begun any more; `drop_job` finds the rest as they were left
        for (Job *j = g->jobs; j; j = j->other) j->state = JOB_ENDED;
        if (g->frame_cmd) SDL_SubmitGPUCommandBuffer(g->frame_cmd); // an acquired image cannot be cancelled
        SDL_WaitForGPUIdle(g->dev);
        for (unsigned i = 0; i < 4; ++i) if (g->reads[i].state) forget_download(g, &g->reads[i]);
#ifndef __APPLE__
        if (g->timings) {
            for (unsigned i = 0; i < SLOTS; ++i)
                if (g->timings->slots[i].fence) SDL_ReleaseGPUFence(g->dev, g->timings->slots[i].fence);
            if (g->timings->pool) sg_clock_close(g->timings->pool);
            free(g->timings);
        }
#endif
        for (uint32_t kind = 0; kind < SG_KIND_COUNT; ++kind)
            for (uint32_t i = 0; i < g->tables[kind].count; ++i)
                if (g->tables[kind].slots[i].alive) free_slot(g, kind, &g->tables[kind].slots[i]);
        tidy(g);
        SDL_ReleaseGPUTransferBuffer(g->dev, g->upload);
        while (g->staging.count) forget_oldest(g);
        SDL_ReleaseGPUTransferBuffer(g->dev, g->staging.buffer);
        for (uint32_t i = 0; i < HEADLESS_FRAMES; ++i)
            if (g->headless[i]) SDL_ReleaseGPUFence(g->dev, g->headless[i]);
        SDL_ReleaseGPUTexture(g->dev, g->private_screen);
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

// Makes the swapchain anew.
static bool apply_present_mode(SgGpu *g) {
    g->present_mode_waits = false;
    g->swapchain_broken = !SDL_SetGPUSwapchainParameters(g->dev, g->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, PRESENT_MODES[g->present_mode]);
    return !g->swapchain_broken || sg_fail("window.no_present_mode", "%s", SDL_GetError());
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
    g->present_mode_waits = g->frame_cmd != NULL;
    if (g->present_mode_waits || apply_present_mode(g)) return true;
    g->present_mode = old;
    return false;
}

// --- resources ---

// For one that the GPU has signalled, or when it does nothing any more: SDL takes a fence that is released for its next submit.
static void forget_oldest(SgGpu *g) {
    Staging *s = &g->staging;
    SDL_ReleaseGPUFence(g->dev, s->under_way[s->first].fence);
    s->first = (s->first + 1) % STAGING_UPLOADS;
    s->count--;
}

// Where there is room for `len` bytes in the kept buffer, or STAGING_BYTES when there is none.
static uint32_t staging_room(SgGpu *g, size_t len) {
    Staging *s = &g->staging;
    while (s->count && SDL_QueryGPUFence(g->dev, s->under_way[s->first].fence)) forget_oldest(g);
    if (len > STAGING_BYTES || s->count == STAGING_UPLOADS) return STAGING_BYTES;
    if (!s->count) return 0;
    const uint32_t oldest = s->under_way[s->first].at;
    if (s->next <= oldest) return len <= oldest - s->next ? s->next : STAGING_BYTES;
    if (len <= STAGING_BYTES - s->next) return s->next;
    return len <= oldest ? 0 : STAGING_BYTES;
}

typedef struct Upload { SDL_GPUCommandBuffer *cmd; SDL_GPUTransferBufferLocation from; uint8_t *dst; bool own; } Upload;

// Reserves `len` bytes in the staging ring (or a one-off transfer buffer) and maps `dst` for writing.
static Upload map_upload(SgGpu *g, size_t len) {
    Staging *s = &g->staging;
    Upload u = { 0 };
    const uint32_t at = staging_room(g, len);
    if (at < STAGING_BYTES) {
        if (!s->buffer) s->buffer = SDL_CreateGPUTransferBuffer(g->dev, &(SDL_GPUTransferBufferCreateInfo){ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, STAGING_BYTES, 0 });
        uint8_t *mapped = s->buffer ? SDL_MapGPUTransferBuffer(g->dev, s->buffer, false) : NULL;
        if (mapped) {
            u.dst = mapped + at;
            u.from = (SDL_GPUTransferBufferLocation){ s->buffer, at };
        }
    }
    if (!u.dst) {
        u.own = true;
        u.from.transfer_buffer = SDL_CreateGPUTransferBuffer(g->dev, &(SDL_GPUTransferBufferCreateInfo){ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, (Uint32)len, 0 });
        u.dst = u.from.transfer_buffer ? SDL_MapGPUTransferBuffer(g->dev, u.from.transfer_buffer, false) : NULL;
    }
    if (!u.dst && u.own) {
        SDL_ReleaseGPUTransferBuffer(g->dev, u.from.transfer_buffer);
        u.from.transfer_buffer = NULL;
    }
    return u;
}

static bool unmap_and_acquire(SgGpu *g, Upload *u) {
    SDL_UnmapGPUTransferBuffer(g->dev, u->from.transfer_buffer);
    u->dst = NULL;
    u->cmd = SDL_AcquireGPUCommandBuffer(g->dev);
    if (!u->cmd && u->own) SDL_ReleaseGPUTransferBuffer(g->dev, u->from.transfer_buffer);
    return u->cmd != NULL;
}

static Upload begin_upload(SgGpu *g, const void *data, size_t len) {
    Upload u = map_upload(g, len);
    if (u.dst) {
        memcpy(u.dst, data, len);
        unmap_and_acquire(g, &u);
    }
    return u;
}

static bool end_upload(SgGpu *g, const Upload *u, size_t len) {
    if (u->own) {
        const bool ran = SDL_SubmitGPUCommandBuffer(u->cmd);
        SDL_ReleaseGPUTransferBuffer(g->dev, u->from.transfer_buffer); // SDL keeps it until the GPU has read it
        return ran;
    }
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(u->cmd);
    if (!fence) return false; // the caller lets go of what this was for, so nobody minds what the GPU may still read here
    Staging *s = &g->staging;
    const uint32_t i = (s->first + s->count++) % STAGING_UPLOADS;
    s->under_way[i].fence = fence;
    s->under_way[i].at = u->from.offset;
    s->next = u->from.offset + ((uint32_t)len + STAGING_ALIGN - 1) / STAGING_ALIGN * STAGING_ALIGN;
    return true;
}

uint32_t sg_gpu_buffer(SgGpu *g, const SgBufferDesc *d, const uint8_t *data, size_t len) {
    if (!d->bytes || len > d->bytes) return sg_fail("gpu.bad_buffer", "%zu bytes of data for a buffer of %u", len, d->bytes);
    SDL_GPUBufferUsageFlags usage = (d->usage & SG_BUF_VERTEX ? SDL_GPU_BUFFERUSAGE_VERTEX : 0)
        | (d->usage & SG_BUF_INDEX ? SDL_GPU_BUFFERUSAGE_INDEX : 0)
        | (d->usage & SG_BUF_STORAGE ? SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ : 0);
    if (!usage) return sg_fail("gpu.bad_buffer", "the buffer has no usage");
    Buffer b = { SDL_CreateGPUBuffer(g->dev, &(SDL_GPUBufferCreateInfo){ usage, d->bytes, 0 }), *d };
    if (!b.gpu) return gpu_fail("gpu.out_of_memory");
    if (len) {
        const Upload u = begin_upload(g, data, len);
        if (!u.cmd) {
            gpu_fail("gpu.out_of_memory");
            SDL_ReleaseGPUBuffer(g->dev, b.gpu);
            return 0;
        }
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(u.cmd);
        SDL_UploadToGPUBuffer(copy, &u.from, &(SDL_GPUBufferRegion){ b.gpu, 0, (Uint32)len }, false);
        SDL_EndGPUCopyPass(copy);
        if (!end_upload(g, &u, len)) {
            gpu_fail("gpu.failed");
            SDL_ReleaseGPUBuffer(g->dev, b.gpu);
            return 0;
        }
    }
    return add_slot(g, SG_BUFFER, (Slot){ .as.buffer = b });
}

static uint32_t create_texture_with_rgb24(SgGpu *g, const SgTextureDesc *d, const uint8_t *rgb, size_t pitch) {
    uint32_t levels = 1;
    if (d->mipmaps)
        for (uint32_t size = SDL_max(d->width, d->height); size > 1; size >>= 1) levels++;
    SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (levels > 1 ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0);
    Texture t = { .desc = *d, .initialized = true };
    t.gpu = SDL_CreateGPUTexture(g->dev, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D, .format = sdl_format(g, d->format), .usage = usage,
        .width = d->width, .height = d->height, .layer_count_or_depth = 1, .num_levels = levels,
        .sample_count = SDL_GPU_SAMPLECOUNT_1,
    });
    if (!t.gpu) return gpu_fail("gpu.out_of_memory");
    const size_t len = (size_t)d->width * d->height * 4;
    Upload u = map_upload(g, len);
    if (!u.dst) {
        gpu_fail("gpu.out_of_memory");
        SDL_ReleaseGPUTexture(g->dev, t.gpu);
        return 0;
    }
    const uint32_t w = d->width, h = d->height;
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t *src = rgb + (size_t)y * pitch;
        uint8_t *out = u.dst + (size_t)y * w * 4;
        for (uint32_t x = 0; x < w; ++x) {
            out[0] = src[0];
            out[1] = src[1];
            out[2] = src[2];
            out[3] = 255;
            src += 3;
            out += 4;
        }
    }
    if (!unmap_and_acquire(g, &u)) {
        gpu_fail("gpu.out_of_memory");
        SDL_ReleaseGPUTexture(g->dev, t.gpu);
        return 0;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(u.cmd);
    SDL_UploadToGPUTexture(
        copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = u.from.transfer_buffer, .offset = u.from.offset },
        &(SDL_GPUTextureRegion){ .texture = t.gpu, .w = w, .h = h, .d = 1 }, false);
    SDL_EndGPUCopyPass(copy);
    if (levels > 1) SDL_GenerateMipmapsForGPUTexture(u.cmd, t.gpu);
    if (!end_upload(g, &u, len)) {
        gpu_fail("gpu.failed");
        SDL_ReleaseGPUTexture(g->dev, t.gpu);
        return 0;
    }
    return add_slot(g, SG_TEXTURE, (Slot){ .as.texture = t });
}

uint32_t sg_gpu_texture(SgGpu *g, const SgTextureDesc *d, const uint8_t *data, size_t len) {
    const bool depth = is_depth(d->format), multisampled = d->samples > 1;
    if (!d->width || !d->height || d->width > 16384 || d->height > 16384)
        return sg_fail("texture.bad_size", "%ux%u is not a texture size", d->width, d->height);
    if (!d->layers) return sg_fail("texture.bad_layers", "a texture has one layer or more");
    if (d->layers > 1) return sg_fail("gpu.no_views", "SDL_GPU cannot draw to %u layers in one pass", d->layers);
    if (d->format == SG_FMT_NONE || d->format == SG_FMT_SCREEN || d->format >= SG_FMT_COUNT) return sg_fail("texture.bad_format", "a texture cannot be %s", format_name(d->format));
    if (!has_samples(g, d->samples)) return sg_fail("texture.bad_format", "%u samples are not supported here", d->samples);
    if (d->format == SG_FMT_RG11B10F && (d->usage & SG_TEX_TARGET) && !(g->packed_sample_mask & d->samples))
        return sg_fail("texture.bad_format", "Rg11b10Float targets do not support %u samples", d->samples);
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
    // Nearly every device has all of these, but SDL promises only some of them as targets.
    if (!depth && usage && !SDL_GPUTextureSupportsFormat(g->dev, sdl_format(g, d->format), SDL_GPU_TEXTURETYPE_2D, usage))
        return sg_fail("texture.bad_format", "this device cannot %s %s", usage & SDL_GPU_TEXTUREUSAGE_COLOR_TARGET ? levels > 1 ? "draw to, or make mipmaps of," : "draw to" : "sample", format_name(d->format));
    Texture t = { .desc = *d, .initialized = len != 0 };
    t.gpu = SDL_CreateGPUTexture(g->dev, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D, .format = sdl_format(g, d->format), .usage = usage,
        .width = d->width, .height = d->height, .layer_count_or_depth = 1, .num_levels = levels,
        .sample_count = sample_count(d->samples),
    });
    if (!t.gpu) return gpu_fail("gpu.out_of_memory");
    if (len) {
        const Upload u = begin_upload(g, data, len);
        if (!u.cmd) {
            gpu_fail("gpu.out_of_memory");
            SDL_ReleaseGPUTexture(g->dev, t.gpu);
            return 0;
        }
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(u.cmd);
        SDL_UploadToGPUTexture(
            copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = u.from.transfer_buffer, .offset = u.from.offset },
            &(SDL_GPUTextureRegion){ .texture = t.gpu, .w = d->width, .h = d->height, .d = 1 }, false);
        SDL_EndGPUCopyPass(copy);
        if (levels > 1) SDL_GenerateMipmapsForGPUTexture(u.cmd, t.gpu);
        if (!end_upload(g, &u, len)) {
            gpu_fail("gpu.failed");
            SDL_ReleaseGPUTexture(g->dev, t.gpu);
            return 0;
        }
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
    texture_of(g, id)->initialized = source.initialized;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(g->dev);
    if (!cmd) {
        gpu_fail("gpu.out_of_memory");
        sg_gpu_release(g, SG_TEXTURE, id);
        return 0;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_CopyGPUTextureToTexture(
        copy, &(SDL_GPUTextureLocation){ .texture = source.gpu }, &(SDL_GPUTextureLocation){ .texture = made }, d.width, d.height, 1, false);
    SDL_EndGPUCopyPass(copy);
    if (mipmaps && (d.width > 1 || d.height > 1)) SDL_GenerateMipmapsForGPUTexture(cmd, made);
    if (!SDL_SubmitGPUCommandBuffer(cmd)) {
        gpu_fail("gpu.failed");
        sg_gpu_release(g, SG_TEXTURE, id);
        return 0;
    }
    return id;
}

static uint64_t png_hash(const uint8_t *p, size_t len) {
    uint64_t h = 0xcbf29ce484222325ULL ^ (uint64_t)len;
    size_t i = 0;
    for (; i + 8 <= len; i += 8) {
        uint64_t w;
        memcpy(&w, p + i, 8);
        h = (h ^ w) * 0x9e3779b97f4a7c15ULL;
    }
    for (; i < len; ++i) h = (h ^ p[i]) * 0x100000001b3ULL;
    return h ^ (h >> 33);
}

static int SDLCALL png_work(void *userdata) {
    PngPool *p = userdata;
    SDL_LockMutex(p->lock);
    for (;;) {
        int pick = -1;
        for (;;) {
            if (p->quit) break;
            for (int i = 0; i < PNG_CACHE_SLOTS; ++i) {
                if (p->slots[i].state == PNG_WAITING && (pick < 0 || p->slots[i].seq < p->slots[pick].seq)) pick = i;
            }
            if (pick >= 0) break;
            SDL_WaitCondition(p->work, p->lock);
        }
        if (p->quit) break;
        PngEntry *e = &p->slots[pick];
        e->state = PNG_DECODING;
        uint8_t *data = e->png;
        const size_t len = e->len;
        e->png = NULL;
        SDL_UnlockMutex(p->lock);

        SDL_Surface *surf = SDL_LoadPNG_IO(SDL_IOFromConstMem(data, len), true);
        free(data);
        if (surf && surf->format != SDL_PIXELFORMAT_RGBA32) {
            SDL_Surface *rgba = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_RGBA32);
            SDL_DestroySurface(surf);
            surf = rgba;
        }

        SDL_LockMutex(p->lock);
        e->surface = surf;
        e->state = PNG_READY;
        SDL_BroadcastCondition(p->done);
    }
    SDL_UnlockMutex(p->lock);
    return 0;
}

static bool ensure_png_pool(SgGpu *g) {
    PngPool *p = &g->pngs;
    if (p->lock) return p->count > 0;
    p->lock = SDL_CreateMutex();
    p->work = SDL_CreateCondition();
    p->done = SDL_CreateCondition();
    if (!p->lock || !p->work || !p->done) {
        stop_png_pool(g);
        return false;
    }
    for (int i = 0; i < PNG_THREADS; ++i) {
        SDL_Thread *t = SDL_CreateThread(png_work, "sausage png", p);
        if (t) p->threads[p->count++] = t;
    }
    return p->count > 0;
}

static void stop_png_pool(SgGpu *g) {
    PngPool *p = &g->pngs;
    if (p->count && p->lock) {
        SDL_LockMutex(p->lock);
        p->quit = true;
        SDL_BroadcastCondition(p->work);
        SDL_UnlockMutex(p->lock);
        for (uint32_t i = 0; i < p->count; ++i) SDL_WaitThread(p->threads[i], NULL);
    }
    for (int i = 0; i < PNG_CACHE_SLOTS; ++i) {
        free(p->slots[i].png);
        if (p->slots[i].surface) SDL_DestroySurface(p->slots[i].surface);
    }
    if (p->done) SDL_DestroyCondition(p->done);
    if (p->work) SDL_DestroyCondition(p->work);
    if (p->lock) SDL_DestroyMutex(p->lock);
    *p = (PngPool){ 0 };
}

void sg_gpu_prepare_png(SgGpu *g, const uint8_t *png, size_t len) {
    if (!g || !png || len < 8 || !ensure_png_pool(g)) return;
    const uint64_t hash = png_hash(png, len);
    PngPool *p = &g->pngs;
    SDL_LockMutex(p->lock);
    int slot = -1;
    int evict = -1;
    for (int i = 0; i < PNG_CACHE_SLOTS; ++i) {
        PngEntry *e = &p->slots[i];
        if (e->state != PNG_EMPTY && e->hash == hash && e->len == len) {
            SDL_UnlockMutex(p->lock);
            return;
        }
        if (e->state == PNG_EMPTY && slot < 0) slot = i;
        else if (e->state == PNG_READY && (evict < 0 || e->seq < p->slots[evict].seq)) evict = i;
    }
    if (slot < 0) {
        if (evict < 0) {
            SDL_UnlockMutex(p->lock);
            return;
        }
        slot = evict;
        if (p->slots[slot].surface) SDL_DestroySurface(p->slots[slot].surface);
        p->slots[slot] = (PngEntry){ 0 };
    }
    uint8_t *copy = malloc(len);
    if (!copy) {
        SDL_UnlockMutex(p->lock);
        return;
    }
    memcpy(copy, png, len);
    p->slots[slot] = (PngEntry){ .hash = hash, .len = len, .png = copy, .surface = NULL, .state = PNG_WAITING, .seq = ++p->seq };
    SDL_SignalCondition(p->work);
    SDL_UnlockMutex(p->lock);
}

static SDL_Surface *take_prepared_png(SgGpu *g, const uint8_t *png, size_t len) {
    PngPool *p = &g->pngs;
    if (!p->lock || !png || len < 8) return NULL;
    const uint64_t hash = png_hash(png, len);
    SDL_LockMutex(p->lock);
    int found = -1;
    for (int i = 0; i < PNG_CACHE_SLOTS; ++i) {
        if (p->slots[i].state != PNG_EMPTY && p->slots[i].hash == hash && p->slots[i].len == len) {
            found = i;
            break;
        }
    }
    if (found < 0) {
        SDL_UnlockMutex(p->lock);
        return NULL;
    }
    PngEntry *e = &p->slots[found];
    if (e->state == PNG_WAITING) {
        free(e->png);
        *e = (PngEntry){ 0 };
        SDL_UnlockMutex(p->lock);
        return NULL;
    }
    while (e->state == PNG_DECODING) SDL_WaitCondition(p->done, p->lock);
    SDL_Surface *surf = e->surface;
    *e = (PngEntry){ 0 };
    SDL_UnlockMutex(p->lock);
    return surf;
}

uint32_t sg_gpu_texture_from_png(SgGpu *g, const uint8_t *png, size_t len, bool srgb, bool mipmaps) {
    SDL_Surface *loaded = take_prepared_png(g, png, len);
    if (!loaded) loaded = SDL_LoadPNG_IO(SDL_IOFromConstMem(png, len), true);
    if (!loaded) return sg_fail("texture.bad_png", "%s", SDL_GetError());
    const SgTextureDesc d = {
        (uint32_t)loaded->w, (uint32_t)loaded->h, srgb ? SG_FMT_RGBA8_SRGB : SG_FMT_RGBA8, 1, mipmaps, SG_TEX_SAMPLED, 1,
    };
    if (loaded->format == SDL_PIXELFORMAT_RGBA32 && loaded->pitch == loaded->w * 4) {
        const uint32_t id = sg_gpu_texture(g, &d, loaded->pixels, (size_t)loaded->pitch * d.height);
        SDL_DestroySurface(loaded);
        return id;
    }
    if (loaded->format == SDL_PIXELFORMAT_RGB24) {
        const uint32_t id = create_texture_with_rgb24(g, &d, loaded->pixels, (size_t)loaded->pitch);
        SDL_DestroySurface(loaded);
        return id;
    }
    SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(loaded);
    if (!rgba) return sg_fail("texture.bad_png", "%s", SDL_GetError());
    uint32_t id = 0;
    if (rgba->pitch == rgba->w * 4) id = sg_gpu_texture(g, &d, rgba->pixels, (size_t)rgba->pitch * d.height);
    else sg_fail("texture.bad_png", "SDL padded the rows"); // it never does at 4 bytes a pixel
    SDL_DestroySurface(rgba);
    return id;
}

uint32_t sg_gpu_sampler(SgGpu *g, const SgSamplerDesc *d) {
    if (!(d->max_lod >= 0.0f && d->max_lod <= FLT_MAX)) return sg_fail("gpu.bad_sampler", "max_lod must be finite and non-negative");
    const SDL_GPUSamplerAddressMode wrap = d->repeat ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    const SDL_GPUFilter filter = d->linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
    SDL_GPUSampler *s = SDL_CreateGPUSampler(g->dev, &(SDL_GPUSamplerCreateInfo){
        .min_filter = filter, .mag_filter = filter,
        .mipmap_mode = d->linear ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = wrap, .address_mode_v = wrap, .address_mode_w = wrap,
        .enable_compare = d->compare != 0, .compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
        .max_lod = d->linear ? d->max_lod : 0.0f,
        .enable_anisotropy = d->linear && d->anisotropy > 1, .max_anisotropy = (float)SDL_min(d->anisotropy, 16u),
    });
    return s ? add_slot(g, SG_SAMPLER, (Slot){ .as.sampler = s }) : gpu_fail("gpu.out_of_memory");
}

// The name of the shader's function in each format. packages/gpu/src/device.blood has the same, and the cooker checks that
// bnaga gave it.
static const char *const ENTRIES[SG_SHADER_FORMAT_COUNT] = { "main", "main", "main_" };
static const SDL_GPUShaderFormat SDL_FORMATS[SG_SHADER_FORMAT_COUNT] = { SDL_GPU_SHADERFORMAT_SPIRV, SDL_GPU_SHADERFORMAT_DXIL, SDL_GPU_SHADERFORMAT_MSL };
static const char *const SHADER_FORMAT_NAMES[SG_SHADER_FORMAT_COUNT] = { "SPIR-V", "DXIL", "MSL" };

uint32_t sg_gpu_shader(SgGpu *g, const SgShaderDesc *d, const uint8_t *code, size_t len) {
    const uint32_t SPIRV_MAGIC = 0x07230203;
    const uint32_t format = d->format;
    if (format >= SG_SHADER_FORMAT_COUNT || !(SDL_GetGPUShaderFormats(g->dev) & SDL_FORMATS[format]))
        return sg_fail("shader.bad_code", "the driver takes no %s", format < SG_SHADER_FORMAT_COUNT ? SHADER_FORMAT_NAMES[format] : "such code");
    // Vulkan reads the code as aligned words; Metal's language is text, and is given an end.
    uint32_t *words = len >= 20 && (len % 4 == 0 || format == SG_SHADER_MSL) ? malloc(len + 1) : NULL;
    if (words) {
        memcpy(words, code, len);
        ((uint8_t *)words)[len] = 0;
    }
    const bool fits = words && d->stage <= 1
        && (format == SG_SHADER_SPIRV ? words[0] == SPIRV_MAGIC : format == SG_SHADER_DXIL ? memcmp(words, "DXBC", 4) == 0 : memchr(code, 0, len) == NULL);
    if (!fits) {
        free(words);
        return sg_fail("shader.bad_code", "not %s", SHADER_FORMAT_NAMES[format]);
    }
    if (d->samplers > 16 || d->storage_buffers > (d->stage ? 0 : 2) || d->uniform_buffers > (d->stage ? 2 : 3)) {
        free(words);
        return sg_fail("shader.too_many_resources", "at most 16 textures, 3 vertex or 2 fragment uniform buffers and, in a vertex shader, 2 storage buffers");
    }
    Shader s = { .desc = *d };
    s.gpu = SDL_CreateGPUShader(g->dev, &(SDL_GPUShaderCreateInfo){
        .code = (const Uint8 *)words, .code_size = len, .entrypoint = ENTRIES[format], .format = SDL_FORMATS[format],
        .stage = d->stage ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX,
        .num_samplers = d->samplers, .num_storage_buffers = d->storage_buffers, .num_uniform_buffers = d->uniform_buffers,
    });
    free(words);
    return s.gpu ? add_slot(g, SG_SHADER, (Slot){ .as.shader = s }) : sg_fail("shader.bad_code", "%s", SDL_GetError());
}

uint32_t sg_gpu_pipeline(SgGpu *g, const SgPipelineDesc *d, const SgVertexAttr *attrs, size_t attr_count) {
    if (d->view_mask) return sg_fail("gpu.no_views", "SDL_GPU has no views, and the pipeline is for a view mask of %u", d->view_mask);
    static const struct { SDL_GPUVertexElementFormat format; uint32_t bytes; } FORMATS[] = {
        { SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, 4 }, { SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 8 },
        { SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 12 }, { SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16 },
        { SDL_GPU_VERTEXELEMENTFORMAT_UINT, 4 }, { SDL_GPU_VERTEXELEMENTFORMAT_UINT4, 16 },
        { SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4, 4 }, { SDL_GPU_VERTEXELEMENTFORMAT_USHORT4_NORM, 8 },
        { SDL_GPU_VERTEXELEMENTFORMAT_UINT2, 8 },
    };
    const Slot *vs = find(g, SG_SHADER, d->vertex), *fs = find(g, SG_SHADER, d->fragment);
    if (!vs || !fs || vs->as.shader.desc.stage != 0 || fs->as.shader.desc.stage != 1)
        return sg_fail("pipeline.unknown_shader", "a pipeline needs a live vertex shader and a live fragment shader");
    if (is_depth(d->color) || d->color >= SG_FMT_COUNT || (d->depth != SG_FMT_NONE && !is_depth(d->depth)))
        return sg_fail("pipeline.bad_target", "it cannot draw color to %s with depth in %s", format_name(d->color), format_name(d->depth));
    if (d->color == SG_FMT_NONE && d->depth == SG_FMT_NONE) return sg_fail("pipeline.bad_target", "it draws to nothing");
    if (d->color == SG_FMT_RG11B10F && !(g->packed_sample_mask & d->samples))
        return sg_fail("pipeline.bad_target", "Rg11b10Float targets do not support %u samples", d->samples);
    if (!has_samples(g, d->samples)) return sg_fail("pipeline.bad_target", "%u samples are not supported here", d->samples);
    if (d->topology > 1 || d->cull > 2 || d->blend >= SG_BLEND_COUNT || d->stencil >= SG_STENCIL_COUNT || d->depth_compare >= SG_COMPARE_COUNT) return sg_fail("pipeline.bad_state", "an unknown topology, cull, blend, stencil or compare mode");
    if (d->depth == SG_FMT_DEPTH_STENCIL ? d->samples != 1 || !g->stencil_format : d->stencil != SG_STENCIL_OFF)
        return sg_fail("pipeline.bad_target", "a stencil needs a DepthStencil target of one sample per pixel");

    SDL_GPUVertexAttribute at[16];
    SDL_GPUVertexBufferDescription buffers[3];
    uint32_t slot_of[3] = { 0 }, buffer_count = 0;
    for (uint32_t i = 0; i < 3; ++i) {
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
        if (a->buffer > 2 || a->format >= SDL_arraysize(FORMATS) || a->location > 15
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
            .enable_depth_bias = d->depth_bias_slope != 0.0f || d->depth_bias != 0.0f,
            .depth_bias_constant_factor = d->depth_bias, .depth_bias_slope_factor = d->depth_bias_slope,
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

// A window without a size has lost its images, but SDL's Vulkan forgets to note so and keeps the swapchain. When the driver
// takes that one again, as it may once the window is back in its old size, SDL reads the images that are gone. Asked for a
// swapchain here, it notes that it has none.
static void keep_empty(SgGpu *g) {
    if (g->driver != SG_DRIVER_VULKAN || SDL_GetWindowFlags(g->window) & SDL_WINDOW_HIDDEN) return;
    if (SDL_SetGPUSwapchainParameters(g->dev, g->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, PRESENT_MODES[g->present_mode])) return;
    // The other reason for no image is a lost surface. That one SDL has noted, and makes it anew by itself.
    const char *why = SDL_GetError();
    g->swapchain_broken = SDL_strncmp(why, "vk", 2) == 0 && !SDL_strstr(why, "SURFACE_LOST");
}

// Match the swapchain format used by screen pipelines. SDL defers destruction until all submitted users finish.
// Leave cycling off: ordered copies and draws can reuse this one allocation even with several frames in flight.
static bool begin_private_screen(SgGpu *g) {
    if (SDL_GetWindowFlags(g->window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) return true;
    int w, h;
    if (!SDL_GetWindowSizeInPixels(g->window, &w, &h)) return gpu_fail("gpu.frame_failed");
    if (w <= 0 || h <= 0) return true;
    const uint32_t width = (uint32_t)w, height = (uint32_t)h;
    if (!g->private_screen || width != g->screen.desc.width || height != g->screen.desc.height) {
        SDL_GPUTexture *next = SDL_CreateGPUTexture(g->dev, &(SDL_GPUTextureCreateInfo){
            .type = SDL_GPU_TEXTURETYPE_2D, .format = g->screen_format,
            .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = width, .height = height, .layer_count_or_depth = 1, .num_levels = 1,
        });
        if (!next) return gpu_fail("gpu.no_screen");
        SDL_ReleaseGPUTexture(g->dev, g->private_screen);
        g->private_screen = next;
        g->screen.desc.width = width;
        g->screen.desc.height = height;
    }
    g->frame_cmd = SDL_AcquireGPUCommandBuffer(g->dev);
    if (!g->frame_cmd) return gpu_fail("gpu.frame_failed");
    g->screen.gpu = g->private_screen;
    return true;
}

SgScreenSize sg_gpu_begin_screen(SgGpu *g) {
    bool failed = false;
    if (g->window && !g->frame_cmd) {
        g->screen.gpu = NULL;
        uint32_t w = 0, h = 0;
        // SDL asks for the next image even when it could not make a swapchain in place of an old one, and the driver crashes.
        if (g->swapchain_broken && !apply_present_mode(g)) {
            gpu_fail("gpu.frame_failed");
            return (SgScreenSize){ g->screen.desc.width, g->screen.desc.height, false, true };
        }
        if (g->driver == SG_DRIVER_VULKAN) {
            failed = !begin_private_screen(g);
            return (SgScreenSize){ g->screen.desc.width, g->screen.desc.height, g->screen.gpu != NULL, failed };
        }
        g->frame_cmd = SDL_AcquireGPUCommandBuffer(g->dev);
        failed = !g->frame_cmd || !SDL_WaitAndAcquireGPUSwapchainTexture(g->frame_cmd, g->window, &g->screen.gpu, &w, &h);
        g->swapchain_broken = failed;
        if (failed) {
            gpu_fail("gpu.frame_failed");
            if (g->frame_cmd) SDL_CancelGPUCommandBuffer(g->frame_cmd);
            g->frame_cmd = NULL;
        } else if (g->screen.gpu) {
            g->screen.desc.width = w;
            g->screen.desc.height = h;
        } else { // minimised
            SDL_SubmitGPUCommandBuffer(g->frame_cmd);
            g->frame_cmd = NULL;
            keep_empty(g);
        }
    }
    return (SgScreenSize){ g->screen.desc.width, g->screen.desc.height, g->screen.gpu != NULL, failed };
}

static bool in_data(const SgFrame *f, SgWords w) { return (uint64_t)w.at + w.count <= f->data_count; }

// Puts the frame's data where the GPU can copy it from. Without it no pass may run.
static bool stage(SgGpu *g, const SgFrame *f) {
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
    return true;
}

static bool upload(SgGpu *g, SDL_GPUCommandBuffer *cmd, const SgFrame *f) {
    if (!f->write_count) return true;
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
    for (int i = 0; i < 3; ++i) {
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
    for (uint32_t i = 0; i < p->vertex.storage_buffers; ++i) {
        const Buffer *b = buffer_of(g, d->storage[i]);
        if (!b || !(b->desc.usage & SG_BUF_STORAGE)) return "a storage buffer is missing";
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
    for (uint32_t i = 0; i < 3; ++i)
        if (p->desc.strides[i]) SDL_BindGPUVertexBuffers(pass, i, &(SDL_GPUBufferBinding){ buffer_of(g, d->vertices[i])->gpu, 0 }, 1);
    if (p->vertex.storage_buffers) {
        SDL_GPUBuffer *storage[2];
        for (uint32_t i = 0; i < p->vertex.storage_buffers; ++i) storage[i] = buffer_of(g, d->storage[i])->gpu;
        SDL_BindGPUVertexStorageBuffers(pass, 0, storage, p->vertex.storage_buffers);
    }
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
    if (p->view_mask) return "SDL_GPU has no views, and it has a view mask";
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
    // The graph orders all transient accesses on the GPU. Leave those and
    // attachment-only images in place, including the large MSAA color/depth pair.
    if (t->desc.samples > 1 || !(t->desc.usage & SG_TEX_SAMPLED) || (t->desc.usage & SG_TEX_TRANSIENT)) return false;
    if (!overwritten || t == &g->screen || t->cycled_in == g->stats.frames) return false;
    t->cycled_in = g->stats.frames;
    return true;
}

static SDL_GPULoadOp load_op(uint32_t op) {
    return op == SG_LOAD_CLEAR ? SDL_GPU_LOADOP_CLEAR : op == SG_LOAD_LOAD ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE;
}

// The smaller copies of a target follow whatever was drawn into it.
static void refresh_mipmaps(SDL_GPUCommandBuffer *cmd, const Texture *t) {
    if (t && t->desc.mipmaps && t->desc.usage & SG_TEX_SAMPLED && (t->desc.width > 1 || t->desc.height > 1)) SDL_GenerateMipmapsForGPUTexture(cmd, t->gpu);
}

static void set_view(SDL_GPURenderPass *pass, Targets *t, const float *v) {
    if (v[2] > 0.0f && v[3] > 0.0f) {
        SDL_SetGPUViewport(pass, &(SDL_GPUViewport){ v[0], v[1], v[2], v[3], 0.0f, 1.0f });
        int x0 = (int)SDL_max(v[0], 0.0f), y0 = (int)SDL_max(v[1], 0.0f);
        int x1 = (int)SDL_min(v[0] + v[2], (float)t->width), y1 = (int)SDL_min(v[1] + v[3], (float)t->height);
        t->clip = (SDL_Rect){ x0, y0, SDL_max(x1 - x0, 0), SDL_max(y1 - y0, 0) };
    }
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
    const float full[4] = { 0, 0, (float)t.width, (float)t.height };
    const float *base = p->view[2] > 0 && p->view[3] > 0 ? p->view : full;
    const float *current = full;
    bool ok = true;
    for (uint32_t i = 0; i < p->draw_count; ++i) {
        const SgDrawCall *d = &f->draws[p->first_draw + i];
        fault = draw_fault(g, f, &t, d);
        const float *view = d->view[2] > 0 && d->view[3] > 0 ? d->view : base;
        if (view != current && memcmp(view, current, sizeof full) != 0) {
            for (int j = 0; j < 4; ++j)
                if (!(view[j] >= -32768.0f && view[j] <= 32768.0f)) fault = "the view is out of range";
            if (!fault) {
                set_view(pass, &t, view);
                current = view;
            }
        }
        if (!fault) {
            draw(g, cmd, pass, f, &t, d);
            continue;
        }
        g->stats.refused++;
        if (ok) sg_fail("frame.bad_draw", "pass %zu, draw %u: %s", index, i, fault);
        ok = false;
    }
    SDL_EndGPURenderPass(pass);
    if (p->keep_color) refresh_mipmaps(cmd, ct);
    refresh_mipmaps(cmd, rt);
    g->stats.passes++;
    return ok;
}

// Only the acquiring command buffer may write the image, and once acquired it must be submitted.
// The window can change size between graph construction and this last command.
static bool finish_private_screen(SgGpu *g, SDL_GPUCommandBuffer *cmd, bool *empty) {
    SDL_GPUTexture *image = NULL;
    uint32_t w, h;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, g->window, &image, &w, &h))
        return gpu_fail("gpu.frame_failed");
    const uint32_t width = g->screen.desc.width, height = g->screen.desc.height;
    if (!image) {
        *empty = true;
    } else if (width == w && height == h && SDL_GetGPUSwapchainTextureFormat(g->dev, g->window) == g->screen_format) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_CopyGPUTextureToTexture(copy, &(SDL_GPUTextureLocation){ .texture = g->private_screen },
            &(SDL_GPUTextureLocation){ .texture = image }, w, h, 1, false);
        SDL_EndGPUCopyPass(copy);
    } else {
        // Recreating the surface can also switch between SDL's RGBA and BGRA formats.
        SDL_BlitGPUTexture(cmd, &(SDL_GPUBlitInfo){
            .source = { .texture = g->private_screen, .w = width, .h = height },
            .destination = { .texture = image, .w = w, .h = h },
            .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_NEAREST,
        });
    }
    return true;
}

// Reading opts in. Apps that never profile pay no fence or timestamp cost.
uint32_t sg_gpu_timings(SgGpu *g, SgTiming *out, size_t cap, uint32_t every) {
#ifndef __APPLE__
    if (g->driver != SG_DRIVER_VULKAN) return 0;
    if (!every) {
        if (g->timings) g->timings->every = 0;
        return 0;
    }
    if (!g->timings) g->timings = calloc(1, sizeof(Timings));
    if (g->timings) g->timings->every = every;
    if (g->timings && g->timings->count && g->timings->count <= cap) {
        memcpy(out, g->timings->last, g->timings->count * sizeof(*out));
        return g->timings->count;
    }
#endif
    return 0;
}

#ifndef __APPLE__
static Sample *sample_begin(SgGpu *g, SDL_GPUCommandBuffer *cmd, const SgFrame *f) {
    Timings *t = g->timings;
    if (!t) return NULL;
    if (!t->tried) {
        t->tried = true;
        t->pool = sg_clock_open(cmd, SLOTS * MARKS);
    }
    if (!t->pool) return NULL;
    Sample *free_slot = NULL;
    for (unsigned i = 0; i < SLOTS; ++i) {
        Sample *s = &t->slots[i];
        if (s->fence) {
            if (!SDL_QueryGPUFence(g->dev, s->fence)) continue;
            SDL_ReleaseGPUFence(g->dev, s->fence);
            s->fence = NULL;
            Uint64 ns[MARKS];
            if ((!t->count || (Sint32)(s->frame - t->frame) > 0) && sg_clock_read(t->pool, s->first, s->count + 1, ns)) {
                t->frame = s->frame;
                t->count = s->count;
                for (unsigned j = 0; j < s->count; ++j) {
                    t->last[j].frame = s->frame;
                    t->last[j].ms = (float)(ns[j] * 1e-6);
                    memcpy(t->last[j].label, s->labels[j], sizeof(s->labels[j]));
                }
            }
        }
        free_slot = s;
        s->first = i * MARKS;
    }
    if (!t->every || g->stats.frames % t->every) return NULL;
    if (!free_slot || !f->pass_count || f->pass_count > PASSES) return NULL;
    free_slot->frame = g->stats.frames;
    free_slot->count = (Uint32)f->pass_count;
    sg_clock_mark(t->pool, cmd, free_slot->first, free_slot->count + 1);
    return free_slot;
}
#endif

// Waits until there is room for one more frame without a window. What the oldest one used is free again after that.
static bool wait_headless(SgGpu *g) {
    SDL_GPUFence **oldest = &g->headless[g->headless_next];
    if (!*oldest) return true;
    const bool done = SDL_WaitForGPUFences(g->dev, true, oldest, 1);
    SDL_ReleaseGPUFence(g->dev, *oldest);
    *oldest = NULL;
    return done;
}

bool sg_gpu_submit(SgGpu *g, const SgFrame *f) {
    retire_downloads(g, true);
    g->stats = (SgGpuStats){ .frames = g->stats.frames + 1, .data_words = (uint32_t)f->data_count };
    if (!g->window && !wait_headless(g)) return gpu_fail("gpu.frame_failed");
    SDL_GPUCommandBuffer *cmd = g->frame_cmd ? g->frame_cmd : SDL_AcquireGPUCommandBuffer(g->dev);
    if (!cmd) return gpu_fail("gpu.frame_failed");
    memset(g->pushed, 0, sizeof g->pushed);
    if (g->jobs || g->gone_count) tidy(g);
    // SDL does not check its own allocations as it records, and crashes: with no memory for the data, nothing is recorded. The
    // commands are still submitted, as they may have an image of the window.
    const bool staged = stage(g, f);
    bool ok = staged && upload(g, cmd, f);
#ifndef __APPLE__
    Sample *sample = staged ? sample_begin(g, cmd, f) : NULL;
#endif
    for (size_t i = 0; staged && i < f->pass_count; ++i) {
        ok = run_pass(g, cmd, f, i) && ok;
#ifndef __APPLE__
        if (sample) {
            memcpy(sample->labels[i], f->passes[i].label, sizeof(sample->labels[i]));
            sg_clock_mark(g->timings->pool, cmd, sample->first + (Uint32)i + 1, 0);
        }
#endif
    }
    bool empty = false;
    const bool acquired = !g->frame_cmd || !g->private_screen || finish_private_screen(g, cmd, &empty);
    // Even without an image, uploads and offscreen passes belong to this submission.
    bool ran;
#ifndef __APPLE__
    if (sample) { // has the fence for itself. There are only SLOTS of these, so what waits stays bounded
        sample->fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        ran = sample->fence != NULL;
    } else
#endif
    if (!g->window) {
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        ran = fence != NULL;
        if (ran) {
            g->headless[g->headless_next] = fence;
            g->headless_next = (g->headless_next + 1) % HEADLESS_FRAMES;
        }
    } else ran = SDL_SubmitGPUCommandBuffer(cmd);
    if (!ran) ok = gpu_fail("gpu.frame_failed");
    if (!acquired) ok = false;
    if (ok) for (size_t i = 0; i < f->pass_count; ++i) {
        Texture *color = texture_of(g, f->passes[i].color), *resolve = texture_of(g, f->passes[i].resolve);
        if (color) color->initialized = true;
        if (resolve) resolve->initialized = true;
    }
    if (g->frame_cmd) {
        // The image was not shown and is never given back; once all are gone, the wait for one has no end.
        g->swapchain_broken = !ran || !acquired;
        if (ran && empty) keep_empty(g);
        g->frame_cmd = NULL;
        g->screen.gpu = NULL;
        if (g->present_mode_waits) apply_present_mode(g);
    }
    return ok;
}

static void forget_download(SgGpu *g, Download *r) {
    SDL_ReleaseGPUFence(g->dev, r->fence);
    SDL_ReleaseGPUTransferBuffer(g->dev, r->buffer);
    g->bytes -= r->ticket[7] * r->ticket[4];
    r->state = 0;
    r->age = 0;
}

// A false query can also be a driver error (e.g. VK_ERROR_DEVICE_LOST).
// Clear an unrelated SDL error first so that an ordinary pending fence stays pending.
static uint32_t download_state(SgGpu *g, Download *r) {
    SDL_ClearError();
    if (SDL_QueryGPUFence(g->dev, r->fence)) return 1;
    const char *why = SDL_GetError();
    return !*why ? 0 : SDL_strstr(why, "DEVICE_LOST") ? 7 : 10;
}

static void retire_downloads(SgGpu *g, bool frame) {
    for (unsigned i = 0; i < 4; ++i) {
        Download *r = &g->reads[i];
        if (frame && r->state) ++r->age;
        if (r->state == 3 && download_state(g, r)) forget_download(g, r);
    }
}

// See platform.read_wire for operations, layout and status codes.
uint32_t sg_gpu_readback(SgGpu *g, uint32_t op, uint32_t id, uint64_t *w, uint8_t *out, size_t len) {
    retire_downloads(g, false);
    if (op == 3) {
        memset(w, 0, 14 * sizeof(*w));
        w[1] = g->bytes; w[3] = g->failed; w[4] = g->cancelled; w[5] = g->completed;
        for (unsigned i = 0; i < 4; ++i) {
            w[0] += g->reads[i].state != 0;
            w[2] += g->reads[i].state == 3;
            w[6+i] = g->reads[i].age;
            w[10+i] = g->reads[i].state;
        }
        return 0;
    }
    if (!op) {
        Texture *t = texture_of(g, id);
        if (!t || id == SG_SCREEN || !t->initialized || t->desc.samples != 1 || (t->desc.usage & SG_TEX_TRANSIENT)
            || (t->desc.format != SG_FMT_RGBA8 && t->desc.format != SG_FMT_RGBA8_SRGB)) return 4;
        const uint64_t width = t->desc.width, height = t->desc.height, pitch = (width * 4 + 255) / 256 * 256;
        const uint64_t limit = 64 * 1024 * 1024;
        if (!pitch || !height || height > limit / pitch) return 5;
        if (pitch * height > limit - g->bytes) return 6;
        unsigned i = 0;
        while (i < 4 && (g->reads[i].state || g->reads[i].ticket[2] == UINT64_MAX)) ++i;
        if (i == 4) return 6;
        Download *r = &g->reads[i];
        SDL_GPUTransferBuffer *buffer = SDL_CreateGPUTransferBuffer(g->dev, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = (Uint32)(pitch * height) });
        SDL_GPUCommandBuffer *cmd = buffer ? SDL_AcquireGPUCommandBuffer(g->dev) : NULL;
        if (cmd) {
            SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
            SDL_DownloadFromGPUTexture(copy, &(SDL_GPUTextureRegion){ .texture = t->gpu, .w = (Uint32)width, .h = (Uint32)height, .d = 1 },
                &(SDL_GPUTextureTransferInfo){ .transfer_buffer = buffer, .offset = 0, .pixels_per_row = (Uint32)(pitch / 4), .rows_per_layer = (Uint32)height });
            SDL_EndGPUCopyPass(copy);
            r->fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        }
        if (!cmd || !r->fence) {
            if (buffer) SDL_ReleaseGPUTransferBuffer(g->dev, buffer);
            ++g->failed;
            return 10;
        }
        r->buffer = buffer;
        r->state = 1;
        g->bytes += pitch * height;
        uint64_t ticket[] = { g->session, i, r->ticket[2]+1, width, height, t->desc.format, width*height*4, pitch };
        memcpy(r->ticket, ticket, sizeof ticket);
        memcpy(w, ticket, sizeof ticket);
        return 0;
    }
    if (w[1] >= 4) return 3;
    Download *r = &g->reads[w[1]];
    if (!r->state || r->state == 3 || memcmp(w, r->ticket, sizeof r->ticket)) return 3;
    if (op == 2) { ++g->cancelled; r->state = 3; return 0; }
    const uint32_t status = download_state(g, r);
    if (!status) return 0;
    if (status != 1) { ++g->failed; forget_download(g, r); return status; }
    r->state = 2;
    if (len < w[6]) return 1;
    const uint8_t *mapped = SDL_MapGPUTransferBuffer(g->dev, r->buffer, false);
    if (!mapped) { ++g->failed; forget_download(g, r); return 10; }
    const size_t row = (size_t)w[3] * 4;
    for (size_t y = 0; y < w[4]; ++y) memcpy(out + y*row, mapped + y*w[7], row);
    SDL_UnmapGPUTransferBuffer(g->dev, r->buffer);
    forget_download(g, r);
    ++g->completed;
    return 2;
}

size_t sg_gpu_read(SgGpu *g, uint32_t id, uint8_t *out, size_t len) {
    const Texture *t = texture_of(g, id);
    if (id == SG_SCREEN && g->window) return sg_fail("gpu.no_capture", "a window is presentation-only; draw to a texture instead");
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
