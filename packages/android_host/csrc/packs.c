/* The packs in the APK, as places in an open file, and the folder that the app may write to (ADR 0120). For the game's thread. */
#define _GNU_SOURCE /* off64_t */
#include "android_host.h"

enum { PACK_NONE, PACK_OPEN, PACK_COMPRESSED, PACK_UNREAD };

#ifndef __ANDROID__
uint32_t sausage_android_pack(uint32_t i, char *name, size_t name_room, uint64_t *out, size_t room) { (void)i, (void)name, (void)name_room, (void)out, (void)room; return PACK_NONE; }
uint32_t sausage_android_files(char *out, size_t room) { (void)out, (void)room; return 0; }
void sausage_android_packs_seen(uint64_t *out, size_t room) { for (size_t i = 0; i < room; i++) out[i] = 0; }
#else
#include <android/asset_manager.h>
#include <android/native_activity.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>

/* As in activity.c: Blood links neither library. */
#define IN_ASSETS(X) X(AAssetManager_openDir) X(AAssetManager_open) X(AAssetDir_getNextFileName) X(AAssetDir_close) X(AAsset_openFileDescriptor64) X(AAsset_close)
#define FIELD(name) __typeof__(name) *name;
static struct { IN_ASSETS(FIELD) int found; } sys;
static uint64_t opened, opened_bytes;

static int find_functions(void) {
    if (sys.found) return 1;
    void *android = dlopen("libandroid.so", RTLD_NOW);
#define FIND(name) if (!android || !(sys.name = (__typeof__(sys.name))dlsym(android, #name))) return 0;
    IN_ASSETS(FIND)
    return sys.found = 1;
}

static int is_pack(const char *name) {
    size_t n = strlen(name);
    return n > 6 && !strcmp(name + n - 6, ".patty");
}

/* Opens pack `i` of assets/. `name` gets its file name, and `out` a descriptor that the caller owns, where the pack starts in it and how
 * long it is, or for PACK_UNREAD what errno said. The system lists names only, so a pack is opened by a second call. */
uint32_t sausage_android_pack(uint32_t i, char *name, size_t name_room, uint64_t *out, size_t room) {
    ANativeActivity *a = sausage_android_activity();
    if (room < 3 || !name_room || !a) return PACK_NONE;
    name[0] = 0;
    out[0] = 0;
    AAssetDir *dir = find_functions() ? sys.AAssetManager_openDir(a->assetManager, "") : NULL;
    if (!dir) return PACK_UNREAD;
    const char *n;
    while ((n = sys.AAssetDir_getNextFileName(dir))) if (is_pack(n) && !i--) break;
    size_t len = n ? strlen(n) : 0;
    if (len && len < name_room) memcpy(name, n, len + 1);
    sys.AAssetDir_close(dir);
    if (!len) return PACK_NONE;
    if (!name[0]) return PACK_UNREAD;
    errno = 0;
    AAsset *asset = sys.AAssetManager_open(a->assetManager, name, AASSET_MODE_UNKNOWN);
    if (!asset) { out[0] = (uint64_t)errno; return PACK_UNREAD; }
    off64_t start = 0, length = 0;
    errno = 0;
    int fd = sys.AAsset_openFileDescriptor64(asset, &start, &length);
    int why = errno;
    sys.AAsset_close(asset);
    if (fd < 0) {
        /* A compressed one never has a descriptor. Having too many open is no fault of the pack's. */
        out[0] = (uint64_t)why;
        return why == EMFILE || why == ENFILE ? PACK_UNREAD : PACK_COMPRESSED;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    /* `open_slices` refuses what does not fit, and a negative number is far too large. */
    out[0] = (uint64_t)fd, out[1] = (uint64_t)start, out[2] = (uint64_t)length;
    opened++, opened_bytes += (uint64_t)length;
    return PACK_OPEN;
}

/* How many packs were opened so far, and how long they are together. */
void sausage_android_packs_seen(uint64_t *out, size_t room) {
    if (room < 2) return;
    out[0] = opened, out[1] = opened_bytes;
}

/* `internalDataPath`. Returns its length, or 0 when there is none that fits. */
uint32_t sausage_android_files(char *out, size_t room) {
    ANativeActivity *a = sausage_android_activity();
    const char *path = a ? a->internalDataPath : NULL;
    size_t n = path ? strlen(path) : 0;
    if (n > room) return 0;
    if (n) memcpy(out, path, n);
    return (uint32_t)n;
}
#endif
