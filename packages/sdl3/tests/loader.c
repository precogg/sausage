/*
 * csrc/loader.c while the packs under it change (ADR 0089, section 3.1), how much memory it takes, what it makes of requests that are wrong,
 * of a lack of memory and of a disk that lies, and how it closes when a disk hangs (ADR 0099). Run with bun packages/sdl3/tests/loader.ts, which gives a folder to write to and makes MAX_READY_BYTES small.
 */
#include <SDL3/SDL.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <errno.h>
#include <unistd.h>
#endif
#include <stdlib.h>

// Memory that runs out: `fails_in` counts down with each allocation on any thread, SDL's too, and the one that gets it to 0 fails.
static SDL_AtomicInt fails_in, failed;
static bool lean(void) {
    if (SDL_GetAtomicInt(&fails_in) <= 0 || SDL_AddAtomicInt(&fails_in, -1) != 1) return false;
    SDL_AddAtomicInt(&failed, 1);
    return true;
}
static void *SDLCALL lean_malloc(size_t n) { return lean() ? NULL : malloc(n); }
static void *SDLCALL lean_calloc(size_t n, size_t m) { return lean() ? NULL : calloc(n, m); }
static void *SDLCALL lean_realloc(void *was, size_t n) { return lean() ? NULL : realloc(was, n); }
static void SDLCALL lean_free(void *p) { free(p); }

// A disk that lies: so many of the reads that get the byte at `lie_at` of a file see `lie` added to it.
static SDL_AtomicInt lies;
static uint64_t lie_at;
static uint8_t lie;
static void lied(uint8_t *out, uint64_t at, int64_t got) {
    if (lie_at >= at && got > 0 && lie_at - at < (uint64_t)got && SDL_GetAtomicInt(&lies) > 0 && SDL_AddAtomicInt(&lies, -1) > 0) out[lie_at - at] += lie;
}
// So many reads do not work, for this reason of the system's.
static SDL_AtomicInt errors;
static int error_is;

// A disk that does not answer: whoever reads from a pack, or closes one, waits here for as long as these say so.
static SDL_AtomicInt reads_hang, closes_hang, hanging;
static SDL_AtomicInt answered; // so many reads still get their answer first
static void ask_disk(SDL_AtomicInt *hang) {
    if (!SDL_GetAtomicInt(hang) || SDL_AddAtomicInt(&answered, -1) > 0) return;
    SDL_AddAtomicInt(&hanging, 1);
    while (SDL_GetAtomicInt(hang)) SDL_Delay(1);
    SDL_AddAtomicInt(&hanging, -1);
}
#ifdef _WIN32
static BOOL slow_read(HANDLE file, void *out, DWORD len, DWORD *got, OVERLAPPED *where) {
    ask_disk(&reads_hang);
    if (SDL_GetAtomicInt(&errors) > 0 && SDL_AddAtomicInt(&errors, -1) > 0) { SetLastError((DWORD)error_is); return FALSE; }
    const BOOL done = ReadFile(file, out, len, got, where);
    if (done) lied(out, (uint64_t)where->OffsetHigh << 32 | where->Offset, *got);
    return done;
}
static BOOL slow_close(HANDLE file) { ask_disk(&closes_hang); return CloseHandle(file); }
#define ReadFile slow_read
#define CloseHandle slow_close
#else
static ssize_t slow_read(int file, void *out, size_t len, off_t at) {
    ask_disk(&reads_hang);
    if (SDL_GetAtomicInt(&errors) > 0 && SDL_AddAtomicInt(&errors, -1) > 0) { errno = error_is; return -1; }
    const ssize_t got = pread(file, out, len, at);
    lied(out, (uint64_t)at, got);
    return got;
}
static int slow_close(int file) { ask_disk(&closes_hang); return close(file); }
#define pread slow_read
#define close slow_close
#endif
// Pictures that were freed: by the thread that runs the tests, and by all.
static SDL_ThreadID tester;
static SDL_AtomicInt freed_here, freed;
static void see_destroy(SDL_Surface *picture) {
    if (SDL_GetCurrentThreadID() == tester) SDL_AddAtomicInt(&freed_here, 1);
    SDL_DestroySurface(picture);
    SDL_AddAtomicInt(&freed, 1);
}
#define SDL_DestroySurface see_destroy
#define malloc lean_malloc
#define calloc lean_calloc
#include "../csrc/patty.c"
#undef close
#include "../csrc/loader.c"
#undef malloc
#undef calloc
#undef SDL_DestroySurface

#include <stdarg.h>
#include <stdio.h>
#ifdef __linux__
#include <dirent.h>
#endif

// `assert` that nobody can switch off.
#define CHECK(x) ((x) ? (void)0 : (fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #x, doing), exit(1)))
#include "made.h"
#define FILES 6
#define ROUNDS 300u

static const char *doing = "start", *folder;
static uint64_t loader;
static uint32_t slow_disks; // how often the loader said so
static bool may_fail;

uint32_t sg_fail(const char *code, const char *fmt, ...) {
    if (strcmp(code, "assets.slow_disk") == 0) { ++slow_disks; return 0; }
    if (may_fail) return 0;
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "%s: ", code);
    vfprintf(stderr, fmt, args);
    va_end(args);
    exit(1);
}

