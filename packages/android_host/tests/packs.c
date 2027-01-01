/* An APK's assets, played on a desktop: a file with packs at odd places in it. tools/android_proof.ts builds it with csrc/packs.c compiled as
 * for Android. */
#define _GNU_SOURCE
#include "android_host.h"
#include <android/asset_manager.h>
#include <android/native_activity.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern uint32_t sausage_android_pack(uint32_t i, char *name, size_t name_room, uint64_t *out, size_t room);
extern uint32_t sausage_android_files(char *out, size_t room);
extern void sausage_android_packs_seen(uint64_t *out, size_t room);

#define CHECK(x) do { if (!(x)) { printf("%d: not so: %s\n", __LINE__, #x); exit(1); } } while (0)

/* As the system: every name of the folder, whatever it is. `start` of -1 is a compressed one. */
static const struct { const char *name; long start, len; } HAS[] = { { "notes.txt", 1, 2 }, { ".patty", 1, 2 }, { "boot.patty", 13, 5 }, { "base.patty", 101, 7 }, { "small.patty", -1, 9 }, { "gone.patty", -2, 9 } };
enum { COUNT = sizeof HAS / sizeof *HAS };
static char path[] = "/tmp/sausage_packs_XXXXXX";
static int dirs, assets, at, fail_with;
AAssetDir *AAssetManager_openDir(AAssetManager *m, const char *dir) { CHECK(m == (AAssetManager *)3 && !*dir); dirs++, at = 0; return (AAssetDir *)4; }
const char *AAssetDir_getNextFileName(AAssetDir *d) { (void)d; return at < COUNT ? HAS[at++].name : NULL; }
void AAssetDir_close(AAssetDir *d) { (void)d; dirs--; }
AAsset *AAssetManager_open(AAssetManager *m, const char *name, int mode) {
    (void)m, (void)mode;
    CHECK(!dirs);
    for (int i = 0; i < COUNT; i++) if (!strcmp(HAS[i].name, name) && HAS[i].start != -2) return assets++, (AAsset *)(intptr_t)(i + 1);
    errno = ENOENT;
    return NULL;
}
int AAsset_openFileDescriptor64(AAsset *a, off64_t *start, off64_t *len) {
    int i = (int)(intptr_t)a - 1;
    if (fail_with) return errno = fail_with, -1;
    if (HAS[i].start < 0) return -1;
    *start = HAS[i].start, *len = HAS[i].len;
    return open(path, O_RDONLY);
}
void AAsset_close(AAsset *a) { (void)a; assets--; }

static ANativeActivity a = { .internalDataPath = "/data/user/0/com.example/files", .assetManager = (AAssetManager *)3 };
static ANativeActivity *now;
struct ANativeActivity *sausage_android_activity(void) { return now; }

static int open_files(void) {
    int n = 0;
    DIR *d = opendir("/proc/self/fd");
    while (readdir(d)) n++;
    closedir(d);
    return n;
}

int main(void) {
    char name[256], text[16] = { 0 };
    uint64_t out[3];
    CHECK(sausage_android_pack(0, name, sizeof name, out, 3) == 0 && !sausage_android_files(name, sizeof name));
    now = &a;
    int f = mkstemp(path);
    CHECK(pwrite(f, "first", 5, 13) == 5 && pwrite(f, "another", 7, 101) == 7);
    close(f);
    int before = open_files();
    for (int round = 0; round < 10; round++) {
        uint64_t fds[2];
        for (uint32_t i = 0; i < 2; i++) {
            CHECK(sausage_android_pack(i, name, sizeof name, out, 3) == 1 && !dirs && !assets);
            CHECK(!strcmp(name, i ? "base.patty" : "boot.patty") && out[1] == (i ? 101 : 13) && out[2] == (i ? 7 : 5));
            CHECK(fcntl((int)out[0], F_GETFD) & FD_CLOEXEC);
            CHECK(pread((int)out[0], text, out[2], (off_t)out[1]) == (ssize_t)out[2] && !strncmp(text, i ? "another" : "first", out[2]));
            fds[i] = out[0];
        }
        CHECK(fds[0] != fds[1]);
        close((int)fds[0]), close((int)fds[1]);
    }
    CHECK(sausage_android_pack(2, name, sizeof name, out, 3) == 2 && !strcmp(name, "small.patty"));
    CHECK(sausage_android_pack(3, name, sizeof name, out, 3) == 3 && !strcmp(name, "gone.patty") && out[0] == ENOENT);
    CHECK(sausage_android_pack(4, name, sizeof name, out, 3) == 0);
    CHECK(sausage_android_pack(0, name, 5, out, 3) == 3 && !name[0]);
    fail_with = EMFILE;
    CHECK(sausage_android_pack(0, name, sizeof name, out, 3) == 3 && out[0] == EMFILE);
    CHECK(!dirs && !assets && open_files() == before);
    sausage_android_packs_seen(out, 2);
    CHECK(out[0] == 20 && out[1] == 120);
    CHECK(sausage_android_files(name, sizeof name) == strlen(a.internalDataPath) && !memcmp(name, a.internalDataPath, strlen(a.internalDataPath)) && !sausage_android_files(name, 5));
    unlink(path);
    printf("20 packs opened and closed, a compressed one refused, no file left open\n");
}
