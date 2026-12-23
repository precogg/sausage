#include "loader.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#define MAX_THREADS 2
// The game takes only a few assets each frame. The threads do not run further ahead of it than this.
#define MAX_READY_BYTES (256u << 20)

typedef struct Load {
    struct Load *next;
    uint64_t token;
    char *path;
    uint64_t at, bytes, hash;
    bool decode, cancelled;

    char why[160]; // empty when it went well
    uint8_t *data;
    size_t len;
    SDL_Surface *picture; // holds `data`, if it was decoded
} Load;

typedef struct Queue { Load *first, **end; } Queue;

typedef struct Loader {
    SDL_Thread *threads[MAX_THREADS];
    SDL_Mutex *lock; // for all below, up to `taken`
    SDL_Condition *work;
    Queue waiting, ready;
    Load *reading[MAX_THREADS];
    bool held, quit;
    uint64_t last_token;
    SgLoaderStats stats;

    Load *taken; // for sausage_sdl_loader_take
} Loader;

static Loader *loader_of(uint64_t loader) { return (Loader *)(uintptr_t)loader; }

// --- queues ---

static void push(Queue *q, Load *l) {
    l->next = NULL;
    *q->end = l;
    q->end = &l->next;
}

static Load *remove_at(Queue *q, Load **at) {
    Load *l = *at;
    if (!l) return NULL;
    *at = l->next;
    if (q->end == &l->next) q->end = at;
    return l;
}

static Load *take_token(Queue *q, uint64_t token) {
    Load **at = &q->first;
    while (*at && (*at)->token != token) at = &(*at)->next;
    return remove_at(q, at);
}

static void free_load(Load *l) {
    if (!l) return;
    if (l->picture) SDL_DestroySurface(l->picture);
    else SDL_free(l->data);
    SDL_free(l->path);
    free(l);
}

// --- one file ---

static uint64_t u64le(const uint8_t *p) {
    uint64_t x;
    memcpy(&x, p, 8);
    return SDL_Swap64LE(x);
}

static uint64_t mix(uint64_t a, uint64_t b) {
    const unsigned __int128 wide = (unsigned __int128)a * b;
    return (uint64_t)wide ^ (uint64_t)(wide >> 64);
}

// std.hash.wyhash with seed 0, which names cooked files. loader_tests.blood compares the two.
static uint64_t wyhash(const uint8_t *data, size_t len) {
    const uint64_t p0 = 0xa0761d6478bd642fu, p1 = 0xe7037ed1a0b428dbu, p2 = 0x8ebc6af09c88c6e3u, p3 = 0x589965cc75374cc3u;
    uint64_t acc = mix(p0, p1);
    size_t at = 0;
    for (; at + 8 <= len; at += 8) acc = mix(u64le(data + at) ^ p1, acc);
    uint64_t end = acc ^ (len * p3);
    if (at < len) {
        uint8_t last[8] = { 0 };
        memcpy(last, data + at, len - at);
        end = mix(u64le(last) ^ p2, end);
    }
    return mix(end ^ p0, p1);
}

static void read_bytes(Load *l) {
    const char *gone = "the cooked file is gone or damaged";
    SDL_IOStream *io = SDL_IOFromFile(l->path, "rb");
    const Sint64 size = io ? SDL_GetIOSize(io) : -1;
    if (size < 0 || l->at > (uint64_t)size || l->bytes > (uint64_t)size - l->at) SDL_strlcpy(l->why, gone, sizeof(l->why));
    else {
        l->len = (size_t)l->bytes;
        l->data = SDL_malloc(l->len + 1);
        if (!l->data) SDL_strlcpy(l->why, "there is no memory left for the file", sizeof(l->why));
        else if (SDL_SeekIO(io, (Sint64)l->at, SDL_IO_SEEK_SET) < 0 || (l->len && SDL_ReadIO(io, l->data, l->len) != l->len) || wyhash(l->data, l->len) != l->hash)
            SDL_strlcpy(l->why, gone, sizeof(l->why));
    }
    if (io) SDL_CloseIO(io);
}