static uint64_t next(uint64_t *seed) {
    *seed ^= *seed << 13;
    *seed ^= *seed >> 7;
    return *seed ^= *seed << 17;
}
static const char *path_of(const char *kind, uint64_t n) {
    static char path[1024];
    snprintf(path, sizeof(path), "%s/%s%llu", folder, kind, (unsigned long long)n);
    return path;
}
static void save(const char *path, const uint8_t *data, size_t len) {
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(data, 1, len, f) == len);
    CHECK(fclose(f) == 0);
}
static SgLoaderStats stats(void) {
    SgLoaderStats s;
    sausage_sdl_loader_stats(loader, &s, 1);
    return s;
}

// --- packs whose every file says which pack it is from ---

// From nothing to several chunks.
static const uint32_t sizes[FILES] = { 0, 8, 4096, 65536, 65544, 200000 };

static Asset files[FILES]; // of the newest pack

static uint32_t mount_as(uint64_t n, const char *path, uint32_t strict, char code[32]) {
    memset(code, 0, 32);
    return sausage_sdl_loader_mount(loader, n, (const uint8_t *)path, strlen(path), 0, whole, HEADER, strict, (uint8_t *)code, 32);
}
static void mount_whole(uint64_t n, uint32_t strict) {
    pack_end();
    const char *path = path_of("pack", n);
    save(path, whole, whole_len);
    char code[32];
    if (!mount_as(n, path, strict, code)) {
        doing = code;
        CHECK(false);
    }
}
// Mounts pack `n`, all of whose files are the number `n`, again and again.
static void mount(uint64_t n) {
    static uint8_t data[200000];
    for (uint32_t k = 0; k + 8 <= sizeof(data); k += 8) put64(data + k, n);
    pack_begin();
    for (int i = 0; i < FILES; ++i) files[i] = pack_add(data, sizes[i], (uint32_t)i);
    mount_whole(n, n % 2);
}
static uint64_t ask_for(uint64_t n, const Asset *a, uint32_t decode) {
    return sausage_sdl_loader_enqueue(loader, NULL, 0, NULL, 0, n, a->bytes, a->hash, a->sha256, 32, a->pieces, a->pieces_len, decode);
}
// Asks for file `i` of pack `n`, which is the newest.
static uint64_t ask(uint64_t n, uint32_t i) { return ask_for(n, &files[i], SG_AS_IT_IS); }
static uint64_t ask_file(const char *path, uint64_t bytes, uint64_t hash, uint32_t decode) {
    return sausage_sdl_loader_enqueue(loader, (const uint8_t *)path, strlen(path), NULL, 0, 0, bytes, hash, NULL, 0, NULL, 0, decode);
}

// --- another generation, again and again ---

// What came back: whole, and all of it from the pack of its own generation, however late that was. Returns how many there were.
static uint32_t take_all(uint64_t newest, uint32_t *late) {
    static uint8_t data[200000];
    uint32_t taken = 0;
    SgLoaded l;
    for (;;) {
        // What does not fit in 7 bytes stays, whatever the threads add meanwhile. Only the empty file goes, and one of 8 bytes is the next.
        const uint32_t ready = stats().ready;
        if (sausage_sdl_loader_try_next(loader, 7, 0, &l, 1)) CHECK(!l.bytes && !l.held);
        else {
            CHECK(stats().ready >= ready);
            if (!sausage_sdl_loader_try_next(loader, UINT64_MAX, 1, &l, 1)) break;
        }
        CHECK(l.ok && l.bytes <= sizeof(data) && l.generation && l.generation <= newest);
        sausage_sdl_loader_take(loader, data, l.bytes);
        for (size_t k = 0; k < l.bytes; k += 8) CHECK(u64_at(data + k) == l.generation);
        if (l.generation != newest) ++*late;
        ++taken;
    }
    return taken;
}

