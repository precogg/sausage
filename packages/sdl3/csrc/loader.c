#include "loader.h"
#include "patty.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#define MAX_THREADS 2
#define CLOSE_MS 2000u // nothing is lost with a read
// The game takes only a few assets each frame. The threads do not run further ahead of it than this: what is ready and what they
// are about to make come to no more, unless one alone is larger.
#ifndef MAX_READY_BYTES
#define MAX_READY_BYTES (256u << 20)
#endif
// No graphics card takes a larger picture.
#define MOST_SIDE 16384u
#define OGG_TIMES 16u // how much larger the samples of a sound are than its file, more or less
#define NO_MEMORY "there is no memory left for the file"
#define DAMAGED "the cooked file is gone or damaged"

// A pack that is open. It stays for as long as the generation lists it, or a load is still to be read from it.
typedef struct Mount {
    struct Mount *next;
    uint64_t id;
    SgPack *pack;
    uint32_t users; // such loads, and one more while it is listed
    bool listed;
} Mount;

typedef struct Load {
    struct Load *next;
    uint64_t token;
    char *path;
    Mount *mount; // NULL for a file of its own, and once it is read
    uint64_t bytes, hash, generation;
    uint64_t pixels, reserved; // bytes that the picture takes, and all that it may take while it is made
    bool decode, cancelled, pack_fault, starved;
    const SgSoundDecoder *sounds; // for a sound that is to be decoded, or a stream to be checked
    bool stream;
    uint64_t prepared, prepared_bytes; // its samples, which wait in the mixer's package

    char why[160]; // empty when it went well
    uint8_t *data;
    size_t len;
    SDL_Surface *picture; // holds `data`, if it was decoded
    SgAsset asset; // of one in a pack: its pieces are those below
    uint8_t pieces[];
} Load;

typedef struct Queue { Load *first, **end; } Queue;

typedef struct Loader {
    SDL_Thread *threads[MAX_THREADS];
    SDL_Mutex *lock; // for all below, up to `taken`
    SDL_Condition *work, *done;
    uint32_t alive, at_disk; // threads that have not ended, and those of them that may wait for a disk
    Queue waiting, ready;
    Queue dropped; // for a thread to free
    Load *reading[MAX_THREADS];
    bool held, quit;
    uint64_t last_token;
    Mount *mounts;
    SgLoaderStats stats;

    Load *taken; // for sausage_sdl_loader_take
    Load *given; // sounds whose file was taken, until the mixer has had its chance; only the caller's thread
    const SgSoundDecoder *sounds; // as above
    struct Loader *left; // the one that was left alone before this one
} Loader;

static _Thread_local struct { uint32_t packs, requests, reads; } starve; // only in tests
static bool starves(uint32_t *left) { return *left && (*left)--; }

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
    if (l->prepared) l->sounds->drop(l->prepared);
    SDL_free(l->path);
    free(l);
}

// For the caller's thread. A large free can take milliseconds, as that is when the C library gives memory back to the system, so a thread
// of the loader does it, before its next file. Not for sounds: the mixer may be gone by then.
static void drop_load(Loader *s, Load *l) {
    if (!l || l->prepared || l->len < 65536) {
        free_load(l);
        return;
    }
    SDL_LockMutex(s->lock);
    push(&s->dropped, l);
    // Not only one: that may be the thread that waits for room.
    SDL_BroadcastCondition(s->work);
    SDL_UnlockMutex(s->lock);
}

// The memory it holds.
static uint64_t held(const Load *l) { return l->len + l->prepared_bytes; }

// --- packs, with the lock held ---

// NULL, or a pack that nobody needs any more, for close_mount once the lock is given back.
static Mount *let_go(Loader *s, Mount *m) {
    if (!m || --m->users) return NULL;
    Mount **at = &s->mounts;
    while (*at != m) at = &(*at)->next;
    *at = m->next;
    --s->stats.mounts;
    return m;
}

