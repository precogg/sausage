/*
 * What sg_gpu_buffer and sg_gpu_texture put on the GPU while it is busy, and what is left of an upload that fails (ADR 0100, row 3b-2).
 * Also that frames without a window wait for the GPU, and that one without memory for its data runs no pass.
 * Run with bun packages/sdl3/tests/uploads.ts, which gives the size of the kept transfer buffer.
 */
#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

// `assert` that nobody can switch off.
#define CHECK(x) ((x) ? (void)0 : (fprintf(stderr, "%s:%d: %s (%s; SDL: %s)\n", __FILE__, __LINE__, #x, doing, SDL_GetError()), exit(1)))
static const char *doing = "start";

// --- SDL, which counts what gpu.c has of it, and fails when it is told to ---

static int transfers, fences, buffers, textures, commands; // not given back yet
static uint32_t fenced; // so many submits gave a fence
static int calls_left, calls_fail; // so many calls still work, and so many after them do not
static bool failed;
static bool lean(void) {
    if (calls_left > 0) { --calls_left; return false; }
    if (calls_fail <= 0) return false;
    --calls_fail;
    failed = true;
    SDL_SetError("no more of it");
    return true;
}

static SDL_GPUTransferBuffer *make_transfer(SDL_GPUDevice *dev, const SDL_GPUTransferBufferCreateInfo *info) {
    SDL_GPUTransferBuffer *t = lean() ? NULL : SDL_CreateGPUTransferBuffer(dev, info);
    transfers += t != NULL;
    return t;
}
static void free_transfer(SDL_GPUDevice *dev, SDL_GPUTransferBuffer *t) { transfers -= t != NULL; SDL_ReleaseGPUTransferBuffer(dev, t); }
static void *map_transfer(SDL_GPUDevice *dev, SDL_GPUTransferBuffer *t, bool cycle) { return lean() ? NULL : SDL_MapGPUTransferBuffer(dev, t, cycle); }
static SDL_GPUBuffer *make_buffer(SDL_GPUDevice *dev, const SDL_GPUBufferCreateInfo *info) {
    SDL_GPUBuffer *b = lean() ? NULL : SDL_CreateGPUBuffer(dev, info);
    buffers += b != NULL;
    return b;
}
static void free_buffer(SDL_GPUDevice *dev, SDL_GPUBuffer *b) { buffers -= b != NULL; SDL_ReleaseGPUBuffer(dev, b); }
static SDL_GPUTexture *make_texture(SDL_GPUDevice *dev, const SDL_GPUTextureCreateInfo *info) {
    SDL_GPUTexture *t = lean() ? NULL : SDL_CreateGPUTexture(dev, info);
    textures += t != NULL;
    return t;
}
static void free_texture(SDL_GPUDevice *dev, SDL_GPUTexture *t) { textures -= t != NULL; SDL_ReleaseGPUTexture(dev, t); }
static SDL_GPUCommandBuffer *begin_commands(SDL_GPUDevice *dev) {
    SDL_GPUCommandBuffer *cmd = lean() ? NULL : SDL_AcquireGPUCommandBuffer(dev);
    commands += cmd != NULL;
    return cmd;
}
// One that fails runs nothing, as with a driver that has no memory for it.
static bool submit(SDL_GPUCommandBuffer *cmd) {
    --commands;
    if (!lean()) return SDL_SubmitGPUCommandBuffer(cmd);
    SDL_CancelGPUCommandBuffer(cmd);
    return SDL_SetError("no more of it");
}
static SDL_GPUFence *submit_fenced(SDL_GPUCommandBuffer *cmd) {
    --commands;
    if (lean()) {
        SDL_CancelGPUCommandBuffer(cmd);
        SDL_SetError("no more of it");
        return NULL;
    }
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    fences += f != NULL;
    fenced += f != NULL;
    return f;
}
static void free_fence(SDL_GPUDevice *dev, SDL_GPUFence *f) { fences -= f != NULL; SDL_ReleaseGPUFence(dev, f); }