static void switches(void) {
    doing = "switches";
    loader = sausage_sdl_loader_open(2);
    CHECK(loader);
    uint64_t seed = 0x5a5a;
    uint32_t asked = 3, taken = 0, late = 0, most = 0;
    // An old one stays open for exactly as long as something is still to be read from it.
    sausage_sdl_loader_hold(loader, 1);
    for (uint64_t n = 1; n <= 2; ++n) {
        mount(n);
        sausage_sdl_loader_publish(loader, n, &n, 1);
        CHECK(stats().mounts == n);
        if (n == 1) for (uint32_t i = 0; i < 3; ++i) ask(n, i);
    }
    CHECK(remove(path_of("pack", 1)) == 0);
    sausage_sdl_loader_hold(loader, 0);
    for (int k = 0; k < 5000 && stats().ready < 3; ++k) SDL_Delay(1);
    CHECK(stats().mounts == 1 && (taken = take_all(2, &late)) == 3 && late == 3);

    for (uint64_t n = 3; n <= ROUNDS; ++n) {
        mount(n);
        sausage_sdl_loader_publish(loader, n, &n, 1);
        // A store takes the old one away while it is read. Windows lets go of the name once it is closed.
        CHECK(remove(path_of("pack", n - 1)) == 0);
        uint64_t tokens[24];
        const uint32_t some = 1 + (uint32_t)(next(&seed) % 24);
        for (uint32_t i = 0; i < some; ++i) CHECK((tokens[i] = ask(n, (uint32_t)(next(&seed) % FILES))));
        asked += some;
        if (n % 3 == 0) sausage_sdl_loader_cancel(loader, tokens[next(&seed) % some]);
        if (n % 7 == 0) SDL_Delay(1);
        if (n % 2 == 0) taken += take_all(n, &late);
        const uint32_t open = stats().mounts;
        if (open > most) most = open;
    }
    // A pack that is gone gives no file, and says so.
    const uint64_t gone = ask(ROUNDS - 1, 0);
    uint32_t refused = 0;
    static uint8_t data[200000];
    for (SgLoaderStats s = stats(); s.waiting + s.reading + s.ready; s = stats()) {
        // The threads stop when nobody takes what is ready.
        SgLoaded l;
        if (!sausage_sdl_loader_try_next(loader, UINT64_MAX, 1, &l, 1)) { SDL_Delay(1); continue; }
        refused += l.token == gone && !l.ok && !l.pack_fault;
        sausage_sdl_loader_take(loader, data, sizeof(data));
        ++taken;
    }
    SgLoaderStats s = stats();
    CHECK(refused == 1 && taken + s.cancelled == asked + 1 && s.failed == 1);
    // All old packs are closed, as nothing is on its way from them.
    CHECK(s.mounts == 1 && s.generation == ROUNDS && s.reserved_bytes == 0 && s.ready_bytes == 0);
    printf("%u generations, %u loads, %u of them of an older one, %u packs open at most\n", ROUNDS, asked, late, most);

    // What was mounted and then not published goes with the next one that is.
    mount(ROUNDS + 1);
    CHECK(stats().mounts == 2);
    const uint64_t last = ROUNDS;
    sausage_sdl_loader_publish(loader, ROUNDS, &last, 1);
    CHECK(stats().mounts == 1);
    // Closing with work left waits for nobody, and closes all.
    sausage_sdl_loader_hold(loader, 1);
    for (int i = 0; i < 20; ++i) ask(ROUNDS, 0);
    CHECK(sausage_sdl_loader_close(loader));
    for (int i = 0; i < 20; ++i) {
        loader = sausage_sdl_loader_open(2);
        mount(ROUNDS);
        sausage_sdl_loader_publish(loader, 1, &last, 1);
        for (uint32_t k = 0; k < 30; ++k) ask(ROUNDS, k % FILES);
        if (i % 2) SDL_Delay(1);
        CHECK(sausage_sdl_loader_close(loader));
    }
}

// --- how much memory ---

static uint64_t ask_picture(const char *path) {
    size_t len = 0;
    void *file = SDL_LoadFile(path, &len);
    CHECK(file);
    const uint64_t hash = sg_wyhash(file, len);
    SDL_free(file);
    return ask_file(path, len, hash, SG_DECODE_PNG);
}
static const char *paint(uint32_t n, int side) {
    SDL_Surface *s = SDL_CreateSurface(side, side, SDL_PIXELFORMAT_RGBA32);
    CHECK(s && SDL_FillSurfaceRect(s, NULL, n * 0x01010101u));
    const char *path = path_of("picture", n);
    CHECK(SDL_SavePNG(s, path));
    SDL_DestroySurface(s);
    return path;
}

// Waits until one is ready, and sees all the while that the threads keep to their room.
static SgLoaded wait_for_one(void) {
    for (int k = 0; k < 20000; ++k) {
        const SgLoaderStats s = stats();
        // More than that is one alone, which is being made or is ready.
        CHECK(s.ready_bytes + s.reserved_bytes <= MAX_READY_BYTES || !s.ready_bytes || (s.ready == 1 && !s.reserved_bytes));
        SgLoaded l;
        if (sausage_sdl_loader_try_next(loader, UINT64_MAX, 1, &l, 1)) return l;
        SDL_Delay(1);
    }
    CHECK(!"nothing came");
    exit(1);
}

