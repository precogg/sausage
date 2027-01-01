#include "storage.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#define MAX_NAME 64
#define CLOSE_MS 5000
// What was written less than this long ago may be another copy of the game at work, and not what a crash left.
#define FRESH_NS ((SDL_Time)SDL_SECONDS_TO_NS(60))
// How long to wait for another copy of the game that is changing names, before going on without its leave. That takes it well
// under a millisecond, so one that is slower has been stopped.
#define TURN_MS 250
// How long one rename may wait on Windows for whoever reads the file. A save has three at most, which is less than a turn.
#define RENAME_MS 75

typedef struct Slot { char profile[MAX_NAME + 1], name[MAX_NAME + 1]; } Slot;

typedef struct SaveJob {
    struct SaveJob *next;
    Slot slot;
    char *options; // the folder of options.toml, when this is no slot
    uint8_t *data;
    size_t len;
} SaveJob;

typedef struct SaveStore {
    char *root;
    SDL_Thread *thread;
    uint64_t seq;
    bool looked_at_options; // of the thread

    SDL_Mutex *lock; // for all below, up to `disk`
    SDL_Condition *work, *done;
    SaveJob *first;
    Slot writing;
    bool is_writing, is_writing_options, wrote, held, quit, ended;
    char error[512];
    uint32_t options; // SG_SAVE_*, how the last write of them ended, until it is told
    char options_error[512];
    SgSaveStats stats;

    SDL_Mutex *disk; // held where files change their names, so that no reader finds a slot between two names; see begin_turn
#ifdef _WIN32
    HANDLE turn, here;
#else
    int turn; // the root folder, once there is one, or -1
    int here; // the file `.lock` in it, or -1; see look_for_copies
#endif
    bool has_turn;
    uint32_t copies;
    char copies_error[256];
    uint8_t *taken;  // for sausage_sdl_save_take
    size_t taken_len;
} SaveStore;

static SaveStore *store_of(uint64_t store) { return (SaveStore *)(uintptr_t)store; }

static bool same_slot(const Slot *a, const Slot *b) { return strcmp(a->profile, b->profile) == 0 && strcmp(a->name, b->name) == 0; }

static bool same_file(const SaveJob *a, const SaveJob *b) { return !a->options == !b->options && (a->options || same_slot(&a->slot, &b->slot)); }

// With the lock held.
static bool is_left(const SaveStore *s, bool options) {
    for (const SaveJob *j = s->first; j; j = j->next) if ((j->options != NULL) == options) return true;
    return s->is_writing && s->is_writing_options == options;
}

