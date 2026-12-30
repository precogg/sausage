/*
 * Loads one build of a game: a Blood `cdylib` that exports the `sausage_game_*` functions below.
 *
 * A trap inside a game export never reaches the host. It ends that call, which then returns 0, so 0
 * always means "trapped" and every export reports success as something else.
 */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* dladdr */
#endif
#include <dlfcn.h>
#include <pthread.h>
#endif
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_error[1024];

/*
 * What differs between systems: `is_loaded`, `load`, `symbol`, `unload`, `in_memory`, and the two for the thread-exit
 * hooks a Blood library leaves behind, and `release_memory` for the rest it leaves. Such a hook is code in the library, which the system calls when a thread that
 * ran it ends. After an unload that would be a jump into unmapped memory, so the hooks have to go first.
 * `find_hooks` runs right after the load, and `remove_hooks` is 0 when it cannot be sure that it got them all.
 */
#ifdef _WIN32

/*
 * Here the hook is the callback of a fiber-local slot, which the library allocates when it first needs one, such as to
 * sleep. It also never gives its heap back, some megabytes. Nothing tells whose a slot or a block is, so the library's
 * imports of the functions in `WATCHED` are pointed at the ones here, which take notes.
 */
enum { MAX_SLOTS = 16 };
typedef struct Hooks {
    struct Hooks *next;
    uintptr_t from, to; /* where the library is */
    SRWLOCK lock;
    DWORD slots[MAX_SLOTS];
    uint32_t count;
    int unsure;
    void **blocks;
    size_t block_count, block_room;
} Hooks;

static Hooks *g_watched;
static int g_load_took_slot;

/* The library that `code` is in. */
static Hooks *owner(const void *code) {
    Hooks *h = g_watched;
    while (h && ((uintptr_t)code < h->from || (uintptr_t)code >= h->to)) h = h->next;
    return h;
}

static DWORD WINAPI watched_fls_alloc(PFLS_CALLBACK_FUNCTION callback) {
    Hooks *h = owner(__builtin_return_address(0));
    DWORD slot = FlsAlloc(callback);
    if (!h || slot == FLS_OUT_OF_INDEXES) return slot;
    AcquireSRWLockExclusive(&h->lock);
    if (h->count < MAX_SLOTS) h->slots[h->count++] = slot;
    else h->unsure = 1;
    ReleaseSRWLockExclusive(&h->lock);
    return slot;
}

static LPVOID WINAPI watched_virtual_alloc(LPVOID at, SIZE_T size, DWORD type, DWORD protect) {
    Hooks *h = owner(__builtin_return_address(0));
    void *block = VirtualAlloc(at, size, type, protect);
    /* Anything else is a part of a block that is noted already. */
    if (!h || !block || (at && !(type & MEM_RESERVE))) return block;
    AcquireSRWLockExclusive(&h->lock);
    if (h->block_count == h->block_room) {
        size_t room = h->block_room ? h->block_room * 2 : 64;
        void **more = realloc(h->blocks, room * sizeof *more);
        if (more) { h->blocks = more; h->block_room = room; }
    }
    /* Without room for the note, the block just stays. */
    if (h->block_count < h->block_room) h->blocks[h->block_count++] = block;
    ReleaseSRWLockExclusive(&h->lock);
    return block;
}

static BOOL WINAPI watched_virtual_free(LPVOID at, SIZE_T size, DWORD type) {
    Hooks *h = owner(__builtin_return_address(0));
    if (!h || !(type & MEM_RELEASE)) return VirtualFree(at, size, type);
    /* Under the lock, as the address may be given out again at once. */
    AcquireSRWLockExclusive(&h->lock);
    BOOL ok = VirtualFree(at, size, type);
    for (size_t i = 0; ok && i < h->block_count; i++) {
        if (h->blocks[i] == at) { h->blocks[i] = h->blocks[--h->block_count]; break; }
    }
    ReleaseSRWLockExclusive(&h->lock);
    return ok;
}

static const struct { const char *name; void *ours; } WATCHED[] = {
    { "FlsAlloc", (void *)watched_fls_alloc },
    { "VirtualAlloc", (void *)watched_virtual_alloc },
    { "VirtualFree", (void *)watched_virtual_free },
};