static void room(void) {
    doing = "room";
    loader = sausage_sdl_loader_open(2);
    static uint8_t data[1 << 16];
    // Two of them fit. The threads have to know that before they decode the next two.
    for (uint32_t n = 0; n < 8; ++n) ask_picture(paint(n, 512));
    for (int calm = 0; calm < 50; ++calm) {
        const SgLoaderStats s = stats();
        CHECK(s.ready_bytes + s.reserved_bytes <= MAX_READY_BYTES && s.ready <= 2);
        if (s.ready < 2) calm = 0;
        SDL_Delay(1);
    }
    // One byte too few for the first: it stays, and its memory counts as before, so that the threads go on waiting. Alone it may go.
    const SgLoaderStats full = stats();
    SgLoaded none = {0};
    CHECK(!sausage_sdl_loader_try_next(loader, 512 * 512 * 4 - 1, 0, &none, 1) && !none.token);
    SDL_Delay(5);
    CHECK(stats().ready == 2 && stats().ready_bytes == full.ready_bytes && stats().waiting + stats().reading == full.waiting + full.reading);
    for (int i = 0; i < 8; ++i) {
        const SgLoaded l = wait_for_one();
        CHECK(l.ok && l.width == 512 && l.height == 512 && l.bytes == 512 * 512 * 4);
        sausage_sdl_loader_take(loader, data, sizeof(data));
    }
    // One that is larger than all the room goes when nothing else is there, and others go on after it.
    const uint64_t large = ask_picture(paint(8, 1024)), small = ask_picture(paint(9, 64));
    for (int i = 0; i < 2; ++i) {
        const SgLoaded l = wait_for_one();
        CHECK(l.ok && ((l.token == large && l.width == 1024) || (l.token == small && l.width == 64)));
        sausage_sdl_loader_take(loader, data, sizeof(data));
    }
    // One that waits for room can be called off.
    for (uint32_t n = 0; n < 2; ++n) ask_picture(paint(n, 512));
    while (stats().ready < 2) SDL_Delay(1);
    const uint64_t third = ask_picture(paint(2, 512));
    while (!stats().reading) SDL_Delay(1);
    // The other thread goes on with what does fit, whichever of the two began to wait first.
    const char *little = paint(9, 16);
    enum { LITTLE = 60 };
    for (uint32_t n = 3; n < 3 + LITTLE; ++n) {
        sausage_sdl_loader_hold(loader, 1);
        sausage_sdl_loader_hold(loader, 0);
        if (n % 2) SDL_DelayNS(100000);
        ask_picture(little);
        for (int k = 0; k < 5000 && stats().ready < n; ++k) SDL_Delay(1);
        CHECK(stats().ready == n && stats().reading == 1);
    }
    sausage_sdl_loader_cancel(loader, third);
    while (stats().reading) SDL_Delay(1);
    CHECK(stats().cancelled == 1 && stats().ready == 2 + LITTLE && stats().reserved_bytes == 0);
    for (int i = 0; i < 2 + LITTLE; ++i) { wait_for_one(); sausage_sdl_loader_take(loader, data, sizeof(data)); }
    const int small_ones = 1 + LITTLE; // under 64 KiB
    CHECK(SDL_GetAtomicInt(&freed_here) == small_ones);

    // Large ones are freed by the loader's threads: taken, given up for the next one, and called off, also while the threads are held.
    const int taken = SDL_GetAtomicInt(&freed);
    uint64_t called[2];
    for (uint32_t n = 0; n < 2; ++n) called[n] = ask_picture(paint(n, 512));
    while (stats().ready < 2) SDL_Delay(1);
    sausage_sdl_loader_hold(loader, 1);
    for (int i = 0; i < 2; ++i) sausage_sdl_loader_cancel(loader, called[i]);
    CHECK(stats().ready == 0 && stats().ready_bytes == 0);
    while (SDL_GetAtomicInt(&freed) < taken + 2) SDL_Delay(1);
    sausage_sdl_loader_hold(loader, 0);
    for (uint32_t n = 0; n < 2; ++n) ask_picture(paint(n, 512));
    for (int i = 0; i < 2; ++i) wait_for_one();
    sausage_sdl_loader_take(loader, data, sizeof(data));
    while (SDL_GetAtomicInt(&freed) < taken + 4) SDL_Delay(1);
    CHECK(SDL_GetAtomicInt(&freed_here) == small_ones);

    // A few bytes that claim to be a picture of many gigabytes, and a header with nothing behind it.
    size_t len = 0;
    uint8_t *png = SDL_LoadFile(paint(3, 16), &len);
    CHECK(png && len > 64);
    const uint32_t claims[2] = { 60000, 200 };
    for (int i = 0; i < 2; ++i) {
        for (int k = 0; k < 4; ++k) png[16 + k] = png[20 + k] = (uint8_t)(claims[i] >> (24 - 8 * k));
        const char *path = path_of("claim", (uint64_t)i);
        save(path, png, len);
        ask_picture(path);
        const SgLoaded l = wait_for_one();
        memset(data, 0, sizeof(data));
        sausage_sdl_loader_take(loader, data, sizeof(data));
        // The second stays a file, for whoever uploads it to refuse.
        CHECK(i ? l.ok && !l.width && l.bytes == len : !l.ok && strstr((char *)data, "60000 by 60000"));
    }
    SDL_free(png);
    CHECK(stats().reserved_bytes == 0 && stats().ready_bytes == 0);
    CHECK(sausage_sdl_loader_close(loader));
}

// --- what can go wrong with one asset ---

enum { PLAIN, PACKED, NOTHING, PICTURE, HUGE_ONE, ODDS };
static Asset odd[ODDS];
static uint8_t odd_data[ODDS][70000];
static uint8_t given[1 << 20];

