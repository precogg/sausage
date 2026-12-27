// Draws into a window that nobody sees while Vulkan fails, and goes on drawing: a frame may fail, the program may not.
// lost_windows.ts runs it, once for each fault, and reads the line it prints:
//
//     before SHOWN EMPTY FAILED during SHOWN EMPTY FAILED after SHOWN EMPTY FAILED CODE
#include "sdl3_shim.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

typedef struct Frames { uint32_t shown, empty, failed; } Frames; // empty: nothing to draw into, and no mistake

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
        SgInputFrame input;
        sausage_sdl_poll_input(ctx, &input, 1);
        SgScreenSize size;
        sausage_sdl_gpu_begin_screen(ctx, &size, 1);
        if (!size.ready) {
            if (size.failed) { ++f.failed; keep_code(); } else ++f.empty;
            continue;
        }
        const SgPassDesc pass = { .color = SG_SCREEN, .keep_color = 1, .clear_color = { 0.2f, 0.4f, 0.6f, 1.0f } };
        if (sausage_sdl_gpu_submit(ctx, &pass, 1, NULL, 0, NULL, 0, NULL, 0, NULL, 0)) ++f.shown;
        else { ++f.failed; keep_code(); }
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
    const Frames during = draw(ctx, 10);
    if (set) set("");
    const Frames after = draw(ctx, 10);
    if (set) set(fault); // it closes too
    sausage_sdl_destroy(ctx);
    printf("before %u %u %u during %u %u %u after %u %u %u %s\n", before.shown, before.empty, before.failed, during.shown, during.empty, during.failed,
        after.shown, after.empty, after.failed, g_code);
    return 0;
}