static void close_mount(Mount *m) {
    if (!m) return;
    sg_pack_close(m->pack);
    free(m);
}

static Mount *mount_of(const Loader *s, uint64_t id) {
    Mount *m = s->mounts;
    while (m && (m->id != id || !m->listed)) m = m->next;
    return m;
}

// --- one file ---

static uint32_t u32be(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

// The bytes of its pixels, by what its header says. 0 for what is no PNG.
static uint64_t pixels_in(const uint8_t *png, size_t len, uint32_t *w, uint32_t *h) {
    *w = *h = 0;
    if (len < 24 || memcmp(png, "\x89PNG\r\n\x1a\n", 8) != 0 || memcmp(png + 12, "IHDR", 4) != 0) return 0;
    *w = u32be(png + 16);
    *h = u32be(png + 20);
    return (uint64_t)*w * *h * 4;
}

// Why nothing came of a pack. Only when that gave something else than it should is it at fault.
static void note(Load *l, SgRead got) {
    if (got == SG_READ) return;
    l->pack_fault = got == SG_PACK_FAULT;
    SDL_strlcpy(l->why, got == SG_NO_MEMORY ? NO_MEMORY : DAMAGED, sizeof(l->why));
}

// How much memory it may take, before any of that is taken.
static void look_ahead(Load *l, uint8_t *scratch) {
    uint8_t head[32];
    size_t n = 0;
    if (l->mount && (l->decode || l->sounds)) {
        n = sizeof(head);
        note(l, sg_asset_peek(l->mount->pack, &l->asset, head, &n, scratch));
    } else if (l->decode || l->sounds) {
        SDL_IOStream *io = SDL_IOFromFile(l->path, "rb");
        if (io) n = SDL_ReadIO(io, head, sizeof(head));
        if (io) SDL_CloseIO(io);
    }
    uint32_t w, h;
    l->reserved = SDL_min(l->bytes, 1ull << 40);
    if (l->decode) l->pixels = pixels_in(head, n, &w, &h);
    // Nobody has seen yet that these bytes are the right ones. If they are, `read_bytes` says that it is too large.
    if (l->decode && (w > MOST_SIDE || h > MOST_SIDE)) l->pixels = 0;
    // The decoder says later what it came to. A stream stays its file.
    if (l->sounds && !l->stream) l->reserved *= n >= 4 && memcmp(head, "OggS", 4) == 0 ? 1 + OGG_TIMES : 2;
    l->reserved = l->why[0] ? 0 : l->reserved + l->pixels;
}

// Whether there is room for it, with the lock held. One that is larger than all of it goes alone.
static bool fits(const Loader *s, const Load *l) {
    const uint64_t now = s->stats.ready_bytes + s->stats.reserved_bytes;
    return !now || (now <= MAX_READY_BYTES && l->reserved <= MAX_READY_BYTES - now);
}

static void read_bytes(Load *l, uint8_t *scratch) {
    SDL_IOStream *io = l->mount ? NULL : SDL_IOFromFile(l->path, "rb");
    // Nothing is allocated for a size that only the list of files says. That of an asset in a pack has as many pieces.
    if (!l->mount && (!io || SDL_GetIOSize(io) < 0 || (uint64_t)SDL_GetIOSize(io) != l->bytes)) SDL_strlcpy(l->why, DAMAGED, sizeof(l->why));
    else if (l->starved || !(l->data = SDL_malloc((size_t)l->bytes + 1))) SDL_strlcpy(l->why, NO_MEMORY, sizeof(l->why));
    else {
        l->len = (size_t)l->bytes;
        // A pack looks at the hash itself, and at more than that.
        if (l->mount) note(l, sg_asset_read(l->mount->pack, &l->asset, l->data, l->len, scratch));
        else if ((l->len && SDL_ReadIO(io, l->data, l->len) != l->len) || sg_wyhash(l->data, l->len) != l->hash) SDL_strlcpy(l->why, DAMAGED, sizeof(l->why));
        if (!l->why[0] && l->decode) {
            uint32_t w, h;
            const uint64_t pixels = pixels_in(l->data, l->len, &w, &h);
            if (w > MOST_SIDE || h > MOST_SIDE) SDL_snprintf(l->why, sizeof(l->why), "the picture has %u by %u pixels, and %u are the most", w, h, MOST_SIDE);
            // It has to be the one that there is room for. If not, the file had other bytes when its first ones were looked at.
            else if (pixels != l->pixels) {
                l->pack_fault = l->mount != NULL;
                SDL_strlcpy(l->why, DAMAGED, sizeof(l->why));
            }
        }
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

// It stays the thread's own. With it a thread has all that it unpacks with, so that nobody runs out of memory in the middle of a pack.
typedef struct Start { Loader *loader; int index; uint8_t scratch[SG_SCRATCH]; } Start;

static int SDLCALL work(void *userdata) {
    Start *start = userdata;
    Loader *s = start->loader;
    SDL_LockMutex(s->lock);
    for (;;) {
        while (!s->quit && !s->dropped.first && (s->held || !s->waiting.first || s->stats.ready_bytes >= MAX_READY_BYTES)) SDL_WaitCondition(s->work, s->lock);
        if (s->quit) break;
        if (s->dropped.first) {
            Load *l = remove_at(&s->dropped, &s->dropped.first);
            SDL_UnlockMutex(s->lock);
            free_load(l);
            SDL_LockMutex(s->lock);
            continue;
        }
        Load *l = remove_at(&s->waiting, &s->waiting.first);
        s->reading[start->index] = l;
        --s->stats.waiting;
        ++s->stats.reading;
        ++s->at_disk;
        SDL_UnlockMutex(s->lock);

        look_ahead(l, start->scratch);
        SDL_LockMutex(s->lock);
        while (!s->quit && !l->cancelled && !fits(s, l)) SDL_WaitCondition(s->work, s->lock);
        bool wanted = !s->quit && !l->cancelled;
        if (!wanted) l->reserved = 0;
        s->stats.reserved_bytes += l->reserved;
        SDL_UnlockMutex(s->lock);

        if (wanted && !l->why[0]) read_bytes(l, start->scratch);
        // All that it needs of the pack is in memory now.
        SDL_LockMutex(s->lock);
        Mount *gone = let_go(s, l->mount);
        l->mount = NULL;
        if (gone) {
            // A disk that hangs can hang here too.
            SDL_UnlockMutex(s->lock);
            close_mount(gone);
            SDL_LockMutex(s->lock);
        }
        --s->at_disk;
        // Whoever closed the loader may not have waited for this thread, and then the mixer is gone.
        wanted = wanted && !s->quit && !l->cancelled;
        SDL_UnlockMutex(s->lock);

        if (l->why[0] || !wanted) {}
        else if (l->decode) decode_png(l);
        else if (l->stream && l->sounds) l->sounds->check_stream(l->data, l->len, l->hash, l->why, sizeof l->why);
        else if (l->sounds) l->prepared = l->sounds->prepare(l->data, l->len, l->hash, &l->prepared_bytes, 1);
        if (l->why[0]) {
            SDL_free(l->data);
            l->data = NULL;
            l->len = 0;
        }

        SDL_LockMutex(s->lock);
        s->reading[start->index] = NULL;
        --s->stats.reading;
        s->stats.reserved_bytes -= l->reserved;
        // The other one may wait for this room.
        SDL_BroadcastCondition(s->work);
        if (l->cancelled || !wanted) {
            free_load(l);
            continue;
        }
        push(&s->ready, l);
        ++s->stats.ready;
        s->stats.ready_bytes += held(l);
        if (l->why[0]) ++s->stats.failed;
        else ++s->stats.loaded;
    }
    --s->alive;
    SDL_BroadcastCondition(s->done);
    SDL_UnlockMutex(s->lock);
    free(start);
    return 0;
}

// SDL_CreateThread does not look whether there was memory for what it passes on, and without that `work` would start with NULL.
static SDL_Thread *begin(Start *start) {
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Thread *t = NULL;
    if (props && SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)work) &&
        SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, "sausage loader") &&
        SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, start)) t = SDL_CreateThreadWithProperties(props);
    SDL_DestroyProperties(props);
    return t;
}