// Only names that packages/save makes. They cannot leave the folder.
static bool read_name(char out[MAX_NAME + 1], const uint8_t *name, size_t len) {
    if (len == 0 || len > MAX_NAME) return false;
    for (size_t i = 0; i < len; ++i) {
        const uint8_t c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    memcpy(out, name, len);
    out[len] = '\0';
    return true;
}

static bool read_slot(Slot *out, const uint8_t *profile, size_t profile_len, const uint8_t *slot, size_t slot_len) {
    return read_name(out->profile, profile, profile_len) && read_name(out->name, slot, slot_len);
}

// `root/profile`, or a file in it. SDL_free it.
static char *path_of(const SaveStore *s, const char *profile, const char *slot, const char *ending) {
    char *out = NULL;
    if (SDL_asprintf(&out, "%s/%s%s%s%s", s->root, profile, slot ? "/" : "", slot ? slot : "", ending) < 0) return NULL;
    return out;
}

// --- where ---

uint32_t sausage_sdl_storage_os(void) {
#if defined(SDL_PLATFORM_WINDOWS)
    return 1;
#elif defined(SDL_PLATFORM_APPLE)
    return 2;
#else
    return 0;
#endif
}

uint64_t sausage_sdl_storage_env(const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len) {
    char key[64];
    SDL_snprintf(key, sizeof(key), "%.*s", (int)SDL_min(name_len, sizeof(key) - 1), (const char *)name);
    const char *value = SDL_GetEnvironmentVariable(SDL_GetEnvironment(), key);
    // A service has no HOME, but its user has a home.
    if ((!value || !*value) && (strcmp(key, "HOME") == 0 || strcmp(key, "USERPROFILE") == 0)) value = SDL_GetUserFolder(SDL_FOLDER_HOME);
    if (!value) return 0;
    const size_t len = strlen(value);
    memcpy(out, value, SDL_min(len, out_len));
    return len;
}

// --- files ---

static FILE *create_file(const char *path) {
#ifdef _WIN32
    wchar_t *wide = (wchar_t *)SDL_iconv_string("UTF-16LE", "UTF-8", path, SDL_strlen(path) + 1);
    FILE *f = wide ? _wfopen(wide, L"wb") : NULL;
    SDL_free(wide);
    return f;
#else
    return fopen(path, "wb");
#endif
}

static bool reached_disk(FILE *f) {
    if (fflush(f) != 0) return false;
#ifdef _WIN32
    return _commit(_fileno(f)) == 0; // FlushFileBuffers
#else
#ifdef F_FULLFSYNC
    if (fcntl(fileno(f), F_FULLFSYNC) == 0) return true; // on a Mac, fsync stops at the drive's own memory
#endif
    return fsync(fileno(f)) == 0;
#endif
}

// So that the new names are on disk too. Some file systems cannot, and then there is nothing more to do.
static void sync_folder(const char *path) {
#ifndef _WIN32
    const int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return;
    fsync(fd);
    close(fd);
#else
    (void)path;
#endif
}

static bool exists(const char *path) { return SDL_GetPathInfo(path, NULL); }

// On Windows a file keeps its name while anybody reads it: another thread, another copy of the game, or a virus scanner that
// looks at each new file. They are soon done, so this waits for them, less long than another copy waits for its turn.
static bool rename_file(const char *from, const char *to) {
#ifdef _WIN32
    const uint64_t end = SDL_GetTicks() + RENAME_MS;
    while (!SDL_RenamePath(from, to)) {
        if (SDL_GetTicks() >= end || !exists(from)) return SDL_RenamePath(from, to);
        SDL_Delay(1);
    }
    return true;
#else
    return SDL_RenamePath(from, to);
#endif
}

// Between these two nobody else changes names in the folder of saves, neither a thread of ours nor another copy of the game.
// The system ends the turn of a copy that crashes. A file system without such locks, as some on a network, has none.
static void begin_turn(SaveStore *s) {
    SDL_LockMutex(s->disk);
#ifdef _WIN32
    const DWORD got = s->turn ? WaitForSingleObject(s->turn, TURN_MS) : WAIT_FAILED;
    s->has_turn = got == WAIT_OBJECT_0 || got == WAIT_ABANDONED;
#else
    if (s->turn < 0) s->turn = open(s->root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (s->turn < 0) return;
    const uint64_t end = SDL_GetTicks() + TURN_MS;
    while (!(s->has_turn = flock(s->turn, LOCK_EX | LOCK_NB) == 0) && (errno == EWOULDBLOCK || errno == EINTR) && SDL_GetTicks() < end) SDL_DelayNS(100000);
#endif
}

static void end_turn(SaveStore *s) {
#ifdef _WIN32
    if (s->has_turn) ReleaseMutex(s->turn);
#else
    if (s->has_turn) flock(s->turn, LOCK_UN);
#endif
    s->has_turn = false;
    SDL_UnlockMutex(s->disk);
}

// True when it is gone, also when it never was there. SDL on Windows calls it an error when its folder is not there either.
static bool removed(const char *path) { return !exists(path) || SDL_RemovePath(path); }

// At most `most` bytes from the start. SDL_free it. NULL when there is no such file, or it cannot be read.
static uint8_t *read_file(const char *path, uint64_t most, size_t *len) {
    SDL_PathInfo info;
    if (!path || !SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE) return NULL;
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (!io) return NULL;
    const Sint64 size = SDL_GetIOSize(io);
    const size_t want = size < 0 ? 0 : (size_t)SDL_min((uint64_t)size, most);
    uint8_t *out = size < 0 ? NULL : SDL_malloc(want + 1);
    *len = want;
    if (out && want && SDL_ReadIO(io, out, want) != want) {
        SDL_free(out);
        out = NULL;
    }
    SDL_CloseIO(io);
    return out;
}

static uint32_t u32le(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

// Whether these bytes are a save of packages/save/src/container.blood, and if so, whether it is damaged.
static bool is_container(const uint8_t *b, size_t len) { return len >= 8 && memcmp(b, "SGSAVE01", 8) == 0; }
static bool is_whole(const uint8_t *b, size_t len) {
    if (!is_container(b, len) || len < 32) return false;
    if (b[8] != 1 || b[9] != 0) return true; // of a later engine, which knows better
    const uint64_t summary = u32le(b + 16), payload = u32le(b + 24);
    return len == 32 + summary + payload && SDL_crc32(0, b + 32, summary) == u32le(b + 20) && SDL_crc32(0, b + 32 + summary, payload) == u32le(b + 28);
}

// Whether the slot's file may become its backup. A damaged one must not push out a good backup. `*shut` when it is there and
// cannot be read, as while another program has it open: it may be the player's only save.
static bool worth_keeping(const char *path, const SaveJob *job, bool *shut) {
    size_t len = 0;
    uint8_t *old = read_file(path, UINT64_MAX, &len);
    const bool ok = old && len > 0 && (!is_container(job->data, job->len) || is_whole(old, len));
    *shut = !old && exists(path);
    SDL_free(old);
    return ok;
}

static bool failed(char *why, size_t why_len, const char *doing, const char *path, const char *reason) {
    SDL_snprintf(why, why_len, "%s %s: %s", doing, path, reason);
    return false;
}

static bool write_temp(const char *path, const SaveJob *job, char *why, size_t why_len) {
    FILE *f = create_file(path);
    if (!f) return failed(why, why_len, "cannot create", path, strerror(errno));
    bool ok = (job->len == 0 || fwrite(job->data, 1, job->len, f) == job->len) && reached_disk(f);
    const int error = errno;
    if (fclose(f) != 0 && ok) return failed(why, why_len, "cannot finish", path, strerror(errno));
    return ok || failed(why, why_len, "cannot write", path, strerror(error));
}

// Whatever happens and wherever it stops, the slot or its backup is a whole file.
static bool write_job(SaveStore *s, const SaveJob *job, char *why, size_t why_len) {
    char ending[48];
    SDL_snprintf(ending, sizeof(ending), ".sav.tmp.%" SDL_PRIu64, s->seq++);
    char *folder = path_of(s, job->slot.profile, NULL, ""), *temp = path_of(s, job->slot.profile, job->slot.name, ending);
    char *main = path_of(s, job->slot.profile, job->slot.name, ".sav"), *backup = path_of(s, job->slot.profile, job->slot.name, ".sav.bak");
    bool ok = folder && temp && main && backup;
    if (!ok) SDL_snprintf(why, why_len, "out of memory");

    if (ok && !exists(folder)) {
        ok = SDL_CreateDirectory(folder) || failed(why, why_len, "cannot create", folder, SDL_GetError());
        if (ok) sync_folder(s->root);
    }
    if (ok) {
        ok = write_temp(temp, job, why, why_len);
        if (ok) {
            // Outside of the turn, as it reads the whole file, and once more in it when another copy of the game came before us.
            bool shut;
            SDL_PathInfo was = { 0 }, now = { 0 };
            SDL_GetPathInfo(main, &was);
            bool keep = worth_keeping(main, job, &shut);
            begin_turn(s);
            SDL_GetPathInfo(main, &now);
            if (shut || was.type != now.type || was.size != now.size || was.modify_time != now.modify_time) keep = worth_keeping(main, job, &shut);
            const bool moved = keep && rename_file(main, backup);
            ok = (!keep || moved) || failed(why, why_len, "cannot keep the version before as", backup, SDL_GetError());
            if (shut) ok = failed(why, why_len, "will not replace", main, "it is there and cannot be read");
            if (ok && !rename_file(temp, main)) {
                ok = failed(why, why_len, "cannot replace", main, SDL_GetError());
                if (moved) rename_file(backup, main);
            }
            end_turn(s);
        }
        if (ok) sync_folder(folder);
        else SDL_RemovePath(temp);
    }
    SDL_free(folder);
    SDL_free(temp);
    SDL_free(main);
    SDL_free(backup);
    return ok;
}

static SDL_EnumerationResult SDLCALL clean_file(void *userdata, const char *folder, const char *name);

// Whoever asked has put aside what could not be read.
static bool write_options(SaveStore *s, const SaveJob *job, char *why, size_t why_len) {
    char *temp = NULL, *main = NULL;
    bool ok = SDL_asprintf(&temp, "%s/options.toml.tmp.%" SDL_PRIu64, job->options, s->seq++) >= 0 && SDL_asprintf(&main, "%s/options.toml", job->options) >= 0;
    if (!ok) SDL_snprintf(why, why_len, "out of memory");
    if (ok && !exists(job->options)) {
        ok = SDL_CreateDirectory(job->options) || failed(why, why_len, "cannot create", job->options, SDL_GetError());
        char *above = ok ? SDL_strdup(job->options) : NULL, *end = above ? SDL_strrchr(above, '/') : NULL;
        if (end && end != above) {
            *end = '\0';
            sync_folder(above);
        }
        SDL_free(above);
    } else if (ok && !s->looked_at_options) {
        s->looked_at_options = true;
        SDL_EnumerateDirectory(job->options, clean_file, s);
    }
    if (ok) {
        ok = write_temp(temp, job, why, why_len) && (rename_file(temp, main) || failed(why, why_len, "cannot replace", main, SDL_GetError()));
        if (ok) sync_folder(job->options);
        else SDL_RemovePath(temp);
    }
    SDL_free(temp);
    SDL_free(main);
    return ok;
}

// --- the thread ---

static void free_job(SaveJob *job) {
    if (!job) return;
    free(job->data);
    SDL_free(job->options);
    free(job);
}

static int SDLCALL work(void *userdata) {
    SaveStore *s = userdata;
    SDL_LockMutex(s->lock);
    for (;;) {
        while (!s->quit && (s->held || !s->first)) SDL_WaitCondition(s->work, s->lock);
        SaveJob *job = s->first;
        if (!job) break; // to quit, once all is written
        s->first = job->next;
        --s->stats.waiting;
        s->writing = job->slot;
        s->is_writing = true;
        s->is_writing_options = job->options != NULL;
        SDL_UnlockMutex(s->lock);

        char why[sizeof(s->error)] = "";
        const uint64_t start = SDL_GetTicksNS();
        const bool ok = job->options ? write_options(s, job, why, sizeof(why)) : write_job(s, job, why, sizeof(why));
        const uint64_t us = (SDL_GetTicksNS() - start) / 1000;

        SDL_LockMutex(s->lock);
        s->is_writing = false;
        s->stats.last_us = us;
        if (ok) {
            if (job->options) s->options = SG_SAVE_OK;
            else s->wrote = true;
            ++s->stats.written;
            s->stats.bytes += job->len;
        } else {
            ++s->stats.failed;
            memcpy(job->options ? s->options_error : s->error, why, sizeof(why));
            if (job->options) s->options = SG_SAVE_FAILED;
        }
        free_job(job);
        SDL_BroadcastCondition(s->done);
    }
    s->ended = true;
    SDL_BroadcastCondition(s->done);
    SDL_UnlockMutex(s->lock);
    return 0;
}

// --- other copies of the game ---

#ifdef _WIN32
// A name for this folder, however it is written. It is of this player's session, and gone when the last copy of the game is.
static bool name_folder(wchar_t out[64], const wchar_t *what, const char *root) {
    wchar_t *wide = (wchar_t *)SDL_iconv_string("UTF-16LE", "UTF-8", root, SDL_strlen(root) + 1);
    const DWORD room = wide ? GetFullPathNameW(wide, 0, NULL, NULL) : 0;
    wchar_t *full = room ? SDL_malloc(room * sizeof(wchar_t)) : NULL;
    DWORD len = full ? GetFullPathNameW(wide, room, full, NULL) : 0;
    const bool ok = len > 0 && len < room;
    if (ok) {
        while (len > 1 && full[len - 1] == L'\\') --len;
        CharLowerBuffW(full, len);
        _snwprintf_s(out, 64, _TRUNCATE, L"Local\\sausage-%ls-%08x-%lx", what, SDL_crc32(0, full, len * sizeof(wchar_t)), len);
    }
    SDL_free(full);
    SDL_free(wide);
    return ok;
}
#endif

static void copies_unknown(SaveStore *s, const char *why) {
    s->copies = SG_COPIES_UNKNOWN;
    SDL_strlcpy(s->copies_error, why, sizeof(s->copies_error));
}

// Whether another copy of the game has this folder open, and makes this one known to those that come later. The system forgets
// a copy when its process ends, however that comes about.
static void look_for_copies(SaveStore *s) {
#ifdef _WIN32
    wchar_t name[64];
    if (!name_folder(name, L"copy", s->root)) { copies_unknown(s, "the folder has no full path"); return; }
    s->here = CreateMutexW(NULL, FALSE, name);
    const DWORD error = GetLastError();
    // One that the administrator started is there, and will not be opened.
    if (error == ERROR_ALREADY_EXISTS || error == ERROR_ACCESS_DENIED) s->copies = SG_COPIES_ANOTHER;
    else if (!s->here) {
        char why[64];
        SDL_snprintf(why, sizeof(why), "CreateMutexW failed with %lu", error);
        copies_unknown(s, why);
    }
#else
    char *path = NULL;
    if (!SDL_CreateDirectory(s->root)) { copies_unknown(s, SDL_GetError()); return; }
    if (SDL_asprintf(&path, "%s/.lock", s->root) < 0) { copies_unknown(s, "out of memory"); return; }
    s->here = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
    // It may be there from a time when the folder could be written to.
    if (s->here < 0) {
        const int error = errno;
        s->here = open(path, O_RDONLY | O_CLOEXEC);
        errno = error;
    }
    // Every copy shares the lock as long as it runs, so nobody can have it alone while another is there. Whoever gets it alone
    // shares it at once, and one that starts just then waits for that.
    const bool alone = s->here >= 0 && flock(s->here, LOCK_EX | LOCK_NB) == 0;
    if (!alone && (s->here < 0 || errno != EWOULDBLOCK)) {
        char why[sizeof(s->copies_error)];
        SDL_snprintf(why, sizeof(why), "cannot lock %s: %s", path, strerror(errno));
        copies_unknown(s, why);
    } else {
        if (!alone) s->copies = SG_COPIES_ANOTHER;
        const uint64_t end = SDL_GetTicks() + TURN_MS;
        while (flock(s->here, LOCK_SH | LOCK_NB) != 0 && SDL_GetTicks() < end) SDL_DelayNS(100000);
    }
    SDL_free(path);
#endif
}

uint32_t sausage_sdl_save_copies(uint64_t store) { return store_of(store)->copies; }

uint64_t sausage_sdl_save_copies_error(uint64_t store, uint8_t *out, size_t out_len) {
    const char *why = store_of(store)->copies_error;
    const size_t len = SDL_min(strlen(why), out_len);
    memcpy(out, why, len);
    return len;
}

// --- a store ---

static SDL_EnumerationResult SDLCALL clean_file(void *userdata, const char *folder, const char *name) {
    SaveStore *s = userdata;
    const char *mark = SDL_strstr(name, ".sav.tmp."), *number = mark ? mark + 9 : SDL_strncmp(name, "options.toml.tmp.", 17) == 0 ? name + 17 : "";
    char *path = NULL;
    SDL_PathInfo info;
    if (!*number || strspn(number, "0123456789") != strlen(number) || SDL_asprintf(&path, "%s%s", folder, name) < 0) return SDL_ENUM_CONTINUE;
    // A clock that was set back makes a file of the future, which is no news either.
    const bool fresh = SDL_GetPathInfo(path, &info) && info.modify_time > (SDL_Time)s->seq - FRESH_NS && info.modify_time < (SDL_Time)s->seq + FRESH_NS;
    if (!fresh && SDL_RemovePath(path)) {
        SDL_LockMutex(s->lock);
        ++s->stats.cleaned;
        SDL_UnlockMutex(s->lock);
    }
    SDL_free(path);
    return SDL_ENUM_CONTINUE;
}

static SDL_EnumerationResult SDLCALL clean_profile(void *userdata, const char *folder, const char *name) {
    char *path = NULL, own[MAX_NAME + 1];
    SDL_PathInfo info;
    // Only what a store could have made: the folder may be one the player chose.
    if (!read_name(own, (const uint8_t *)name, strlen(name)) || SDL_asprintf(&path, "%s%s", folder, name) < 0) return SDL_ENUM_CONTINUE;
    if (SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY) SDL_EnumerateDirectory(path, clean_file, userdata);
    SDL_free(path);
    return SDL_ENUM_CONTINUE;
}

static void free_store(SaveStore *s) {
    while (s->first) {
        SaveJob *job = s->first;
        s->first = job->next;
        free_job(job);
    }
    SDL_DestroyMutex(s->lock);
    SDL_DestroyMutex(s->disk);
#ifdef _WIN32
    if (s->turn) CloseHandle(s->turn);
    if (s->here) CloseHandle(s->here);
#else
    if (s->turn >= 0) close(s->turn);
    if (s->here >= 0) close(s->here);
#endif
    SDL_DestroyCondition(s->work);
    SDL_DestroyCondition(s->done);
    SDL_free(s->taken);
    SDL_free(s->root);
    free(s);
}

uint64_t sausage_sdl_save_open(const uint8_t *root, size_t len) {
    SaveStore *s = calloc(1, sizeof(SaveStore));
    if (!s) return sg_fail("save.no_store", "out of memory");
    s->root = SDL_strndup((const char *)root, len);
#ifdef _WIN32
    wchar_t name[64];
    if (s->root && name_folder(name, L"saves", s->root)) s->turn = CreateMutexW(NULL, FALSE, name);
#else
    s->turn = s->here = -1;
#endif
    s->lock = SDL_CreateMutex();
    s->disk = SDL_CreateMutex();
    s->work = SDL_CreateCondition();
    s->done = SDL_CreateCondition();
    // Another copy of the game may be running. Two that start at the same nanosecond are not a worry.
    SDL_Time now = 0;
    SDL_GetCurrentTime(&now);
    s->seq = (uint64_t)now;
    if (s->root && s->lock && s->disk && s->work && s->done) {
        look_for_copies(s);
        if (exists(s->root)) SDL_EnumerateDirectory(s->root, clean_profile, s);
        s->thread = SDL_CreateThread(work, "sausage saves", s);
    }
    if (s->thread) return (uint64_t)(uintptr_t)s;
    sg_fail("save.no_store", "%s", SDL_GetError());
    free_store(s);
    return 0;
}

uint32_t sausage_sdl_save_close(uint64_t store) {
    SaveStore *s = store_of(store);
    if (!s) return 1;
    const uint64_t end = SDL_GetTicks() + CLOSE_MS;
    SDL_LockMutex(s->lock);
    s->quit = true;
    s->held = false;
    SDL_BroadcastCondition(s->work);
    while (!s->ended && SDL_GetTicks() < end) SDL_WaitConditionTimeout(s->done, s->lock, (Sint32)(end - SDL_GetTicks()));
    const bool ended = s->ended;
    SDL_UnlockMutex(s->lock);
    if (!ended) {
        // The thread still uses the store, so that is left to it.
        SDL_DetachThread(s->thread);
        return sg_fail("save.slow_disk", "the disk did not finish writing a save in %d seconds", CLOSE_MS / 1000);
    }
    SDL_WaitThread(s->thread, NULL);
    free_store(s);
    return 1;
}

// --- writing ---

static uint32_t refuse(SaveStore *s, const char *why) {
    SDL_LockMutex(s->lock);
    SDL_strlcpy(s->error, why, sizeof(s->error));
    SDL_UnlockMutex(s->lock);
    return 0;
}

#define BAD_NAME "a profile or slot name must be 1 to 64 characters from [a-z0-9_-]"

// With the lock held. The newest wins, in the place of the one that waited for the same file.
static void put_job(SaveStore *s, SaveJob *job) {
    SaveJob **at = &s->first;
    while (*at && !same_file(*at, job)) at = &(*at)->next;
    if (*at) {
        SaveJob *old = *at;
        job->next = old->next;
        free_job(old);
        ++s->stats.replaced;
    } else ++s->stats.waiting;
    *at = job;
    SDL_SignalCondition(s->work);
}

uint32_t sausage_sdl_save_write(uint64_t store, const uint8_t *profile, size_t profile_len, const uint8_t *slot, size_t slot_len, const uint8_t *data, size_t len) {
    SaveStore *s = store_of(store);
    Slot where;
    if (!read_slot(&where, profile, profile_len, slot, slot_len)) return refuse(s, BAD_NAME);
    SaveJob *job = calloc(1, sizeof(SaveJob));
    if (job) job->data = malloc(len ? len : 1);
    if (!job || !job->data) {
        free_job(job);
        return refuse(s, "out of memory");
    }
    if (len) memcpy(job->data, data, len);
    job->len = len;
    job->slot = where;

    SDL_LockMutex(s->lock);
    // What went wrong stays to be asked for until the next writes begin.
    if (!is_left(s, false)) s->error[0] = '\0';
    put_job(s, job);
    SDL_UnlockMutex(s->lock);
    return 1;
}

uint32_t sausage_sdl_save_status(uint64_t store) {
    SaveStore *s = store_of(store);
    SDL_LockMutex(s->lock);
    const uint32_t out = is_left(s, false) ? SG_SAVE_PENDING : s->error[0] ? SG_SAVE_FAILED : s->wrote ? SG_SAVE_OK : SG_SAVE_IDLE;
    SDL_UnlockMutex(s->lock);
    return out;
}

uint64_t sausage_sdl_save_error(uint64_t store, uint8_t *out, size_t out_len) {
    SaveStore *s = store_of(store);
    SDL_LockMutex(s->lock);
    const size_t len = SDL_min(strlen(s->error), out_len);
    if (len) memcpy(out, s->error, len);
    SDL_UnlockMutex(s->lock);
    return len;
}

uint32_t sausage_sdl_options_write(uint64_t store, const uint8_t *folder, size_t folder_len, const uint8_t *text, size_t len) {
    SaveStore *s = store_of(store);
    SaveJob *job = folder_len ? calloc(1, sizeof(SaveJob)) : NULL;
    if (job) {
        job->options = SDL_strndup((const char *)folder, folder_len);
        job->data = malloc(len ? len : 1);
    }
    const bool ok = job && job->options && job->data;
    if (ok && len) memcpy(job->data, text, len);
    if (ok) job->len = len;
    else free_job(job);
    SDL_LockMutex(s->lock);
    if (ok) put_job(s, job);
    else {
        s->options = SG_SAVE_FAILED;
        SDL_strlcpy(s->options_error, folder_len ? "out of memory" : "there is no settings folder", sizeof(s->options_error));
    }
    SDL_UnlockMutex(s->lock);
    return ok;
}

uint32_t sausage_sdl_options_status(uint64_t store, uint8_t *out, size_t out_len, uint64_t *len, size_t len_count) {
    SaveStore *s = store_of(store);
    SDL_LockMutex(s->lock);
    const uint32_t status = is_left(s, true) ? SG_SAVE_PENDING : s->options;
    if (status != SG_SAVE_PENDING) s->options = SG_SAVE_IDLE;
    const size_t n = status == SG_SAVE_FAILED ? SDL_min(strlen(s->options_error), out_len) : 0;
    if (n) memcpy(out, s->options_error, n);
    if (len_count) *len = n;
    SDL_UnlockMutex(s->lock);
    return status;
}

// --- reading ---

static uint64_t give(SaveStore *s, uint8_t *bytes, size_t len) {
    SDL_free(s->taken);
    s->taken = bytes;
    s->taken_len = len;
    return bytes ? len : SG_SAVE_NONE;
}

uint64_t sausage_sdl_save_read(uint64_t store, const uint8_t *profile, size_t profile_len, const uint8_t *slot, size_t slot_len, uint32_t backup, uint64_t most) {
    SaveStore *s = store_of(store);
    Slot where;
    if (!read_slot(&where, profile, profile_len, slot, slot_len)) return SG_SAVE_NONE;
    char *path = path_of(s, where.profile, where.name, backup ? ".sav.bak" : ".sav");
    size_t len = 0;
    begin_turn(s);
    uint8_t *bytes = read_file(path, most, &len);
    end_turn(s);
    SDL_free(path);
    return give(s, bytes, len);
}

void sausage_sdl_save_take(uint64_t store, uint8_t *out, size_t out_len) {
    SaveStore *s = store_of(store);
    if (s->taken && s->taken_len) memcpy(out, s->taken, SDL_min(out_len, s->taken_len));
    give(s, NULL, 0);
}

typedef struct Found { char name[MAX_NAME + 1]; uint64_t bytes; bool backup; } Found;
typedef struct Listing { Found *found; size_t count, room; } Listing;

static SDL_EnumerationResult SDLCALL find_slot(void *userdata, const char *folder, const char *file) {
    Listing *l = userdata;
    Found f = { 0 };
    const char *dot = SDL_strchr(file, '.');
    if (!dot || !read_name(f.name, (const uint8_t *)file, (size_t)(dot - file))) return SDL_ENUM_CONTINUE;
    f.backup = strcmp(dot, ".sav.bak") == 0;
    if (!f.backup && strcmp(dot, ".sav") != 0) return SDL_ENUM_CONTINUE;
    char *path = NULL;
    SDL_PathInfo info = { 0 };
    const bool is_file = SDL_asprintf(&path, "%s%s", folder, file) >= 0 && SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE;
    SDL_free(path);
    if (!is_file) return SDL_ENUM_CONTINUE;
    if (!f.backup) f.bytes = info.size;
    for (size_t i = 0; i < l->count; ++i) {
        if (strcmp(l->found[i].name, f.name) != 0) continue;
        l->found[i].bytes += f.bytes;
        l->found[i].backup |= f.backup;
        return SDL_ENUM_CONTINUE;
    }
    if (l->count == l->room) {
        const size_t room = l->room ? l->room * 2 : 16;
        Found *more = SDL_realloc(l->found, room * sizeof(Found));
        if (!more) return SDL_ENUM_FAILURE;
        l->found = more;
        l->room = room;
    }
    l->found[l->count++] = f;
    return SDL_ENUM_CONTINUE;
}

static int SDLCALL by_name(const void *a, const void *b) { return strcmp(((const Found *)a)->name, ((const Found *)b)->name); }

uint64_t sausage_sdl_save_list(uint64_t store, const uint8_t *profile, size_t profile_len) {
    SaveStore *s = store_of(store);
    char name[MAX_NAME + 1];
    if (!read_name(name, profile, profile_len)) return SG_SAVE_NONE;
    char *folder = path_of(s, name, NULL, "");
    Listing l = { 0 };
    begin_turn(s);
    if (folder && exists(folder)) SDL_EnumerateDirectory(folder, find_slot, &l);
    end_turn(s);
    SDL_free(folder);
    if (l.count) SDL_qsort(l.found, l.count, sizeof(Found), by_name);
    const size_t line = MAX_NAME + 32, room = l.count * line + 1;
    char *text = SDL_malloc(room);
    size_t len = 0;
    for (size_t i = 0; text && i < l.count; ++i) len += (size_t)SDL_snprintf(text + len, room - len, "%s %" SDL_PRIu64 " %d\n", l.found[i].name, l.found[i].bytes, l.found[i].backup);
    SDL_free(l.found);
    return give(s, (uint8_t *)text, len);
}

uint32_t sausage_sdl_save_delete(uint64_t store, const uint8_t *profile, size_t profile_len, const uint8_t *slot, size_t slot_len) {
    SaveStore *s = store_of(store);
    Slot where;
    if (!read_slot(&where, profile, profile_len, slot, slot_len)) return 0;
    bool found = false;
    SDL_LockMutex(s->lock);
    for (SaveJob **at = &s->first; *at;) {
        SaveJob *job = *at;
        if (job->options || !same_slot(&job->slot, &where)) {
            at = &job->next;
            continue;
        }
        *at = job->next;
        free_job(job);
        --s->stats.waiting;
        found = true;
    }
    // One that is being written would bring the slot back.
    while (s->is_writing && !s->is_writing_options && same_slot(&s->writing, &where)) SDL_WaitCondition(s->done, s->lock);
    SDL_UnlockMutex(s->lock);

    char *folder = path_of(s, where.profile, NULL, ""), *main = path_of(s, where.profile, where.name, ".sav"), *backup = path_of(s, where.profile, where.name, ".sav.bak");
    if (folder && main && backup) {
        begin_turn(s);
        const bool had = exists(main) || exists(backup);
        const bool gone = removed(backup) && removed(main); // the backup first: half a deletion leaves the slot
        end_turn(s);
        if (had && !gone) sg_fail("save.not_deleted", "cannot delete %s: %s", main, SDL_GetError());
        found = gone && (had || found);
        if (had) sync_folder(folder);
    }
    SDL_free(folder);
    SDL_free(main);
    SDL_free(backup);
    return found;
}

void sausage_sdl_save_stats(uint64_t store, SgSaveStats *out, size_t out_len) {
    SaveStore *s = store_of(store);
    if (!out_len) return;
    SDL_LockMutex(s->lock);
    *out = s->stats;
    out->writing = s->is_writing;
    SDL_UnlockMutex(s->lock);
}

void sausage_sdl_save_hold(uint64_t store, uint32_t on) {
    SaveStore *s = store_of(store);
    SDL_LockMutex(s->lock);
    s->held = on != 0;
    SDL_BroadcastCondition(s->work);
    SDL_UnlockMutex(s->lock);
}