// Opens a loader with a pack of one asset of each kind.
static void open_odd(uint64_t n, uint32_t threads, uint32_t strict) {
    for (int i = 0; i < 70000; ++i) odd_data[PLAIN][i] = odd_data[PACKED][i] = (uint8_t)(i * 7 + i / 256);
    size_t len = 0;
    uint8_t *png = SDL_LoadFile(paint(1, 64), &len);
    CHECK(png && len < 70000);
    memcpy(odd_data[PICTURE], png, len);
    memcpy(odd_data[HUGE_ONE], png, len);
    SDL_free(png);
    for (int k = 0; k < 4; ++k) odd_data[HUGE_ONE][16 + k] = odd_data[HUGE_ONE][20 + k] = (uint8_t)(60000u >> (24 - 8 * k));
    pack_begin();
    odd[PLAIN] = pack_add(odd_data[PLAIN], 70000, 0);
    odd[PACKED] = pack_add(odd_data[PACKED], 70000, 3);
    odd[NOTHING] = pack_add(odd_data[NOTHING], 0, 0);
    odd[PICTURE] = pack_add(odd_data[PICTURE], len, 0);
    odd[HUGE_ONE] = pack_add(odd_data[HUGE_ONE], len, 0);
    loader = sausage_sdl_loader_open(threads);
    CHECK(loader);
    mount_whole(n, strict);
    sausage_sdl_loader_publish(loader, n, &n, 1);
}
static SgLoaded answer(uint64_t token) {
    CHECK(token);
    const SgLoaded l = wait_for_one();
    CHECK(l.token == token && l.bytes <= sizeof(given) - 1 && (l.ok || l.bytes));
    if (l.ok) CHECK(!l.pack_fault);
    sausage_sdl_loader_take(loader, given, sizeof(given));
    if (!l.ok) given[l.bytes] = 0;
    return l;
}
static bool whole_one(uint64_t n, int i) {
    const SgLoaded l = answer(ask_for(n, &odd[i], SG_AS_IT_IS));
    return l.ok && l.bytes == odd[i].bytes && memcmp(given, odd_data[i], (size_t)l.bytes) == 0;
}
// It fails, for what is wrong with the pack or not.
static bool fails(uint64_t token, uint32_t pack_fault, const char *why) {
    const SgLoaded l = answer(token);
    return !l.ok && l.pack_fault == pack_fault && strstr((char *)given, why);
}

static void wrong_requests(void) {
    doing = "wrong requests";
    const uint64_t n = 1;
    open_odd(n, 1, 0);
    const SgLoaderStats before = stats();
    for (int i = 0; i < ODDS; ++i) {
        const Asset *a = &odd[i];
#define ASK(mount, bytes, sha, sha_len, pieces, pieces_len, decode) sausage_sdl_loader_enqueue(loader, NULL, 0, NULL, 0, mount, bytes, a->hash, sha, sha_len, pieces, pieces_len, decode)
        // Each length alone. Nothing is read of what is too long, or where there is nothing.
        const size_t shas[] = { 0, 31, 33, SIZE_MAX }, len = a->pieces_len;
        for (int k = 0; k < 4; ++k) CHECK(!ASK(n, a->bytes, a->sha256, shas[k], a->pieces, len, SG_AS_IT_IS));
        const size_t lens[] = { len + SG_PIECE, len - 1, len - SG_PIECE, SIZE_MAX, SIZE_MAX / SG_PIECE * SG_PIECE, (size_t)SG_MOST_PIECES * SG_PIECE + 1 };
        for (int k = 0; k < 6; ++k) if (lens[k] <= sizeof(a->pieces) || lens[k] > (size_t)SG_MOST_PIECES * SG_PIECE) CHECK(!ASK(n, a->bytes, a->sha256, 32, a->pieces, lens[k], SG_AS_IT_IS));
        const uint64_t bytes[] = { a->bytes + 1, a->bytes - 1, a->bytes + PIECE_BYTES, UINT64_MAX, 1ull << 63 };
        for (int k = 0; k < 5; ++k) CHECK(!ASK(n, bytes[k], a->sha256, 32, a->pieces, len, SG_AS_IT_IS));
        CHECK(!ASK(n, a->bytes, a->sha256, 32, a->pieces, len, SG_CHECK_STREAM + 1) && !ASK(n, a->bytes, a->sha256, 32, a->pieces, len, UINT32_MAX));
        // A file of its own has neither.
        CHECK(!ASK(0, a->bytes, a->sha256, 32, NULL, 0, SG_AS_IT_IS) && !ASK(0, a->bytes, NULL, 0, a->pieces, SG_PIECE, SG_AS_IT_IS));
        // Any piece that is not one.
        for (size_t at = 0; at < len; at += 4) {
            Asset b = *a;
            if (at % SG_PIECE == 16 || at % SG_PIECE >= 24) continue; // hashes, which can be anything
            put32(b.pieces + at, UINT32_MAX);
            CHECK(!ask_for(n, &b, SG_AS_IT_IS));
        }
    }
    // All of them left nothing behind.
    const SgLoaderStats after = stats();
    CHECK(memcmp(&before, &after, sizeof(after)) == 0);
    for (int i = 0; i < ODDS; ++i) CHECK(whole_one(n, i));
    // A pack that nobody has published is not there, which is no fault of any pack.
    CHECK(fails(ask_for(n + 1, &odd[PLAIN], SG_AS_IT_IS), 0, "not there any more"));

    // Whoever asks can write over all of it at once.
    sausage_sdl_loader_hold(loader, 1);
    Asset mine = odd[PACKED];
    const uint64_t token = ask_for(n, &mine, SG_AS_IT_IS);
    memset(&mine, 0xff, sizeof(mine));
    sausage_sdl_loader_hold(loader, 0);
    CHECK(answer(token).ok && memcmp(given, odd_data[PACKED], 70000) == 0);

    // What cannot be mounted, and the numbers of packs.
    char code[32];
    const char *path = path_of("pack", n);
    CHECK(!mount_as(0, path, 0, code) && strcmp(code, "pack.bad_request") == 0);
    CHECK(!mount_as(5, path, 2, code) && strcmp(code, "pack.bad_request") == 0);
    CHECK(!sausage_sdl_loader_mount(loader, 5, (const uint8_t *)path, strlen(path), 0, whole, HEADER - 1, 0, (uint8_t *)code, sizeof(code)) && strcmp(code, "pack.bad_request") == 0);
    CHECK(!mount_as(5, path_of("nothing", 0), 0, code) && strcmp(code, "pack.io_error") == 0);
    CHECK(stats().mounts == 1 && sausage_sdl_loader_close(loader));

    // The right CRC32C and a wrong SHA-256, of a piece or of all of it. Only a pack that did not come with the program is refused for that.
    for (uint32_t strict = 0; strict < 2; ++strict) for (int i = PLAIN; i <= PACKED; ++i) for (int k = 0; k < 2; ++k) {
        open_odd(n, 1, strict);
        Asset b = odd[i];
        ++*(k ? b.sha256 : b.pieces + SG_PIECE + 24);
        const uint64_t t = ask_for(n, &b, SG_AS_IT_IS);
        CHECK(strict ? fails(t, 1, DAMAGED) : answer(t).ok);
        CHECK(whole_one(n, i) && sausage_sdl_loader_close(loader));
    }
}