// --- a loader ---

uint64_t sausage_sdl_loader_open(uint32_t threads) {
    Loader *s = calloc(1, sizeof(Loader));
    if (!s) return sg_fail("assets.no_loader", "out of memory");
    s->waiting.end = &s->waiting.first;
    s->ready.end = &s->ready.first;
    s->dropped.end = &s->dropped.first;
    s->lock = SDL_CreateMutex();
    s->work = SDL_CreateCondition();
    s->done = SDL_CreateCondition();
    threads = SDL_clamp(threads, 1, MAX_THREADS);
    for (int i = 0; s->lock && s->work && s->done && i < (int)threads; ++i) {
        Start *start = malloc(sizeof(Start));
        if (!start) break;
        start->loader = s;
        start->index = i;
        SDL_LockMutex(s->lock);
        s->threads[i] = begin(start);
        if (s->threads[i]) ++s->alive;
        else free(start);
        SDL_UnlockMutex(s->lock);
    }
    if (s->threads[0] || s->threads[1]) return (uint64_t)(uintptr_t)s; // one is enough
    sg_fail("assets.no_loader", "%s", SDL_GetError());
    sausage_sdl_loader_close((uint64_t)(uintptr_t)s);
    return 0;
}

uint32_t sausage_sdl_loader_close(uint64_t loader) {
    Loader *s = loader_of(loader);
    if (!s) return 1;
    const uint64_t end = SDL_GetTicks() + CLOSE_MS;
    SDL_LockMutex(s->lock);
    s->quit = true;
    SDL_BroadcastCondition(s->work);
    // One that decodes comes to its end by itself, and is in the mixer's code until then. One that waits for a disk may never. None
    // begins with another file now, so `at_disk` only falls, and a thread that ends says so.
    while (s->alive) {
        const uint64_t now = SDL_GetTicks();
        if (now < end) SDL_WaitConditionTimeout(s->done, s->lock, (Sint32)(end - now));
        else if (s->at_disk < s->alive) SDL_WaitCondition(s->done, s->lock);
        else break;
    }
    const bool ended = !s->alive;
    SDL_UnlockMutex(s->lock);
    if (!ended) {
        // The threads still use the loader, its packs and what was asked for. So all of it stays until the program ends. The list is for
        // whoever looks for lost memory: that is what nobody knows of any more.
        static void *left;
        s->left = SDL_SetAtomicPointer(&left, s);
        for (int i = 0; i < MAX_THREADS; ++i) SDL_DetachThread(s->threads[i]);
        return sg_fail("assets.slow_disk", "the disk did not finish reading a file of the game in %u seconds", CLOSE_MS / 1000);
    }
    for (int i = 0; i < MAX_THREADS; ++i) SDL_WaitThread(s->threads[i], NULL);
    while (s->waiting.first) {
        close_mount(let_go(s, s->waiting.first->mount));
        free_load(remove_at(&s->waiting, &s->waiting.first));
    }
    sausage_sdl_loader_publish(loader, 0, NULL, 0);
    while (s->ready.first) free_load(remove_at(&s->ready, &s->ready.first));
    while (s->dropped.first) free_load(remove_at(&s->dropped, &s->dropped.first));
    free_load(s->taken);
    sausage_sdl_loader_settle(loader);
    SDL_DestroyCondition(s->work);
    SDL_DestroyCondition(s->done);
    SDL_DestroyMutex(s->lock);
    free(s);
    return 1;
}