#define SDL_CreateGPUTransferBuffer make_transfer
#define SDL_ReleaseGPUTransferBuffer free_transfer
#define SDL_MapGPUTransferBuffer map_transfer
#define SDL_CreateGPUBuffer make_buffer
#define SDL_ReleaseGPUBuffer free_buffer
#define SDL_CreateGPUTexture make_texture
#define SDL_ReleaseGPUTexture free_texture
#define SDL_AcquireGPUCommandBuffer begin_commands
#define SDL_SubmitGPUCommandBuffer submit
#define SDL_SubmitGPUCommandBufferAndAcquireFence submit_fenced
#define SDL_ReleaseGPUFence free_fence
#include "../csrc/gpu.c"

static bool may_fail;
static char last_code[32];
uint32_t sg_fail(const char *code, const char *fmt, ...) {
    SDL_strlcpy(last_code, code, sizeof(last_code));
    if (may_fail) return 0;
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "%s: ", code);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fprintf(stderr, " (%s)\n", doing);
    exit(1);
}

// --- uploads that know what they hold ---

typedef struct Sent { uint32_t id, bytes, seed; bool picture; } Sent;

#define MOST_BYTES (STAGING_BYTES * 2)
static uint32_t *made, *seen; // of MOST_BYTES

static uint32_t next(uint32_t *seed) {
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    return *seed ^= *seed << 5;
}
static void fill(uint32_t *out, uint32_t bytes, uint32_t seed) {
    uint32_t x = seed * 2654435769u | 1u;
    for (uint32_t i = 0; i < bytes / 4; ++i) out[i] = next(&x);
}

static SgTextureDesc picture_of(uint32_t w, uint32_t h, bool mipmaps) {
    return (SgTextureDesc){ .width = w, .height = h, .format = SG_FMT_RGBA8, .samples = 1, .mipmaps = mipmaps, .usage = SG_TEX_SAMPLED, .layers = 1 };
}
static Sent send_picture(SgGpu *g, uint32_t w, uint32_t h, bool mipmaps, uint32_t seed) {
    Sent s = { .bytes = w * h * 4, .seed = seed, .picture = true };
    CHECK(s.bytes <= MOST_BYTES);
    fill(made, s.bytes, seed);
    const SgTextureDesc d = picture_of(w, h, mipmaps);
    s.id = sg_gpu_texture(g, &d, (const uint8_t *)made, s.bytes);
    return s;
}
static Sent send_buffer(SgGpu *g, uint32_t bytes, uint32_t seed) {
    Sent s = { .bytes = bytes, .seed = seed };
    CHECK(bytes <= MOST_BYTES);
    fill(made, bytes, seed);
    const SgBufferDesc d = { .bytes = bytes, .usage = SG_BUF_STORAGE };
    s.id = sg_gpu_buffer(g, &d, (const uint8_t *)made, bytes);
    return s;
}

static void read_buffer(SgGpu *g, uint32_t id, uint32_t bytes) {
    SDL_GPUTransferBuffer *t = SDL_CreateGPUTransferBuffer(g->dev, &(SDL_GPUTransferBufferCreateInfo){ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes, 0 });
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(g->dev);
    CHECK(t && cmd);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_DownloadFromGPUBuffer(copy, &(SDL_GPUBufferRegion){ buffer_of(g, id)->gpu, 0, bytes }, &(SDL_GPUTransferBufferLocation){ t, 0 });
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    CHECK(fence && SDL_WaitForGPUFences(g->dev, true, &fence, 1));
    const void *mapped = SDL_MapGPUTransferBuffer(g->dev, t, false);
    CHECK(mapped);
    memcpy(seen, mapped, bytes);
    SDL_UnmapGPUTransferBuffer(g->dev, t);
    SDL_ReleaseGPUFence(g->dev, fence);
    SDL_ReleaseGPUTransferBuffer(g->dev, t);
}

// What the GPU has is what was sent. Then it is let go.
static void check_sent(SgGpu *g, const Sent *s) {
    CHECK(s->id);
    if (s->picture) CHECK(sg_gpu_read(g, s->id, (uint8_t *)seen, MOST_BYTES) == s->bytes);
    else read_buffer(g, s->id, s->bytes);
    fill(made, s->bytes, s->seed);
    for (uint32_t i = 0; i < s->bytes / 4; ++i)
        if (seen[i] != made[i]) {
            fprintf(stderr, "%s %u of %u bytes, seed %u: word %u is %08x and not %08x (%s)\n", s->picture ? "picture" : "buffer", s->id, s->bytes, s->seed, i, seen[i], made[i], doing);
            exit(1);
        }
    sg_gpu_release(g, s->picture ? SG_TEXTURE : SG_BUFFER, s->id);
}

