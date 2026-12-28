// Draws into a window that nobody sees while Vulkan fails, and goes on drawing: a frame may fail, the program may not.
// lost_windows.ts runs it, once for each fault, and reads the line it prints:
//
//     before SHOWN EMPTY FAILED during SHOWN EMPTY FAILED after SHOWN EMPTY FAILED CODE
#include "sdl3_shim.h"

#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

typedef struct Frames { uint32_t shown, empty, failed; } Frames; // empty: nothing to draw into, and no mistake

// Observe the real SDL calls. A successful submission can have no image if the surface disappeared
// after begin_screen. Count that separately from a frame that reached presentation.
static SDL_GPUTexture *target, *image;
static SDL_GPUCommandBuffer *recording;
static unsigned passes, copies;
static bool requested, smaller;

// Simulate a drawable that grows between sizing and acquisition. Only the size given to the
// engine changes. The real Vulkan swapchain stays 320 by 180 throughout.
extern typeof(SDL_GetWindowSizeInPixels) __real_SDL_GetWindowSizeInPixels;
bool __wrap_SDL_GetWindowSizeInPixels(SDL_Window *window, int *w, int *h) {
    const bool ok = __real_SDL_GetWindowSizeInPixels(window, w, h);
    if (ok && smaller) { *w = 160; *h = 90; }
    return ok;
}

extern typeof(SDL_BlitGPUTexture) __real_SDL_BlitGPUTexture;
void __wrap_SDL_BlitGPUTexture(SDL_GPUCommandBuffer *cmd, const SDL_GPUBlitInfo *info) {
    assert(smaller && recording == cmd && image && image != target);
    assert(info->source.texture == target && info->source.w == 160 && info->source.h == 90);
    assert(info->destination.texture == image && info->destination.w == 320 && info->destination.h == 180);
    assert(!info->cycle && info->filter == SDL_GPU_FILTER_NEAREST);
    ++copies;
    __real_SDL_BlitGPUTexture(cmd, info);
}

extern typeof(SDL_BeginGPURenderPass) __real_SDL_BeginGPURenderPass;
SDL_GPURenderPass *__wrap_SDL_BeginGPURenderPass(SDL_GPUCommandBuffer *cmd, const SDL_GPUColorTargetInfo *colors,
    Uint32 count, const SDL_GPUDepthStencilTargetInfo *depth) {
    assert(!requested && count == 1 && !colors->cycle);
    if (!target) target = colors->texture;
    assert(target == colors->texture);
    recording = cmd;
    ++passes;
    return __real_SDL_BeginGPURenderPass(cmd, colors, count, depth);
}

extern typeof(SDL_WaitAndAcquireGPUSwapchainTexture) __real_SDL_WaitAndAcquireGPUSwapchainTexture;
bool __wrap_SDL_WaitAndAcquireGPUSwapchainTexture(SDL_GPUCommandBuffer *cmd, SDL_Window *window,
    SDL_GPUTexture **out, Uint32 *w, Uint32 *h) {
    assert(passes == 2 && recording == cmd && !requested);
    requested = true;
    const bool ok = __real_SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, out, w, h);
    if (ok) image = *out;
    return ok;
}

extern typeof(SDL_CopyGPUTextureToTexture) __real_SDL_CopyGPUTextureToTexture;
void __wrap_SDL_CopyGPUTextureToTexture(SDL_GPUCopyPass *pass, const SDL_GPUTextureLocation *src,
    const SDL_GPUTextureLocation *dst, Uint32 w, Uint32 h, Uint32 d, bool cycle) {
    assert(image && image != target && src->texture == target && dst->texture == image);
    assert(!smaller && w == 320 && h == 180 && d == 1 && !cycle);
    ++copies;
    __real_SDL_CopyGPUTextureToTexture(pass, src, dst, w, h, d, cycle);
}

static char g_code[64] = "-";

static void keep_code(void) {
    uint8_t text[512];
    const size_t n = sausage_sdl_error(text, sizeof(text) - 1);
    text[n] = '\n';
    const size_t len = (size_t)((uint8_t *)memchr(text, '\n', n + 1) - text);
    if (len && len < sizeof(g_code)) { memcpy(g_code, text, len); g_code[len] = '\0'; }
}

static Frames draw(uint64_t ctx, int count) {
    Frames f = { 0 };
    for (int i = 0; i < count; ++i) {
        passes = copies = 0;
        requested = false;
        image = NULL;
        SgInputFrame input;
        sausage_sdl_poll_input(ctx, &input, 1);
        SgScreenSize size;
        sausage_sdl_gpu_begin_screen(ctx, &size, 1);
        if (size.ready) assert(size.width == (smaller ? 160 : 320) && size.height == (smaller ? 90 : 180));
        if (!size.ready) {
            if (size.failed) { ++f.failed; keep_code(); } else ++f.empty;
            continue;
        }
        const SgPassDesc frame[] = {
            { .color = SG_SCREEN, .keep_color = 1, .clear_color = { 0.2f, 0.4f, 0.6f, 1.0f } },
            { .color = SG_SCREEN, .keep_color = 1, .color_load = SG_LOAD_LOAD },
        };
        const bool ok = sausage_sdl_gpu_submit(ctx, frame, 2, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
        assert(requested && copies == (image != NULL));
        if (!ok) { ++f.failed; keep_code(); }
        else if (image) ++f.shown;
        else ++f.empty;
    }
    return f;
}

int main(int argc, char **argv) {
    // The faults to turn on, in the library SDL loads. Without them, the window as the machine has it.
    const char *fault = argc > 2 ? argv[2] : "";
    void (*set)(const char *) = NULL;
    if (argc > 2) {
        void *lib = dlopen(argv[1], RTLD_NOW);
        *(void **)&set = lib ? dlsym(lib, "vulkan_fault") : NULL;
        if (!set) { fprintf(stderr, "no faults in %s\n", argv[1]); return 2; }
    }
    const uint64_t ctx = sausage_sdl_create((const uint8_t *)"lost", 4, 320, 180, 0, 0, 1);
    if (!ctx) {
        keep_code();
        printf("refused %s\n", g_code);
        return 0;
    }
    const Frames before = draw(ctx, 5);
    if (set) set(fault);
    smaller = strcmp(fault, "resize") == 0;
    if (smaller) target = NULL;
    const Frames during = draw(ctx, 10);
    if (set) set("");
    if (smaller) target = NULL;
    smaller = false;
    const Frames after = draw(ctx, 10);
    if (set) set(fault); // it closes too
    sausage_sdl_destroy(ctx);
    printf("before %u %u %u during %u %u %u after %u %u %u %s\n", before.shown, before.empty, before.failed, during.shown, during.empty, during.failed,
        after.shown, after.empty, after.failed, g_code);
    return 0;
}