uint32_t sausage_sdl_loader_mount(
    uint64_t loader, uint64_t mount, const uint8_t *path, size_t path_len, uint64_t start,
    const uint8_t *head, size_t head_len, uint32_t strict, uint8_t *code, size_t code_len) {
    Loader *s = loader_of(loader);
    const char *why = mount ? "pack.no_memory" : "pack.bad_request";
    Mount *m = mount && !starves(&starve.packs) ? malloc(sizeof(Mount)) : NULL;
    char *name = m ? SDL_strndup((const char *)path, path_len) : NULL;
    SgPack *pack = name ? sg_pack_open(name, start, head, head_len, strict, &why) : NULL;
    SDL_free(name);
    if (!pack) {
        SDL_strlcpy((char *)code, why, code_len);
        free(m);
        return 0;
    }
    SDL_LockMutex(s->lock);
    *m = (Mount){ .next = s->mounts, .id = mount, .pack = pack, .users = 1, .listed = true };
    s->mounts = m;
    ++s->stats.mounts;
    SDL_UnlockMutex(s->lock);
    return 1;
}

void sausage_sdl_loader_publish(uint64_t loader, uint64_t generation, const uint64_t *mounts, size_t mount_count) {
    Loader *s = loader_of(loader);
    Mount *gone = NULL;
    SDL_LockMutex(s->lock);
    s->stats.generation = generation;
    for (Mount *m = s->mounts, *next; m; m = next) {
        next = m->next;
        bool stays = !m->listed;
        for (size_t i = 0; i < mount_count; ++i) stays = stays || mounts[i] == m->id;
        if (stays) continue;
        m->listed = false;
        if (!let_go(s, m)) continue;
        m->next = gone;
        gone = m;
    }
    SDL_UnlockMutex(s->lock);
    while (gone) {
        Mount *m = gone;
        gone = m->next;
        close_mount(m);
    }
}