static DWORD free_slot(void) {
    DWORD slot = FlsAlloc(NULL);
    if (slot != FLS_OUT_OF_INDEXES) FlsFree(slot);
    return slot;
}

/* The absolute path in UTF-16, which is what the loader compares. 0 when it does not fit. */
static int wide_path(const char *file, wchar_t *out, DWORD out_len) {
    wchar_t given[4096];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, file, -1, given, 4096)) return 0;
    DWORD n = GetFullPathNameW(given, out_len, out, NULL);
    return n > 0 && n < out_len;
}

static int is_loaded(const char *file) {
    wchar_t path[4096];
    return wide_path(file, path, 4096) && GetModuleHandleW(path) != NULL;
}

static void *load(const char *file) {
    wchar_t path[4096], why[512];
    HMODULE lib = NULL;
    if (wide_path(file, path, 4096)) {
        DWORD before = free_slot();
        lib = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (lib) g_load_took_slot = free_slot() != before;
    }
    if (!lib) {
        DWORD code = GetLastError();
        char text[768] = "";
        DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, why, 512, NULL);
        while (n && (why[n - 1] == L'\n' || why[n - 1] == L'\r')) n--;
        if (n) text[WideCharToMultiByte(CP_UTF8, 0, why, (int)n, text, sizeof text - 1, NULL, NULL)] = 0;
        snprintf(g_error, sizeof g_error, "%s (Windows error %lu)", text, (unsigned long)code);
    }
    return lib;
}

static void *symbol(void *lib, const char *name) { return (void *)GetProcAddress(lib, name); }
static void unload(void *lib) { FreeLibrary(lib); }

static int in_memory(const void *code) {
    HMODULE at;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)code, &at) != 0;
}

static void find_hooks(Hooks *h, void *lib, int32_t (*thread_enter)(void)) {
    uint8_t *base = lib;
    const IMAGE_NT_HEADERS *nt = (const void *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    DWORD imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    h->from = (uintptr_t)base;
    h->to = h->from + nt->OptionalHeader.SizeOfImage;
    InitializeSRWLock(&h->lock);
    h->unsure = g_load_took_slot;
    h->next = g_watched;
    g_watched = h;
    for (const IMAGE_IMPORT_DESCRIPTOR *d = (const void *)(base + imports); imports && d->Name; d++) {
        if (!d->OriginalFirstThunk) { h->unsure = 1; continue; } /* its names are gone */
        const IMAGE_THUNK_DATA *name = (const void *)(base + d->OriginalFirstThunk);
        IMAGE_THUNK_DATA *slot = (void *)(base + d->FirstThunk);
        for (; name->u1.AddressOfData; name++, slot++) {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) continue;
            const char *import = ((const IMAGE_IMPORT_BY_NAME *)(base + name->u1.AddressOfData))->Name;
            for (size_t i = 0; i < sizeof WATCHED / sizeof *WATCHED; i++) {
                DWORD was;
                if (strcmp(import, WATCHED[i].name)) continue;
                if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &was)) { h->unsure = 1; continue; }
                slot->u1.Function = (ULONGLONG)(uintptr_t)WATCHED[i].ours;
                VirtualProtect(slot, sizeof *slot, was, &was);
            }
        }
    }
    thread_enter();
}

static int remove_hooks(Hooks *h) {
    Hooks **at = &g_watched;
    while (*at != h) at = &(*at)->next;
    *at = h->next;
    if (h->unsure) return 0;
    /* This calls the hook for every thread that has something in the slot. */
    for (uint32_t i = 0; i < h->count; i++) FlsFree(h->slots[i]);
    return 1;
}

/* Only once the code is gone: until then it may use its heap. */
static void release_memory(Hooks *h) {
    for (size_t i = 0; i < h->block_count; i++) VirtualFree(h->blocks[i], 0, MEM_RELEASE);
    free(h->blocks);
}

#else

typedef struct Hooks {
    pthread_key_t key;
    int has_key;
} Hooks;