// --- a GPU that has much to do, so that uploads wait behind it ---

#define WIDE 2048u
static SDL_GPUTexture *wide[2];
static uint32_t copies; // that take it 100 ms or more

static SDL_GPUCommandBuffer *wide_commands(SgGpu *g, uint32_t times) {
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(g->dev);
    CHECK(cmd);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    for (uint32_t i = 0; i < times; ++i)
        SDL_CopyGPUTextureToTexture(copy, &(SDL_GPUTextureLocation){ .texture = wide[i & 1] }, &(SDL_GPUTextureLocation){ .texture = wide[~i & 1] }, WIDE, WIDE, 1, false);
    SDL_EndGPUCopyPass(copy);
    return cmd;
}
// The fence is for `wait_for`, and not to be let go before: SDL would use it for the next submit while the GPU still has it.
static SDL_GPUFence *copy_wide(SgGpu *g, uint32_t times) {
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(wide_commands(g, times));
    CHECK(fence);
    return fence;
}
static void wait_for(SgGpu *g, SDL_GPUFence *fence) {
    CHECK(SDL_WaitForGPUFences(g->dev, true, &fence, 1));
    SDL_ReleaseGPUFence(g->dev, fence);
}
static void open_wide(SgGpu *g) {
    doing = "keeping the GPU busy";
    for (int i = 0; i < 2; ++i) {
        wide[i] = SDL_CreateGPUTexture(g->dev, &(SDL_GPUTextureCreateInfo){
            .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = WIDE, .height = WIDE, .layer_count_or_depth = 1, .num_levels = 1 });
        CHECK(wide[i]);
    }
    // More and more, until that takes 100 ms. The first ones also wake the GPU up.
    for (copies = 4; copies < 20000; copies *= 2) {
        const uint64_t start = SDL_GetTicksNS();
        SDL_GPUFence *fence = copy_wide(g, copies);
        wait_for(g, fence);
        if (SDL_GetTicksNS() - start > 100000000u) break;
    }
}
static void close_wide(SgGpu *g) {
    for (int i = 0; i < 2; ++i) SDL_ReleaseGPUTexture(g->dev, wide[i]);
}

static void frame(SgGpu *g) {
    const SgPassDesc pass = { .color = SG_SCREEN, .keep_color = 1 };
    const SgFrame f = { .passes = &pass, .pass_count = 1 };
    CHECK(sg_gpu_submit(g, &f));
}

static int held_frames(const SgGpu *g) {
    int n = 0;
    for (uint32_t i = 0; i < HEADLESS_FRAMES; ++i) n += g->headless[i] != NULL;
    return n;
}

// --- the tests ---

#define MOST_SENT 512
static Sent sent[MOST_SENT];

typedef struct Told { uint32_t in_ring, own, most_under_way, turns; } Told;

