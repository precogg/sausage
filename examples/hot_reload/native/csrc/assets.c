/*
 * A stand-in for a GPU backend. The host owns the meshes and gives the game plain numbers for them;
 * the game reaches the host only through the `HostApi` it is handed when its library opens.
 */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#else
#include <pthread.h>
#endif
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

typedef struct HostApi {
    uint32_t (*mesh)(const uint8_t *name, size_t len);
} HostApi;

/* -------- the host's side -------- */

enum { MAX_MESHES = 64 };
static struct { char name[32]; } g_meshes[MAX_MESHES];
static uint32_t g_mesh_count;
static uint64_t g_requests;

/* The same name always gives the same id, so asking again after a reload loads nothing. */
static uint32_t host_mesh(const uint8_t *name, size_t len) {
    g_requests++;
    if (len >= sizeof g_meshes[0].name) return 0;
    for (uint32_t i = 0; i < g_mesh_count; i++) {
        if (strlen(g_meshes[i].name) == len && !memcmp(g_meshes[i].name, name, len)) return i + 1;
    }
    if (g_mesh_count == MAX_MESHES) return 0;
    memcpy(g_meshes[g_mesh_count].name, name, len);
    return ++g_mesh_count;
}

static const HostApi g_host_api = { host_mesh };

uint64_t hot_native_host_api(void) { return (uint64_t)(uintptr_t)&g_host_api; }
uint32_t hot_native_mesh_count(void) { return g_mesh_count; }
uint64_t hot_native_requests(void) { return g_requests; }

/*
 * How many thread-exit hooks this process can still register. A game library registers one; if this
 * drops across reloads, unloaded libraries left theirs behind, and a thread that exits will crash.
 */
uint32_t hot_native_free_hooks(void) {
#ifdef _WIN32
    static DWORD slots[8192];
    uint32_t n = 0;
    while (n < 8192 && (slots[n] = FlsAlloc(NULL)) != FLS_OUT_OF_INDEXES) n++;
    for (uint32_t i = 0; i < n; i++) FlsFree(slots[i]);
    return n;
#else
    static pthread_key_t keys[4096];
    uint32_t n = 0;
    while (n < 4096 && !pthread_key_create(&keys[n], NULL)) n++;
    for (uint32_t i = 0; i < n; i++) pthread_key_delete(keys[i]);
    return n;
#endif
}

/* Memory of this process: private bytes on Windows, where the resident part follows what else the machine does. */
int64_t hot_native_memory_kb(void) {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX m;
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&m, sizeof m)) return 0;
    return (int64_t)(m.PrivateUsage / 1024);
#else
    long long all, resident = 0;
    FILE *f = fopen("/proc/self/statm", "r");
    if (!f) return 0;
    if (fscanf(f, "%lld %lld", &all, &resident) != 2) resident = 0;
    fclose(f);
    return resident * 4;
#endif
}

/* -------- the game library's side: its own copy of these globals -------- */

static const HostApi *g_api;

void hot_native_bind(uint64_t api) { g_api = (const HostApi *)(uintptr_t)api; }
uint32_t hot_native_mesh(const uint8_t *name, size_t len) { return g_api ? g_api->mesh(name, len) : 0; }