uint64_t sausage_sdl_loader_enqueue(
    uint64_t loader, const uint8_t *path, size_t path_len, const uint8_t *why, size_t why_len,
    uint64_t mount, uint64_t bytes, uint64_t hash, const uint8_t *sha256, size_t sha256_len, const uint8_t *pieces, size_t pieces_len,
    uint32_t decode) {
    Loader *s = loader_of(loader);
    // Before anything is allocated for it. A file has no pieces.
    if (decode > SG_CHECK_STREAM || (mount ? sha256_len != 32 || pieces_len > (size_t)SG_MOST_PIECES * SG_PIECE : sha256_len || pieces_len)) return 0;
    Load *l = starves(&starve.requests) ? NULL : calloc(1, sizeof(Load) + pieces_len);
    if (!l) return 0;
    l->starved = starves(&starve.reads);
    if (mount) {
        l->asset = (SgAsset){ .bytes = bytes, .hash = hash, .pieces = l->pieces, .pieces_len = pieces_len };
        memcpy(l->asset.sha256, sha256, 32);
        if (pieces_len) memcpy(l->pieces, pieces, pieces_len);
    } else if (!(l->path = SDL_strndup((const char *)path, path_len))) {
        free_load(l);
        return 0;
    }
    l->bytes = bytes;
    l->hash = hash;
    l->decode = decode == SG_DECODE_PNG;
    l->stream = decode == SG_CHECK_STREAM;
    l->sounds = decode == SG_DECODE_SOUND || l->stream ? s->sounds : NULL;
    if (!path_len && !mount) SDL_snprintf(l->why, sizeof(l->why), "%.*s", (int)SDL_min(why_len, sizeof(l->why) - 1), (const char *)why);
    SDL_LockMutex(s->lock);
    if (mount) {
        l->mount = mount_of(s, mount);
        // Our own copy is looked at, so nobody can change it after that. Only this thread takes a pack off the list, so it stays meanwhile.
        SDL_UnlockMutex(s->lock);
        if (l->mount && !sg_asset_sound(l->mount->pack, &l->asset)) {
            free_load(l);
            return 0;
        }
        SDL_LockMutex(s->lock);
        if (l->mount) ++l->mount->users;
        else SDL_strlcpy(l->why, "its pack is not there any more", sizeof(l->why));
    }
    const uint64_t token = l->token = ++s->last_token;
    l->generation = s->stats.generation;
    if (!l->why[0]) {
        push(&s->waiting, l);
        ++s->stats.waiting;
        // Not only one: that may be the thread that waits for room.
        SDL_BroadcastCondition(s->work);
    } else {
        push(&s->ready, l);
        ++s->stats.ready;
        ++s->stats.failed;
    }
    SDL_UnlockMutex(s->lock);
    return token;
}