// Sends `count` things of all sizes in `frames` frames while the GPU is busy, and then looks at each.
static Told send_mixed(SgGpu *g, uint32_t *seed, uint32_t count, uint32_t frames) {
    Told told = { 0 };
    const Staging *s = &g->staging;
    // The first is done soon, and the second is not. So the oldest one that is under way lies in the middle, and what comes after it goes
    // round the end of the buffer, up to that one.
    SDL_GPUFence *soon = copy_wide(g, copies / 16 + 1);
    sent[0] = send_buffer(g, STAGING_BYTES / 4 + next(seed) % (STAGING_BYTES / 16) * 4, 1);
    SDL_GPUFence *busy = copy_wide(g, copies);
    sent[1] = send_buffer(g, 4096, 2);
    wait_for(g, soon);
    while (s->count > 1) staging_room(g, 1);
    uint32_t large = 0;
    for (uint32_t i = 2; i < count; ++i) {
        // Where the processor is slow, or is the GPU as well, that has its work done before the last of these.
        if (SDL_QueryGPUFence(g->dev, busy)) {
            SDL_ReleaseGPUFence(g->dev, busy);
            busy = copy_wide(g, copies);
        }
        const uint32_t before = s->next, fenced_before = fenced;
        const uint32_t kind = next(seed) % 16;
        // Most are small, some are up to a third of the buffer, and a few just fill it or do not fit.
        uint32_t limit = kind < 9 ? 16384 : kind < 15 ? STAGING_BYTES / 3 : 0;
        if (!limit && large++ >= 6) limit = 4096;
        if (next(seed) % 2) {
            static const uint32_t FULL[] = { STAGING_BYTES, STAGING_BYTES - 4, STAGING_BYTES + 4, STAGING_BYTES * 3 / 2 };
            sent[i] = send_buffer(g, limit ? 4 + next(seed) % (limit / 4) * 4 : FULL[next(seed) % 4], i + 1);
        } else {
            // Rows of any length, as 37 pixels have: a multiple of 256 bytes is what Direct3D 12 asks for.
            const uint32_t w = 1 + next(seed) % 300, most = (limit ? limit : STAGING_BYTES + STAGING_BYTES / 8) / (w * 4);
            const uint32_t h = limit ? 1 + next(seed) % SDL_clamp(most, 1, 1024) : SDL_min(most, 8192);
            sent[i] = send_picture(g, w, h, next(seed) % 2, i + 1);
        }
        CHECK(sent[i].id);
        if (fenced != fenced_before) {
            ++told.in_ring;
            CHECK(s->count && sent[i].bytes <= STAGING_BYTES);
            told.turns += s->next <= before;
        } else ++told.own;
        told.most_under_way = SDL_max(told.most_under_way, s->count);
        CHECK(s->count <= STAGING_UPLOADS && s->next <= STAGING_BYTES);
        CHECK(transfers <= 1); // the kept one: one of an upload's own is let go with the submit
        if (i % (count / frames + 1) == count / frames) frame(g);
    }
    wait_for(g, busy);
    for (uint32_t i = 0; i < count; ++i) check_sent(g, &sent[i]);
    return told;
}

static void mixed(SgGpu *g) {
    Told all = { 0 };
    uint32_t seed = 20261226;
    for (uint32_t round = 0; round < 12; ++round) {
        // In one frame, and over several.
        doing = round % 2 ? "many uploads over several frames" : "many uploads in one frame";
        const Told t = send_mixed(g, &seed, 40, round % 2 ? 5 : 1);
        all.in_ring += t.in_ring;
        all.own += t.own;
        all.turns += t.turns;
        all.most_under_way = SDL_max(all.most_under_way, t.most_under_way);
    }
    printf("%u uploads through the kept buffer of %u KiB, which began anew %u times, and %u with one of their own; up to %u were under way\n",
        all.in_ring, STAGING_BYTES >> 10, all.turns, all.own, all.most_under_way);
    CHECK(all.in_ring > 100 && all.own > 10 && all.turns > 3 && all.most_under_way > 4);
}

// More of them than there are places in the list.
static void tiny(SgGpu *g) {
    doing = "more uploads than places";
    SDL_GPUFence *busy = copy_wide(g, copies * 5);
    uint32_t most = 0;
    for (uint32_t i = 0; i < MOST_SENT; ++i) {
        sent[i] = i % 2 ? send_buffer(g, 4 + i % 40 * 4, i + 1) : send_picture(g, 1 + i % 7, 3, false, i + 1);
        most = SDL_max(most, g->staging.count);
        CHECK(g->staging.count <= STAGING_UPLOADS);
    }
    wait_for(g, busy);
    for (uint32_t i = 0; i < MOST_SENT; ++i) check_sent(g, &sent[i]);
    CHECK(most > 4); // Mesa's software driver lets no more than about 8 wait; others, all there are places for
    printf("%u tiny uploads, of which up to %u were under way\n", MOST_SENT, most);
}

// As it was before the first upload.
static void forget_kept(SgGpu *g) {
    CHECK(SDL_WaitForGPUIdle(g->dev));
    while (g->staging.count) forget_oldest(g);
    SDL_ReleaseGPUTransferBuffer(g->dev, g->staging.buffer);
    g->staging = (Staging){ 0 };
}