// --- a disk that lies ---

static void lying(void) {
    doing = "a disk that lies";
    for (uint32_t strict = 0; strict < 2; ++strict) {
        open_odd(1, 1, strict);
        SgLoaded l = answer(ask_for(1, &odd[PICTURE], SG_DECODE_PNG));
        CHECK(l.ok && l.width == 64 && l.height == 64 && l.bytes == 64 * 64 * 4);
        // Too large, and all its hashes are right: the pack is whole, and whoever made the picture has to hear why.
        CHECK(fails(ask_for(1, &odd[HUGE_ONE], SG_DECODE_PNG), 0, "60000 by 60000"));
        // The first look at the picture gets another size than is there: larger, smaller, and too large.
        const struct { int at; uint8_t by; } sizes_seen[] = { { 19, 1 }, { 23, 255 }, { 16, 1 }, { 18, 100 } };
        for (int i = 0; i < 4; ++i) {
            lie_at = u64_at(odd[PICTURE].pieces) + (uint64_t)sizes_seen[i].at;
            lie = sizes_seen[i].by;
            SDL_SetAtomicInt(&lies, 1);
            CHECK(fails(ask_for(1, &odd[PICTURE], SG_DECODE_PNG), 1, DAMAGED) && SDL_GetAtomicInt(&lies) == 0);
            // Both looks do.
            SDL_SetAtomicInt(&lies, 2);
            CHECK(fails(ask_for(1, &odd[PICTURE], SG_DECODE_PNG), 1, DAMAGED) && SDL_GetAtomicInt(&lies) == 0);
        }
        // One that is no picture the first time is only noticed at the second look, as its room is not that of a picture.
        lie_at = u64_at(odd[PICTURE].pieces);
        SDL_SetAtomicInt(&lies, 1);
        CHECK(fails(ask_for(1, &odd[PICTURE], SG_DECODE_PNG), 1, DAMAGED));
        for (int i = 0; i < 2; ++i) {
            lie_at = u64_at(odd[i].pieces + SG_PIECE) + 100;
            SDL_SetAtomicInt(&lies, 1);
            CHECK(fails(ask_for(1, &odd[i], SG_AS_IT_IS), 1, DAMAGED) && whole_one(1, i));
        }
        // The system has no memory for a read, or the disk is gone. Only that is the pack's fault.
#ifdef _WIN32
        const int none[] = { ERROR_NOT_ENOUGH_MEMORY, ERROR_OUTOFMEMORY, ERROR_NO_SYSTEM_RESOURCES }, bad[] = { ERROR_CRC, ERROR_DEV_NOT_EXIST };
#else
        const int none[] = { ENOMEM, ENOMEM, ENOMEM }, bad[] = { EIO, ENODEV };
#endif
        for (int i = 0; i < 5; ++i) for (int look = 0; look < 2; ++look) {
            error_is = i < 3 ? none[i] : bad[i - 3];
            SDL_SetAtomicInt(&errors, 1);
            CHECK(fails(ask_for(1, &odd[PACKED], look ? SG_DECODE_PNG : SG_AS_IT_IS), i >= 3, i < 3 ? NO_MEMORY : DAMAGED) && whole_one(1, PACKED));
            char code[32], path[1024];
            snprintf(path, sizeof(path), "%s", path_of("pack", 1));
            SDL_SetAtomicInt(&errors, 1);
            CHECK(!mount_as(9, path, strict, code) && strcmp(code, i < 3 ? "pack.no_memory" : "pack.io_error") == 0);
        }
        CHECK(stats().mounts == 1 && stats().reserved_bytes == 0 && sausage_sdl_loader_close(loader));
    }
}

// --- no memory ---