uint32_t sausage_sdl_loader_try_next(uint64_t loader, uint64_t max_bytes, uint32_t alone, SgLoaded *out, size_t out_len) {
    Loader *s = loader_of(loader);
    if (!out_len) return 0;
    SDL_LockMutex(s->lock);
    // Before anything is taken: what is left lying keeps its place, and counts in `ready_bytes` as before.
    const bool goes = s->ready.first && (alone || held(s->ready.first) <= max_bytes);
    Load *l = goes ? remove_at(&s->ready, &s->ready.first) : NULL;
    if (l) {
        --s->stats.ready;
        s->stats.ready_bytes -= held(l);
        SDL_BroadcastCondition(s->work);
    }
    SDL_UnlockMutex(s->lock);
    if (!l) return 0;
    drop_load(s, s->taken);
    s->taken = l;
    const bool ok = !l->why[0];
    *out = (SgLoaded){ .token = l->token, .bytes = ok ? l->len : strlen(l->why), .ok = ok, .pack_fault = l->pack_fault, .held = held(l), .generation = l->generation };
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
    if (l->prepared) {
        // The caller has the file now, and is about to load it.
        SDL_free(s->taken->data);
        s->taken->data = NULL;
        s->taken->next = s->given;
        s->given = s->taken;
    } else drop_load(s, s->taken);
    s->taken = NULL;
}

void sausage_sdl_loader_sounds(uint64_t loader, uint64_t decoder) {
    const SgSoundDecoder *d = (const SgSoundDecoder *)(uintptr_t)decoder;
    loader_of(loader)->sounds = d && d->size == sizeof *d ? d : NULL;
}

void sausage_sdl_loader_settle(uint64_t loader) {
    Loader *s = loader_of(loader);
    while (s->given) {
        Load *l = s->given;
        s->given = l->next;
        free_load(l);
    }
}

void sausage_sdl_loader_cancel(uint64_t loader, uint64_t token) {
    Loader *s = loader_of(loader);
    SDL_LockMutex(s->lock);
    Load *l = take_token(&s->waiting, token);
    Mount *gone = NULL;
    if (l) {
        --s->stats.waiting;
        gone = let_go(s, l->mount);
    } else if ((l = take_token(&s->ready, token))) {
        --s->stats.ready;
        s->stats.ready_bytes -= held(l);
        SDL_BroadcastCondition(s->work);
    }
    bool found = l != NULL;
    for (int i = 0; i < MAX_THREADS; ++i) {
        // Its thread throws it away once it has it.
        if (!s->reading[i] || s->reading[i]->token != token || s->reading[i]->cancelled) continue;
        s->reading[i]->cancelled = true;
        found = true;
        SDL_BroadcastCondition(s->work);
    }
    if (found) ++s->stats.cancelled;
    SDL_UnlockMutex(s->lock);
    close_mount(gone);
    drop_load(s, l);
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

void sausage_sdl_loader_starve(uint32_t packs, uint32_t requests, uint32_t reads) {
    starve.packs = packs;
    starve.requests = requests;
    starve.reads = reads;
}