// Something is sent, and one call after the other fails: that one alone, or all from it on. Says how often it was refused.
static uint32_t failures(SgGpu *g, bool fresh, uint32_t bytes, bool picture, bool all) {
    uint32_t seed = 1, refused = 0;
    for (int works = 0;; ++works) {
        if (fresh) forget_kept(g);
        // One that is still under way keeps its bytes, whatever happens to the next.
        SDL_GPUFence *busy = copy_wide(g, copies / 64 + 1);
        const Sent first = fresh ? (Sent){ 0 } : send_buffer(g, 4096, ++seed);
        const int had_buffers = buffers, had_textures = textures;
        const uint32_t had_slots = g->tables[SG_BUFFER].alive + g->tables[SG_TEXTURE].alive;
        failed = false;
        calls_left = works;
        calls_fail = all ? 1000 : 1;
        may_fail = true;
        last_code[0] = '\0';
        const Sent s = picture ? send_picture(g, 1024, bytes / 4096, true, ++seed) : send_buffer(g, bytes, ++seed);
        calls_left = calls_fail = 0;
        may_fail = false;
        wait_for(g, busy);
        CHECK(!commands && transfers == (g->staging.buffer != NULL) && fences == (int)g->staging.count + held_frames(g));
        if (s.id) {
            CHECK(!last_code[0]);
            check_sent(g, &s);
        } else {
            ++refused;
            CHECK(failed && (strcmp(last_code, "gpu.out_of_memory") == 0 || strcmp(last_code, "gpu.failed") == 0));
            CHECK(buffers == had_buffers && textures == had_textures && g->tables[SG_BUFFER].alive + g->tables[SG_TEXTURE].alive == had_slots);
        }
        // The next ones work, through the kept buffer.
        const uint32_t fenced_before = fenced;
        const Sent after[2] = { send_picture(g, 37, 21, false, seed + 1), send_buffer(g, 2048, seed + 2) };
        seed += 2;
        CHECK(fenced == fenced_before + 2);
        for (int i = 0; i < 2; ++i) check_sent(g, &after[i]);
        if (first.id) check_sent(g, &first);
        if (!failed) return refused; // it needs no more calls than that
    }
}

static void failing(SgGpu *g) {
    uint32_t refused = 0;
    for (int way = 0; way < 16; ++way) {
        static char text[96];
        const bool fresh = way & 1, large = way & 2, picture = way & 4, all = way & 8;
        SDL_snprintf(text, sizeof(text), "%s of a %s %s%s", all ? "all calls fail from one on," : "one call fails,", large ? "large" : "small", picture ? "picture" : "buffer", fresh ? ", the first upload" : "");
        doing = text;
        const uint32_t n = failures(g, fresh, large ? STAGING_BYTES + 4096 : 4096, picture, all);
        // No way leads round making the thing itself, beginning its commands and sending them.
        CHECK(n >= 3);
        refused += n;
    }
    printf("%u uploads were refused, with nothing left of them\n", refused);
}

// The GPU runs what it is sent in order. So once one frame more than may wait is sent, what came before the first is done.
static void pacing(SgGpu *g) {
    doing = "more frames than may wait";
    for (int round = 0; round < 3; ++round) {
        SDL_GPUFence *busy = copy_wide(g, copies);
        for (uint32_t i = 0; i < HEADLESS_FRAMES + 1; ++i) frame(g);
        CHECK(SDL_QueryGPUFence(g->dev, busy));
        CHECK(held_frames(g) == (int)HEADLESS_FRAMES && fences == (int)g->staging.count + held_frames(g) + 1); // and `busy`
        SDL_ReleaseGPUFence(g->dev, busy);
    }
}