static uint64_t quick_prepare(const uint8_t *file, size_t len, uint64_t hash, uint64_t *held, size_t held_count) {
    (void)file; (void)hash; (void)held_count;
    *held = len;
    return 1;
}
static uint32_t quick_stream(const uint8_t *file, size_t len, uint64_t hash, char *why, size_t why_len) {
    (void)file; (void)len; (void)hash; (void)why; (void)why_len;
    return 1;
}
static void quick_drop(uint64_t prepared) { (void)prepared; }
static const SgSoundDecoder quick = { sizeof(quick), quick_prepare, quick_drop, quick_stream };

// All that a game does with a loader, while one allocation fails. Returns whether one did.
static bool without_memory(int nth, uint32_t threads) {
    char code[32], path[1024];
    snprintf(path, sizeof(path), "%s", path_of("pack", 1));
    const uint64_t n = 1;
    SDL_SetAtomicInt(&failed, 0);
    SDL_SetAtomicInt(&fails_in, nth);
#define RAN_OUT (SDL_GetAtomicInt(&failed) != 0)
    may_fail = true;
    loader = sausage_sdl_loader_open(threads);
    may_fail = false;
    if (!loader) { CHECK(RAN_OUT); return true; }
    sausage_sdl_loader_sounds(loader, (uint64_t)(uintptr_t)&quick);
    if (!mount_as(n, path, nth % 2, code)) {
        CHECK(RAN_OUT && strcmp(code, "pack.no_memory") == 0 && stats().mounts == 0);
        // It is still there for whoever tries again.
        CHECK(mount_as(n, path, nth % 2, code));
    }
    sausage_sdl_loader_publish(loader, n, &n, 1);
    const struct { int odd; uint32_t decode; } all[] = { { PLAIN, SG_AS_IT_IS }, { PACKED, SG_AS_IT_IS }, { PICTURE, SG_DECODE_PNG }, { PACKED, SG_DECODE_SOUND }, { PLAIN, SG_CHECK_STREAM }, { NOTHING, SG_AS_IT_IS } };
    uint64_t tokens[7];
    uint32_t some = 0;
    for (int i = 0; i < 7; ++i) {
        tokens[i] = i < 6 ? ask_for(n, &odd[all[i].odd], all[i].decode) : ask_file(path, whole_len, sg_wyhash(whole, whole_len), SG_AS_IT_IS);
        CHECK(tokens[i] || RAN_OUT);
        some += tokens[i] != 0;
    }
    for (; some; --some) {
        const SgLoaded l = wait_for_one();
        CHECK(!l.pack_fault && (l.ok || RAN_OUT));
        int i = 0;
        while (i < 7 && tokens[i] != l.token) ++i;
        CHECK(i < 7);
        tokens[i] = 0;
        sausage_sdl_loader_take(loader, given, sizeof(given));
        // A picture for whose pixels there was no memory stays a file.
        if (l.ok && !l.width) CHECK(memcmp(given, i < 6 ? odd_data[all[i].odd] : whole, (size_t)l.bytes) == 0 && l.bytes == (i < 6 ? odd[all[i].odd].bytes : whole_len));
        if (l.width) CHECK(l.bytes == 64 * 64 * 4);
        CHECK(l.width || i != 2 || RAN_OUT);
    }
    const bool one = RAN_OUT;
    SDL_SetAtomicInt(&fails_in, 0);
    // All is as before for the next one.
    CHECK(whole_one(n, PACKED) && stats().mounts == 1 && stats().reserved_bytes == 0 && stats().ready_bytes == 0);
    CHECK(sausage_sdl_loader_close(loader));
    return one;
}

static void no_memory(void) {
    doing = "no memory";
    open_odd(1, 1, 0);
    CHECK(sausage_sdl_loader_close(loader));
    int most = 0;
    for (uint32_t threads = 1; threads <= 2; ++threads) {
        int n = 1;
        while (without_memory(n, threads)) ++n;
        CHECK(n > 20);
        most = SDL_max(most, n);
    }
    printf("%d allocations, each of which failed once\n", most - 1);
}

// --- a disk that hangs ---

#define DECODES_MS 5000u

static SDL_AtomicInt decoding, decoded;
static uint64_t slow_prepare(const uint8_t *file, size_t len, uint64_t hash, uint64_t *held, size_t held_count) {
    (void)file; (void)len; (void)hash; (void)held_count;
    SDL_SetAtomicInt(&decoding, 1);
    SDL_Delay(DECODES_MS);
    SDL_AddAtomicInt(&decoded, 1);
    SDL_SetAtomicInt(&decoding, 0);
    *held = 0;
    return 0;
}
static void no_drop(uint64_t prepared) { (void)prepared; }
static uint32_t no_stream(const uint8_t *file, size_t len, uint64_t hash, char *why, size_t why_len) {
    (void)file; (void)len; (void)hash; (void)why; (void)why_len;
    return 1;
}
static const SgSoundDecoder decoder = { sizeof(decoder), slow_prepare, no_drop, no_stream };

static void wait_for(SDL_AtomicInt *what, int n) {
    for (int k = 0; k < 20000 && SDL_GetAtomicInt(what) != n; ++k) SDL_Delay(1);
    CHECK(SDL_GetAtomicInt(what) == n);
}
static void open_with_pack(uint64_t n) {
    loader = sausage_sdl_loader_open(2);
    CHECK(loader);
    mount(n);
    sausage_sdl_loader_publish(loader, n, &n, 1);
}
// Closes a loader that has to give up, and returns after how many milliseconds it did.
static uint64_t give_up(void) {
    const uint32_t before = slow_disks;
    const uint64_t from = SDL_GetTicks();
    CHECK(!sausage_sdl_loader_close(loader) && slow_disks == before + 1);
    return SDL_GetTicks() - from;
}