// As sg_gpu_texture_from_png. What SDL cannot read stays a file, and whoever uploads it says what is wrong with it.
static void decode_png(Load *l) {
    SDL_Surface *loaded = SDL_LoadPNG_IO(SDL_IOFromConstMem(l->data, l->len), true);
    SDL_Surface *rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : NULL;
    SDL_DestroySurface(loaded);
    if (!rgba || rgba->pitch != rgba->w * 4) {
        SDL_DestroySurface(rgba);
        return;
    }
    SDL_free(l->data);
    l->picture = rgba;
    l->data = rgba->pixels;
    l->len = (size_t)rgba->pitch * (size_t)rgba->h;
}

// --- the threads ---

typedef struct Start { Loader *loader; int index; } Start;

static int SDLCALL work(void *userdata) {
    const Start start = *(Start *)userdata;
    free(userdata);
    Loader *s = start.loader;
    SDL_LockMutex(s->lock);
    for (;;) {
        while (!s->quit && (s->held || !s->waiting.first || s->stats.ready_bytes >= MAX_READY_BYTES)) SDL_WaitCondition(s->work, s->lock);
        if (s->quit) break;
        Load *l = remove_at(&s->waiting, &s->waiting.first);
        s->reading[start.index] = l;
        --s->stats.waiting;
        ++s->stats.reading;
        SDL_UnlockMutex(s->lock);

        read_bytes(l);
        if (l->why[0]) {
            SDL_free(l->data);
            l->data = NULL;
            l->len = 0;
        } else if (l->decode) decode_png(l);

        SDL_LockMutex(s->lock);
        s->reading[start.index] = NULL;
        --s->stats.reading;
        if (l->cancelled) {
            free_load(l);
            continue;
        }
        push(&s->ready, l);
        ++s->stats.ready;
        s->stats.ready_bytes += l->len;
        if (l->why[0]) ++s->stats.failed;
        else ++s->stats.loaded;
    }
    SDL_UnlockMutex(s->lock);
    return 0;
}

// --- a loader ---

uint64_t sausage_sdl_loader_open(uint32_t threads) {
    Loader *s = calloc(1, sizeof(Loader));
    if (!s) return sg_fail("assets.no_loader", "out of memory");
    s->waiting.end = &s->waiting.first;
    s->ready.end = &s->ready.first;
    s->lock = SDL_CreateMutex();
    s->work = SDL_CreateCondition();
    threads = SDL_clamp(threads, 1, MAX_THREADS);
    for (int i = 0; s->lock && s->work && i < (int)threads; ++i) {
        Start *start = malloc(sizeof(Start));
        if (!start) break;
        *start = (Start){ s, i };
        s->threads[i] = SDL_CreateThread(work, "sausage loader", start);
        if (!s->threads[i]) free(start);
    }
    if (s->threads[0] || s->threads[1]) return (uint64_t)(uintptr_t)s; // one is enough
    sg_fail("assets.no_loader", "%s", SDL_GetError());
    sausage_sdl_loader_close((uint64_t)(uintptr_t)s);
    return 0;
}

void sausage_sdl_loader_close(uint64_t loader) {
    Loader *s = loader_of(loader);
    if (!s) return;
    SDL_LockMutex(s->lock);
    s->quit = true;
    SDL_BroadcastCondition(s->work);
    SDL_UnlockMutex(s->lock);
    for (int i = 0; i < MAX_THREADS; ++i) SDL_WaitThread(s->threads[i], NULL);
    while (s->waiting.first) free_load(remove_at(&s->waiting, &s->waiting.first));
    while (s->ready.first) free_load(remove_at(&s->ready, &s->ready.first));
    free_load(s->taken);
    SDL_DestroyCondition(s->work);
    SDL_DestroyMutex(s->lock);
    free(s);
}

