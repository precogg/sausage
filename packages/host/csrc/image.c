/*
 * Loads one build of a game: a Blood `cdylib` that exports the `sausage_game_*` functions below.
 *
 * A trap inside a game export never reaches the host. It ends that call, which then returns 0, so 0
 * always means "trapped" and every export reports success as something else.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* dladdr */
#endif
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Image {
    void *lib;
    uint32_t (*abi)(void);
    uint64_t (*open)(uint64_t api);
    uint32_t (*load)(uint64_t inst, uint32_t format, const uint8_t *state, size_t state_len,
                     const uint8_t *layout, size_t layout_len);
    uint32_t (*start)(uint64_t inst);
    uint32_t (*tick)(uint64_t inst);
    uint32_t (*draw)(uint64_t inst, float width, float height);
    uint64_t (*save)(uint64_t inst, uint32_t what);
    uint32_t (*read)(uint64_t inst, uint8_t *out, size_t out_len);
    uint32_t (*close)(uint64_t inst);
    int32_t (*trap_code)(void);
    const char *(*trap_msg)(void);
    void (*thread_leave)(void);
    pthread_key_t key;
    int has_key;
} Image;

static char g_error[1024];

static void *need(void *lib, const char *name, int *missing) {
    void *f = dlsym(lib, name);
    if (!f && !*missing) {
        *missing = 1;
        snprintf(g_error, sizeof g_error, "the library does not export %s", name);
    }
    return f;
}

static size_t copy_text(const char *s, uint8_t *out, size_t out_len) {
    size_t n = s ? strlen(s) : 0;
    if (n > out_len) n = out_len;
    if (n) memcpy(out, s, n);
    return n;
}

/*
 * A Blood library registers a thread-exit hook: a pthread key whose destructor is in the library.
 * It never deletes the key, so after an unload every thread that ran the library would jump into
 * unmapped memory when it exits, and each load would use up one of the process's 1024 keys.
 *
 * The library does not tell which key it got, but a new key takes the lowest free number, so a probe
 * finds it. The value the library stores under its key, 1, confirms the guess.
 */
static void find_key(Image *im, int32_t (*thread_enter)(void)) {
    pthread_key_t probe;
    if (pthread_key_create(&probe, NULL)) return;
    pthread_key_delete(probe);
    thread_enter();
    im->has_key = pthread_getspecific(probe) == (void *)1;
    im->key = probe;
}

/* 0 on failure; `sausage_host_error` then says why. */
uint64_t sausage_host_open(const uint8_t *path, size_t path_len) {
    char file[4096];
    g_error[0] = 0;
    if (path_len >= sizeof file) {
        snprintf(g_error, sizeof g_error, "the path is too long");
        return 0;
    }
    memcpy(file, path, path_len);
    file[path_len] = 0;

    /* dlopen hands back the image it already has for a known file, which would silently run old code. */
    void *known = dlopen(file, RTLD_NOW | RTLD_NOLOAD);
    if (known) {
        dlclose(known);
        snprintf(g_error, sizeof g_error, "this file is already loaded: give every build its own name");
        return 0;
    }
    void *lib = dlopen(file, RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        const char *why = dlerror();
        snprintf(g_error, sizeof g_error, "%s", why ? why : "dlopen failed");
        return 0;
    }
    Image *im = calloc(1, sizeof *im);
    if (!im) {
        dlclose(lib);
        snprintf(g_error, sizeof g_error, "out of memory");
        return 0;
    }
    int missing = 0;
    im->lib = lib;
    *(void **)&im->abi = need(lib, "sausage_game_abi", &missing);
    *(void **)&im->open = need(lib, "sausage_game_open", &missing);
    *(void **)&im->load = need(lib, "sausage_game_load", &missing);
    *(void **)&im->start = need(lib, "sausage_game_start", &missing);
    *(void **)&im->tick = need(lib, "sausage_game_tick", &missing);
    *(void **)&im->draw = need(lib, "sausage_game_draw", &missing);
    *(void **)&im->save = need(lib, "sausage_game_save", &missing);
    *(void **)&im->read = need(lib, "sausage_game_read", &missing);
    *(void **)&im->close = need(lib, "sausage_game_close", &missing);
    *(void **)&im->trap_code = need(lib, "blood_last_trap_code", &missing);
    *(void **)&im->trap_msg = need(lib, "blood_last_trap_msg", &missing);
    *(void **)&im->thread_leave = need(lib, "blood_thread_leave", &missing);
    int32_t (*thread_enter)(void);
    *(void **)&thread_enter = need(lib, "blood_thread_enter", &missing);
    if (missing) {
        dlclose(lib);
        free(im);
        return 0;
    }
    find_key(im, thread_enter);
    return (uint64_t)(uintptr_t)im;
}

size_t sausage_host_error(uint8_t *out, size_t out_len) { return copy_text(g_error, out, out_len); }

#define IMAGE(h) ((Image *)(uintptr_t)(h))

uint32_t sausage_host_abi(uint64_t h) { return IMAGE(h)->abi(); }
uint64_t sausage_host_game_open(uint64_t h, uint64_t api) { return IMAGE(h)->open(api); }
uint32_t sausage_host_game_load(uint64_t h, uint64_t inst, uint32_t format, const uint8_t *state,
                                size_t state_len, const uint8_t *layout, size_t layout_len) {
    return IMAGE(h)->load(inst, format, state, state_len, layout, layout_len);
}
uint32_t sausage_host_game_start(uint64_t h, uint64_t inst) { return IMAGE(h)->start(inst); }
uint32_t sausage_host_game_tick(uint64_t h, uint64_t inst) { return IMAGE(h)->tick(inst); }
uint32_t sausage_host_game_draw(uint64_t h, uint64_t inst, float width, float height) {
    return IMAGE(h)->draw(inst, width, height);
}
uint64_t sausage_host_game_save(uint64_t h, uint64_t inst, uint32_t what) { return IMAGE(h)->save(inst, what); }
uint32_t sausage_host_game_read(uint64_t h, uint64_t inst, uint8_t *out, size_t out_len) {
    return IMAGE(h)->read(inst, out, out_len);
}
uint32_t sausage_host_game_close(uint64_t h, uint64_t inst) { return IMAGE(h)->close(inst); }
int32_t sausage_host_trap_code(uint64_t h) { return IMAGE(h)->trap_code(); }
size_t sausage_host_trap_msg(uint64_t h, uint8_t *out, size_t out_len) {
    return copy_text(IMAGE(h)->trap_msg(), out, out_len);
}

/*
 * 1 when the code is really gone from memory, 0 when something still holds it. A library whose
 * thread-exit hook cannot be removed stays loaded: that costs memory, unloading it would crash.
 *
 * Call this from the thread that ran the game.
 */
uint32_t sausage_host_close(uint64_t h) {
    Image *im = IMAGE(h);
    void *code = (void *)im->abi;
    Dl_info info;
    im->thread_leave();
    if (im->has_key) {
        pthread_key_delete(im->key);
        dlclose(im->lib);
    }
    free(im);
    return dladdr(code, &info) == 0;
}