static int SDLCALL answer_soon(void *unused) {
    (void)unused;
    SDL_Delay(500);
    SDL_SetAtomicInt(&reads_hang, 0);
    return 0;
}

static int SDLCALL watch(void *unused) {
    (void)unused;
    SDL_Delay(60000);
    fprintf(stderr, "still not done after a minute (%s)\n", doing);
    _Exit(1);
}

static void hangs(void) {
    SDL_DetachThread(SDL_CreateThread(watch, "watch", NULL));
    // One thread waits for the disk, and the other is in the mixer's code: only the second is waited for, and to its end.
    doing = "one hangs, one decodes";
    open_with_pack(1);
    sausage_sdl_loader_sounds(loader, (uint64_t)(uintptr_t)&decoder);
    const char *sound = path_of("sound", 1);
    save(sound, (const uint8_t *)"RIFFsome", 8);
    CHECK(ask_file(sound, 8, sg_wyhash((const uint8_t *)"RIFFsome", 8), SG_DECODE_SOUND));
    wait_for(&decoding, 1);
    SDL_SetAtomicInt(&reads_hang, 1);
    ask(1, 5);
    wait_for(&hanging, 1);
    uint64_t took = give_up();
    CHECK(SDL_GetAtomicInt(&decoded) == 1 && !SDL_GetAtomicInt(&decoding) && SDL_GetAtomicInt(&hanging) == 1 && took >= 2000 && took < DECODES_MS + 2000);
    // This thread reads too when it opens the next pack.
    SDL_SetAtomicInt(&reads_hang, 0);
    wait_for(&hanging, 0);

    // Both hang, one of them in a sound, and more was asked for. The reads come back once the game is long gone: nothing is decoded then.
    doing = "late";
    open_with_pack(2);
    sausage_sdl_loader_sounds(loader, (uint64_t)(uintptr_t)&decoder);
    // The look at the first bytes of the sound is answered, so that its thread has seen that it is wanted.
    SDL_SetAtomicInt(&answered, 1);
    SDL_SetAtomicInt(&reads_hang, 1);
    CHECK(ask_for(2, &files[4], SG_DECODE_SOUND));
    wait_for(&hanging, 1);
    CHECK(stats().reserved_bytes);
    ask(2, 5);
    for (uint32_t i = 0; i < 20; ++i) ask(2, i % FILES);
    wait_for(&hanging, 2);
    took = give_up();
    CHECK(took >= 2000 && took < 3500);
    SDL_Quit();
    SDL_SetAtomicInt(&reads_hang, 0);
    wait_for(&hanging, 0);
    SDL_Delay(200);
    CHECK(SDL_GetAtomicInt(&decoded) == 1 && !SDL_GetAtomicInt(&decoding));

    // To close a file can hang as well. The thread does it when it was the last to read from a pack that is gone.
    doing = "a close that hangs";
    open_with_pack(3);
    SDL_SetAtomicInt(&reads_hang, 1);
    ask(3, 5);
    wait_for(&hanging, 1);
    sausage_sdl_loader_publish(loader, 4, NULL, 0);
    SDL_SetAtomicInt(&closes_hang, 1);
    SDL_SetAtomicInt(&reads_hang, 0);
    for (int k = 0; k < 5000 && stats().mounts; ++k) SDL_Delay(1);
    wait_for(&hanging, 1);
    took = give_up();
    CHECK(took >= 2000 && took < 3500);
    SDL_SetAtomicInt(&closes_hang, 0);
    wait_for(&hanging, 0);

    // A disk that is only slow is waited for.
    doing = "slow";
    open_with_pack(5);
    SDL_SetAtomicInt(&reads_hang, 1);
    ask(5, 5);
    wait_for(&hanging, 1);
    SDL_Thread *soon = SDL_CreateThread(answer_soon, "disk", NULL);
    CHECK(soon && sausage_sdl_loader_close(loader));
    SDL_WaitThread(soon, NULL);

    // This one never comes back, and the program ends all the same.
    doing = "never";
    open_with_pack(6);
    SDL_SetAtomicInt(&reads_hang, 1);
    ask(6, 5);
    wait_for(&hanging, 1);
    took = give_up();
    CHECK(took >= 2000 && took < 3500 && SDL_GetAtomicInt(&hanging) == 1);
    printf("%u loaders were left alone with a disk that hangs\n", slow_disks);
}

static int open_files(void) {
    int n = 0;
#ifdef __linux__
    DIR *d = opendir("/proc/self/fd");
    CHECK(d);
    while (readdir(d)) ++n;
    closedir(d);
#endif
    return n;
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    folder = argv[1];
    tester = SDL_GetCurrentThreadID();
    CHECK(SDL_SetMemoryFunctions(lean_malloc, lean_calloc, lean_realloc, lean_free));
    room();
    const int before = open_files();
    switches();
    wrong_requests();
    lying();
    no_memory();
    CHECK(open_files() == before);
    // Last, as a read still hangs when the program ends.
    hangs();
    return 0;
}