/* dlopen hands back the image it already has for a known file. */
static int is_loaded(const char *file) {
    void *known = dlopen(file, RTLD_NOW | RTLD_NOLOAD);
    if (known) dlclose(known);
    return known != NULL;
}

static void *load(const char *file) {
    void *lib = dlopen(file, RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        const char *why = dlerror();
        snprintf(g_error, sizeof g_error, "%s", why ? why : "dlopen failed");
    }
    return lib;
}

static void *symbol(void *lib, const char *name) { return dlsym(lib, name); }
static void unload(void *lib) { dlclose(lib); }

static int in_memory(const void *code) {
    Dl_info info;
    return dladdr(code, &info) != 0;
}

/*
 * Here the hook is the destructor of a pthread key that the library never deletes, so each load would also use up one
 * of the process's 1024 keys.
 *
 * The library does not tell which key it got, but a new key takes the lowest free number, so a probe
 * finds it. The value the library stores under its key, 1, confirms the guess.
 */
static void find_hooks(Hooks *h, void *lib, int32_t (*thread_enter)(void)) {
    pthread_key_t probe;
    (void)lib;
    if (pthread_key_create(&probe, NULL)) return;
    pthread_key_delete(probe);
    thread_enter();
    h->has_key = pthread_getspecific(probe) == (void *)1;
    h->key = probe;
}

static int remove_hooks(Hooks *h) {
    if (h->has_key) pthread_key_delete(h->key);
    return h->has_key;
}

static void release_memory(Hooks *h) { (void)h; }

#endif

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
    /* Which Blood built it. Optional only so that the refusal of one without it can say so. */
    size_t (*blood)(uint8_t *out, size_t out_len);
    size_t (*engine)(uint8_t *out, size_t out_len);
    /* Optional: a game that takes no requests of `sausage dev` has none. */
    uint64_t (*request)(uint64_t inst, const uint8_t *body, size_t body_len);
    /* Optional: a game without a binding for the visual editor has none (ADR 0093). */
    uint64_t (*edit)(uint64_t inst, float width, float height, const uint8_t *body, size_t body_len);
    /* Optional: a game without a binding for looking around in its world has none (ADR 0115). */
    uint64_t (*inspect)(uint64_t inst, const uint8_t *body, size_t body_len);
    /* Optional: a game that names no `frame` in its [targets] has none (ADR 0100). */
    uint32_t (*frame)(uint64_t inst);
    /* Optional: a game that names no `frame_limit` in its [targets] has none. One more than the limit, as 0 is a trap. */
    uint32_t (*frame_limit)(uint64_t inst);
    int32_t (*trap_code)(void);
    const char *(*trap_msg)(void);
    void (*thread_leave)(void);
    uint64_t (*snapshot_json)(const uint8_t *, size_t, uint8_t *, size_t);
    int32_t (*thread_enter)(void);
    uint8_t *packed, *json;
    size_t packed_len, json_len;
    atomic_bool ready;
    int running, written;
    char path[4096];
    uint8_t *prefix;
    size_t prefix_len;
#ifdef _WIN32
    HANDLE worker;
#else
    pthread_t worker;
#endif
    Hooks hooks;
} Image;