uint64_t sausage_sdl_loader_enqueue(
    uint64_t loader, const uint8_t *path, size_t path_len, const uint8_t *why, size_t why_len,
    uint64_t at, uint64_t bytes, uint64_t hash, uint32_t decode_png) {
    Loader *s = loader_of(loader);
    Load *l = calloc(1, sizeof(Load));
    if (!l) return 0;
    l->path = SDL_strndup((const char *)path, path_len);
    if (!l->path) {
        free_load(l);
        return 0;
    }
    l->at = at;
    l->bytes = bytes;
    l->hash = hash;
    l->decode = decode_png != 0;
    if (!path_len) SDL_snprintf(l->why, sizeof(l->why), "%.*s", (int)SDL_min(why_len, sizeof(l->why) - 1), (const char *)why);
    SDL_LockMutex(s->lock);
    const uint64_t token = l->token = ++s->last_token;
    if (path_len) {
        push(&s->waiting, l);
        ++s->stats.waiting;
        SDL_SignalCondition(s->work);
    } else {
        push(&s->ready, l);
        ++s->stats.ready;
        ++s->stats.failed;
    }
    SDL_UnlockMutex(s->lock);
    return token;
}

uint32_t sausage_sdl_loader_next(uint64_t loader, SgLoaded *out, size_t out_len) {
    Loader *s = loader_of(loader);
    if (!out_len) return 0;
    SDL_LockMutex(s->lock);
    Load *l = remove_at(&s->ready, &s->ready.first);
    if (l) {
        --s->stats.ready;
        s->stats.ready_bytes -= l->len;
        SDL_BroadcastCondition(s->work);
    }
    SDL_UnlockMutex(s->lock);
    if (!l) return 0;
    free_load(s->taken);
    s->taken = l;
    const bool ok = !l->why[0];
    *out = (SgLoaded){ .token = l->token, .bytes = ok ? l->len : strlen(l->why), .ok = ok };
    if (l->picture) {
        out->width = (uint32_t)l->picture->w;
        out->height = (uint32_t)l->picture->h;
    }
    return 1;
}

void sausage_sdl_loader_take(uint64_t loader, uint8_t *out, size_t out_len) {
    Loader *s = loader_of(loader);
    const Load *l = s->taken;
    if (!l) return;
    const size_t len = SDL_min(l->why[0] ? strlen(l->why) : l->len, out_len);
    if (len) memcpy(out, l->why[0] ? (const void *)l->why : l->data, len);
    free_load(s->taken);
    s->taken = NULL;
}

void sausage_sdl_loader_cancel(uint64_t loader, uint64_t token) {
    Loader *s = loader_of(loader);
    SDL_LockMutex(s->lock);
    Load *l = take_token(&s->waiting, token);
    if (l) --s->stats.waiting;
    else if ((l = take_token(&s->ready, token))) {
        --s->stats.ready;
        s->stats.ready_bytes -= l->len;
        SDL_BroadcastCondition(s->work);
    }
    bool found = l != NULL;
    for (int i = 0; i < MAX_THREADS; ++i) {
        // Its thread throws it away once it has it.
        if (!s->reading[i] || s->reading[i]->token != token || s->reading[i]->cancelled) continue;
        s->reading[i]->cancelled = true;
        found = true;
    }
    if (found) ++s->stats.cancelled;
    SDL_UnlockMutex(s->lock);
    free_load(l);
}

void sausage_sdl_loader_stats(uint64_t loader, SgLoaderStats *out, size_t out_len) {
    Loader *s = loader_of(loader);
    if (!out_len) return;
    SDL_LockMutex(s->lock);
    *out = s->stats;
    SDL_UnlockMutex(s->lock);
}

void sausage_sdl_loader_hold(uint64_t loader, uint32_t on) {
    Loader *s = loader_of(loader);
    SDL_LockMutex(s->lock);
    s->held = on != 0;
    SDL_BroadcastCondition(s->work);
    SDL_UnlockMutex(s->lock);
}