static void frame_without_memory(SgGpu *g) {
    doing = "a frame without memory for its data";
    const Sent s = send_buffer(g, 16, 1);
    static const uint32_t data[4] = { 1, 2, 3, 4 };
    const SgPassDesc pass = { .color = SG_SCREEN, .keep_color = 1 };
    const SgBufferWrite write = { .buffer = s.id, .words = { .at = 0, .count = 4 } };
    const SgFrame f = { .passes = &pass, .pass_count = 1, .writes = &write, .write_count = 1, .data = data, .data_count = 4 };
    // The commands are begun, and then there is no transfer buffer, or it cannot be mapped.
    for (int works = 1; works <= 2; ++works) {
        failed = false;
        calls_left = works;
        calls_fail = 1;
        may_fail = true;
        last_code[0] = '\0';
        const bool ok = sg_gpu_submit(g, &f);
        calls_left = calls_fail = 0;
        may_fail = false;
        CHECK(failed && !ok && strcmp(last_code, "gpu.out_of_memory") == 0);
        CHECK(!g->stats.passes && !commands);
    }
    CHECK(sg_gpu_submit(g, &f) && g->stats.passes == 1);
    read_buffer(g, s.id, 16);
    CHECK(memcmp(seen, data, 16) == 0);
    sg_gpu_release(g, SG_BUFFER, s.id);
}

// Exercise the same attachments across multiple outstanding command buffers.
static void reuse_targets(SgGpu *g) {
    doing = "resolve and discard into graph-owned targets";
    if (g->samples == 1) return;
    const SgTextureDesc many = { 64, 64, SG_FMT_RGBA8, g->samples, 0, SG_TEX_TARGET, 1 };
    const SgTextureDesc depth = { 64, 64, SG_FMT_DEPTH32, g->samples, 0, SG_TEX_TARGET, 1 };
    const SgTextureDesc flat = { 64, 64, SG_FMT_RGBA8, 1, 0, SG_TEX_TARGET | SG_TEX_SAMPLED | SG_TEX_TRANSIENT, 1 };
    SgPassDesc pass = { .color = sg_gpu_texture(g, &many, NULL, 0), .depth = sg_gpu_texture(g, &depth, NULL, 0),
                        .resolve = sg_gpu_texture(g, &flat, NULL, 0), .clear_depth = 1.0f };
    CHECK(pass.color && pass.depth && pass.resolve);
    const SgFrame frame = { .passes = &pass, .pass_count = 1 };
    for (int round = 0; round < 2; ++round) {
        for (int i = 0; i < 9; ++i) {
            pass.clear_color[0] = (float)((round + i) & 1);
            CHECK(sg_gpu_submit(g, &frame));
        }
        uint8_t pixels[64 * 64 * 4];
        CHECK(sg_gpu_read(g, pass.resolve, pixels, sizeof pixels) == sizeof pixels);
        for (size_t i = 0; i < sizeof pixels; i += 4) CHECK(pixels[i] == round * 255);
    }
    CHECK(!texture_of(g, pass.color)->cycled_in && !texture_of(g, pass.depth)->cycled_in && !texture_of(g, pass.resolve)->cycled_in);
    sg_gpu_release(g, SG_TEXTURE, pass.color);
    sg_gpu_release(g, SG_TEXTURE, pass.depth);
    sg_gpu_release(g, SG_TEXTURE, pass.resolve);
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    CHECK((made = malloc(MOST_BYTES)) && (seen = malloc(MOST_BYTES)));
    SgGpu *g = sg_gpu_create(NULL, 64, 64, 0);
    CHECK(g);
    printf("%s\n", SDL_GetStringProperty(SDL_GetGPUDeviceProperties(g->dev), SDL_PROP_GPU_DEVICE_NAME_STRING, "a GPU"));
    open_wide(g);
    mixed(g);
    tiny(g);
    failing(g);
    pacing(g);
    frame_without_memory(g);
    reuse_targets(g);
    // It is closed with uploads under way.
    doing = "closing while the GPU is busy";
    CHECK(SDL_SubmitGPUCommandBuffer(wide_commands(g, copies)));
    for (uint32_t i = 0; i < 20; ++i) CHECK(send_buffer(g, 4096, i + 1).id && send_picture(g, 64, 64, true, i + 1).id);
    CHECK(g->staging.count);
    close_wide(g);
    sg_gpu_destroy(g);
    CHECK(!transfers && !fences && !buffers && !textures && !commands);
    free(made);
    free(seen);
    SDL_Quit();
    return 0;
}