static void *need(void *lib, const char *name, int *missing) {
    void *f = symbol(lib, name);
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

    /* The system would hand back the image it has, and silently run old code. */
    if (is_loaded(file)) {
        snprintf(g_error, sizeof g_error, "this file is already loaded: give every build its own name");
        return 0;
    }
    void *lib = load(file);
    if (!lib) return 0;
    Image *im = calloc(1, sizeof *im);
    if (!im) {
        unload(lib);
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
    *(void **)&im->blood = symbol(lib, "sausage_game_blood");
    *(void **)&im->engine = symbol(lib, "sausage_game_engine");
    *(void **)&im->request = symbol(lib, "sausage_game_request");
    *(void **)&im->edit = symbol(lib, "sausage_game_edit");
    *(void **)&im->inspect = symbol(lib, "sausage_game_inspect");
    *(void **)&im->frame = symbol(lib, "sausage_game_frame");
    *(void **)&im->frame_limit = symbol(lib, "sausage_game_frame_limit");
    *(void **)&im->trap_code = need(lib, "blood_last_trap_code", &missing);
    *(void **)&im->trap_msg = need(lib, "blood_last_trap_msg", &missing);
    *(void **)&im->thread_leave = need(lib, "blood_thread_leave", &missing);
    int32_t (*thread_enter)(void);
    *(void **)&thread_enter = need(lib, "blood_thread_enter", &missing);
    if (missing) {
        unload(lib);
        free(im);
        return 0;
    }
    im->thread_enter = thread_enter;
    *(void **)&im->snapshot_json = symbol(lib, "sausage_game_snapshot_json");
    atomic_init(&im->ready, 0);
    find_hooks(&im->hooks, lib, thread_enter);
    return (uint64_t)(uintptr_t)im;
}

size_t sausage_host_error(uint8_t *out, size_t out_len) { return copy_text(g_error, out, out_len); }

#define IMAGE(h) ((Image *)(uintptr_t)(h))

// Publish atomically, as the foreground writer does. Only the worker owns .next until it is joined.
static int publish_snapshot(Image *im) {
    char next[4102];
    snprintf(next, sizeof next, "%s.next", im->path);
#ifdef _WIN32
    wchar_t tmp[4096], dest[4096];
    if (!wide_path(next, tmp, 4096) || !wide_path(im->path, dest, 4096)) return 0;
    FILE *f = _wfopen(tmp, L"wb");
#else
    FILE *f = fopen(next, "wb");
#endif
    if (!f) return 0;
    int ok = fwrite(im->prefix, 1, im->prefix_len, f) == im->prefix_len &&
             fwrite(im->json, 1, im->json_len, f) == im->json_len &&
             fputs("}\n", f) >= 0;
    if (fclose(f) || !ok) return 0;
#ifdef _WIN32
    return MoveFileExW(tmp, dest, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return rename(next, im->path) == 0;
#endif
}

/* One private snapshot per loaded image. No instance handles or host callbacks on this thread. */
#ifdef _WIN32
static DWORD WINAPI encode_snapshot(void *data)
#else
static void *encode_snapshot(void *data)
#endif
{
    Image *im = data;
    im->thread_enter();
    size_t cap = im->packed_len * 4 + 4096;
    const size_t limit = 0x10000000;
    if (cap > limit) cap = limit;
    for (;;) {
        im->json = malloc(cap);
        if (!im->json) break;
        uint64_t n = im->snapshot_json(im->packed, im->packed_len, im->json, cap);
        if (n <= cap) { im->json_len = (size_t)n; break; }
        free(im->json);
        im->json = NULL;
        if (n > limit) break;
        cap = (size_t)n;
    }
    im->thread_leave();
    im->written = im->json_len && publish_snapshot(im);
    atomic_store(&im->ready, 1);
    return 0;
}

static void finish_snapshot(Image *im) {
    if (!im->running) return;
#ifdef _WIN32
    WaitForSingleObject(im->worker, INFINITE);
    CloseHandle(im->worker);
#else
    pthread_join(im->worker, NULL);
#endif
    free(im->prefix);
    free(im->packed);
    free(im->json);
    im->packed = im->json = NULL;
    im->running = 0;
}

uint32_t sausage_host_snapshot_begin(uint64_t h, const uint8_t *bytes, size_t len,
                                     const uint8_t *path, size_t path_len, const uint8_t *prefix, size_t prefix_len) {
    Image *im = IMAGE(h);
    if (!im || !im->snapshot_json || path_len >= sizeof im->path || memchr(path, 0, path_len)) return 0;
    if (im->running) {
        if (!atomic_load(&im->ready)) return 1; // coalesce instead of blocking
        finish_snapshot(im);
        if (!im->written) return 0; // retry through the ordinary diagnostic path
    }
    memcpy(im->path, path, path_len);
    im->path[path_len] = 0;
    im->prefix = malloc(prefix_len);
    im->packed = malloc(len ? len : 1);
    if (!im->packed || !im->prefix) { free(im->packed); free(im->prefix); return 0; }
    memcpy(im->prefix, prefix, prefix_len);
    im->prefix_len = prefix_len;
    if (len) memcpy(im->packed, bytes, len);
    im->packed_len = len;
    im->json_len = 0;
    im->written = 0;
    atomic_store(&im->ready, 0);
#ifdef _WIN32
    im->worker = CreateThread(NULL, 0, encode_snapshot, im, 0, NULL);
    im->running = im->worker != NULL;
#else
    im->running = pthread_create(&im->worker, NULL, encode_snapshot, im) == 0;
#endif
    if (!im->running) { free(im->packed); free(im->prefix); }
    return im->running;
}

// Before an explicit reply or shutdown, no older heartbeat may still replace the file.
void sausage_host_snapshot_finish(uint64_t h) {
    if (h) finish_snapshot(IMAGE(h));
}

uint32_t sausage_host_abi(uint64_t h) { return IMAGE(h)->abi(); }
size_t sausage_host_blood(uint64_t h, uint8_t *out, size_t out_len) {
    return IMAGE(h)->blood ? IMAGE(h)->blood(out, out_len) : 0;
}
size_t sausage_host_engine(uint64_t h, uint8_t *out, size_t out_len) {
    return IMAGE(h)->engine ? IMAGE(h)->engine(out, out_len) : 0;
}
uint64_t sausage_host_game_open(uint64_t h, uint64_t api) { return IMAGE(h)->open(api); }
uint32_t sausage_host_game_load(uint64_t h, uint64_t inst, uint32_t format, const uint8_t *state,
                                size_t state_len, const uint8_t *layout, size_t layout_len) {
    return IMAGE(h)->load(inst, format, state, state_len, layout, layout_len);
}
uint32_t sausage_host_game_start(uint64_t h, uint64_t inst) { return IMAGE(h)->start(inst); }
uint32_t sausage_host_game_tick(uint64_t h, uint64_t inst) { return IMAGE(h)->tick(inst); }
/* 1 when there is nothing to run. */
uint32_t sausage_host_game_frame(uint64_t h, uint64_t inst) { return IMAGE(h)->frame ? IMAGE(h)->frame(inst) : 1; }
uint32_t sausage_host_game_frame_limit(uint64_t h, uint64_t inst) { return IMAGE(h)->frame_limit ? IMAGE(h)->frame_limit(inst) : 1; }
uint32_t sausage_host_game_draw(uint64_t h, uint64_t inst, float width, float height) {
    return IMAGE(h)->draw(inst, width, height);
}
uint64_t sausage_host_game_save(uint64_t h, uint64_t inst, uint32_t what) { return IMAGE(h)->save(inst, what); }
uint32_t sausage_host_game_read(uint64_t h, uint64_t inst, uint8_t *out, size_t out_len) {
    return IMAGE(h)->read(inst, out, out_len);
}
uint32_t sausage_host_game_close(uint64_t h, uint64_t inst) { return IMAGE(h)->close(inst); }
uint32_t sausage_host_has_request(uint64_t h) { return IMAGE(h)->request != NULL; }
uint64_t sausage_host_game_request(uint64_t h, uint64_t inst, const uint8_t *body, size_t body_len) {
    return IMAGE(h)->request ? IMAGE(h)->request(inst, body, body_len) : 0;
}
uint32_t sausage_host_has_edit(uint64_t h) { return IMAGE(h)->edit != NULL; }
uint64_t sausage_host_game_edit(uint64_t h, uint64_t inst, float width, float height, const uint8_t *body,
                                size_t body_len) {
    return IMAGE(h)->edit ? IMAGE(h)->edit(inst, width, height, body, body_len) : 0;
}
uint32_t sausage_host_has_inspect(uint64_t h) { return IMAGE(h)->inspect != NULL; }
uint64_t sausage_host_game_inspect(uint64_t h, uint64_t inst, const uint8_t *body, size_t body_len) {
    return IMAGE(h)->inspect ? IMAGE(h)->inspect(inst, body, body_len) : 0;
}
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
    finish_snapshot(im);
    void *code = (void *)im->abi;
    im->thread_leave();
    if (remove_hooks(&im->hooks)) unload(im->lib);
    uint32_t gone = !in_memory(code);
    if (gone) release_memory(&im->hooks);
    free(im);
    return gone;
}
