/*
 * Steamworks behind platform.Online and platform.Net (ADR 0068), behind awards.Storefront and save.Cloud (ADR 0094), and as the
 * shop for packs and mods (ADR 0089). libsteam_api is loaded at run time by name, never linked, so a game without it builds, links and runs as before; declarations are in steam_flat.h.
 *
 * Everything happens on the caller's thread. Callbacks use manual dispatch: sausage_steam_next and the relay's poll run
 * them, turn them into events in a queue, and nothing calls back into Blood. Steam's own threads never see this code.
 *
 * The relay frames each message with a small header so that it keeps ENet's promises on a channel, which Steam's do
 * not: an unreliable message that comes late, twice, or before the reliable one sent ahead of it is held or dropped. An
 * unordered one goes to the game as Steam delivers it.
 */
#if !defined(_WIN32)
#define _GNU_SOURCE // setenv, readlink, clock_gettime
#endif
#include "steam_shim.h"
#include "steam_flat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define SG_LIBRARY "steam_api64.dll"
#else
#include <dlfcn.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#define SG_LIBRARY "libsteam_api.dylib"
#else
#define SG_LIBRARY "libsteam_api.so"
#endif
#endif

#define SG_PATH_MAX 4096
#define SG_EVENTS_MAX 256
#define SG_FOUND_MAX 256
#define SG_CONTENT_EVENTS_MAX 64
#define SG_SUBSCRIBED_MAX 65536  // more items than this are not asked for
#define SG_ITEMS_MAX 8192         // events and messages waiting for the game's poll
#define SG_BYTES_MAX (16u << 20)  // bytes of messages read from Steam and not yet polled; past it they wait in Steam
#define SG_BATCH 32               // messages read from Steam at a time
#define SG_HELD_MAX 32
#define SG_HELD_BYTES_MAX (1u << 20) // of one peer: what waits for a reliable one that never comes takes nobody else's room
#define SG_CHANNELS_MAX 255
// The header's second byte is how it was sent, SG_RELAY_*. Only an unreliable one has numbers after it.
#define SG_HEADER_SHORT 2
#define SG_HEADER_UNRELIABLE 10

typedef struct SgFns {
#define SG_FIELD(ret, name, args) ret (*name) args;
    SG_STEAM_FUNCTIONS(SG_FIELD)
#undef SG_FIELD
} SgFns;

typedef struct SgAppsFns {
#define SG_FIELD(ret, name, args) ret (*name) args;
    SG_STEAM_APPS_FUNCTIONS(SG_FIELD)
    SG_STEAM_LANGUAGE_FUNCTIONS(SG_FIELD)
} SgAppsFns;
typedef struct SgUgcFns {
    SG_STEAM_UGC_FUNCTIONS(SG_FIELD)
#undef SG_FIELD
} SgUgcFns;

typedef struct SgEventItem {
    SgSteamEvent ev;
    uint64_t *ids;
    uint8_t *text;
} SgEventItem;

typedef struct SgItem {
    uint32_t kind, peer_id, channel, length;
    uint64_t account; // whose peer it is, for sausage_steam_account_of after the connection ended
    uint8_t *data;
} SgItem;

typedef struct SgHeld {
    uint32_t channel, after, seq, length;
    uint8_t *data;
} SgHeld;

// CLOSING: the peer went, and what it sent before is still being handed over; then the game hears Disconnected.
enum { SG_SLOT_FREE, SG_SLOT_WAITING, SG_SLOT_ACCEPTED, SG_SLOT_DIALING, SG_SLOT_CONNECTED, SG_SLOT_CLOSING };

typedef struct SgConn {
    uint32_t state; // SG_SLOT_*
    SgHSteamNetConnection conn;
    uint64_t account;
    uint32_t peer_id;
    bool told; // the game was handed Connected, and is owed Disconnected
    uint64_t deadline_ms;
    uint32_t *tx_reliable, *tx_unreliable; // per channel: reliable messages sent, last unreliable sequence sent
    uint32_t *rx_reliable, *rx_unreliable; // per channel: reliable messages delivered, last unreliable sequence delivered
    SgHeld held[SG_HELD_MAX];
    uint32_t n_held, bytes_held;
    bool empty; // nothing is left in Steam, in this round of relay_service
} SgConn;

typedef struct SgRelay {
    int open;
    SgHSteamListenSocket listen;
    uint32_t channels, max_peers, member_wait_ms, next_id;
    uint64_t lobby;
    SgConn *conns;
    uint32_t n_conns;
    SgItem *items; // a ring of SG_ITEMS_MAX
    uint32_t items_head, items_len;
    uint64_t bytes_queued; // of queued messages, and of held_item
    uint32_t next_conn;    // who is read first in the next round
    SgItem held_item;      // the item the last poll handed out, until the next
    uint64_t *refused;
    uint32_t n_refused, cap_refused;
    SgRelayStats stats;
} SgRelay;

typedef struct SgSteam {
    void *lib;
    SgFns f;
    SgHSteamPipe pipe;
    SgISteamUser *user;
    SgISteamFriends *friends;
    SgISteamUtils *utils;
    SgISteamMatchmaking *mm;
    SgISteamNetworkingSockets *sockets;
    SgISteamNetworkingUtils *net_utils;
    SgISteamUserStats *stats;
    SgISteamRemoteStorage *cloud;
    uint32_t stats_sent, stats_failed, stats_refused;
    uint32_t cloud_changes, cloud_write, cloud_result;
    SgSteamAPICall cloud_call; // the write under way
    uint8_t *cloud_bytes;      // its bytes, kept until it ends: Valve does not say whether Steam copies them
    uint32_t logged_on;
    bool overlay_open;
    bool typing, keyboard; // text input is on; and Steam's keyboard is there for it
    SgSteamRect typed_into;
    SgEventItem events[SG_EVENTS_MAX]; // a ring
    uint32_t ev_head, ev_len;
    uint32_t ev_dropped;
    SgAppsFns af;
    SgUgcFns uf;
    SgISteamApps *apps; // NULL without DLC, and `why` says what is missing
    SgISteamApps *language; // the same interface, NULL when it does not say the game's language
    SgISteamUGC *ugc;   // the same for the Workshop
    char apps_why[96], ugc_why[96];
    SgContentEvent content[SG_CONTENT_EVENTS_MAX]; // a ring of its own: what comes from it needs no room of Online's
    uint32_t cn_head, cn_len, cn_dropped, cn_foreign;
    SgRelay relay;
} SgSteam;

// The libraries with an open session. Blood calls in from one thread, so this needs no lock.
#define SG_SESSIONS_MAX 64
static void *g_open_libs[SG_SESSIONS_MAX];

static SgSteam *steam_of(uint64_t s) { return (SgSteam *)(uintptr_t)s; }

static uint64_t now_ms(void) {
#if defined(_WIN32)
    return GetTickCount64();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
#endif
}

/* ---- Loading ---- */

static void *library_open(const char *path) {
#if defined(_WIN32)
    return (void *)LoadLibraryExA(path, NULL, strchr(path, '\\') || strchr(path, '/') ? LOAD_WITH_ALTERED_SEARCH_PATH : 0);
#else
    return dlopen(path, RTLD_NOW | RTLD_LOCAL);
#endif
}

static void *library_symbol(void *lib, const char *name) {
#if defined(_WIN32)
    return (void *)GetProcAddress((HMODULE)lib, name);
#else
    return dlsym(lib, name);
#endif
}

/* The folder of the running program, with a trailing separator, or "". */
static void program_dir(char *out, size_t out_len) {
    out[0] = '\0';
    char path[SG_PATH_MAX];
    size_t n = 0;
#if defined(_WIN32)
    DWORD got = GetModuleFileNameA(NULL, path, (DWORD)sizeof path);
    if (got == 0 || got >= sizeof path) return;
    n = got;
    while (n > 0 && path[n - 1] != '\\' && path[n - 1] != '/') n--;
#elif defined(__APPLE__)
    uint32_t size = (uint32_t)sizeof path;
    if (_NSGetExecutablePath(path, &size) != 0) return;
    n = strlen(path);
    while (n > 0 && path[n - 1] != '/') n--;
#else
    ssize_t got = readlink("/proc/self/exe", path, sizeof path - 1);
    if (got <= 0) return;
    n = (size_t)got;
    while (n > 0 && path[n - 1] != '/') n--;
#endif
    if (n == 0 || n >= out_len) return;
    memcpy(out, path, n);
    out[n] = '\0';
}

static void set_env_once(const char *name, const char *value) {
#if defined(_WIN32)
    if (!getenv(name)) _putenv_s(name, value);
#else
    setenv(name, value, 0);
#endif
}

/* Writes printable ASCII only: Steam's message and paths go into a diagnostic. */
static uint32_t say(uint8_t *why, size_t why_len, const char *text) {
    size_t n = 0;
    for (const char *c = text; *c && n < why_len; ++c) why[n++] = (*c >= 32 && *c < 127) ? (uint8_t)*c : (uint8_t)'?';
    return (uint32_t)n;
}

static uint64_t refuse(SgSteamOpened *out, uint32_t outcome, uint8_t *why, size_t why_len, const char *text) {
    out->handle = 0;
    out->outcome = outcome;
    out->why_len = say(why, why_len, text);
    return 0;
}

/* The one version of an interface that the library has, or NULL. */
static void *accessor(void *lib, const char *format, uint32_t from, uint32_t to) {
    for (uint32_t v = from; v <= to; ++v) {
        char name[64];
        snprintf(name, sizeof name, format, v);
        void *(*get)(void) = (void *(*)(void))library_symbol(lib, name);
        if (get) return get();
    }
    return NULL;
}

/* DLC and the Workshop, each if all of it is there. A game does without either, so nothing here stops Steam from opening. */
static void content_open(SgSteam *s, void *lib) {
    const char *missing = NULL;
#define SG_RESOLVE(ret, name, args) \
    s->TABLE.name = (ret(*) args)library_symbol(lib, #name); \
    if (!s->TABLE.name && !missing) missing = #name;
#define TABLE af
    SG_STEAM_APPS_FUNCTIONS(SG_RESOLVE)
    SgISteamApps *apps = accessor(lib, SG_APPS_ACCESSOR, SG_APPS_VERSION_MIN, SG_APPS_VERSION_MAX);
    if (!missing) {
        s->apps = apps;
        if (!s->apps) missing = "ISteamApps";
    }
    if (missing) snprintf(s->apps_why, sizeof s->apps_why, "%s", missing);
    missing = NULL;
    SG_STEAM_LANGUAGE_FUNCTIONS(SG_RESOLVE)
#undef TABLE
    if (!missing) s->language = apps;
    missing = NULL;
#define TABLE uf
    SG_STEAM_UGC_FUNCTIONS(SG_RESOLVE)
#undef TABLE
#undef SG_RESOLVE
    if (!missing) {
        s->ugc = accessor(lib, SG_UGC_ACCESSOR, SG_UGC_VERSION_MIN, SG_UGC_VERSION_MAX);
        if (!s->ugc) missing = "ISteamUGC";
    }
    if (missing) snprintf(s->ugc_why, sizeof s->ugc_why, "%s", missing);
}

uint64_t sausage_steam_open(const uint8_t *path, size_t path_len, uint32_t app_id, SgSteamOpened *out, size_t out_len, uint8_t *why, size_t why_len) {
    if (out_len == 0) return 0;
    char tried[3 * SG_PATH_MAX + 64] = "";
    char candidate[SG_PATH_MAX] = "";
    void *lib = NULL;
    if (path_len > 0) {
        if (path_len >= sizeof candidate || memchr(path, 0, path_len)) return refuse(out, SG_OPEN_BAD_PATH, why, why_len, "the path is too long or has a NUL byte");
        memcpy(candidate, path, path_len);
        candidate[path_len] = '\0';
        lib = library_open(candidate);
        snprintf(tried, sizeof tried, "%s", candidate);
    } else {
        // Where the owner may put it: named by SAUSAGE_STEAM_API, beside the program, or where the system looks.
        const char *named = getenv("SAUSAGE_STEAM_API");
        if (named && *named && strlen(named) < sizeof candidate) {
            snprintf(candidate, sizeof candidate, "%s", named);
            lib = library_open(candidate);
            snprintf(tried, sizeof tried, "%s (SAUSAGE_STEAM_API)", candidate);
        }
        if (!lib) {
            char dir[SG_PATH_MAX - 64];
            program_dir(dir, sizeof dir);
            if (dir[0] && strlen(dir) + strlen(SG_LIBRARY) < sizeof candidate) {
                snprintf(candidate, sizeof candidate, "%s%s", dir, SG_LIBRARY);
                lib = library_open(candidate);
                size_t used = strlen(tried);
                snprintf(tried + used, sizeof tried - used, "%s%s", used ? ", " : "", candidate);
            }
        }
        if (!lib) {
            snprintf(candidate, sizeof candidate, "%s", SG_LIBRARY);
            lib = library_open(SG_LIBRARY);
            size_t used = strlen(tried);
            snprintf(tried + used, sizeof tried - used, "%s%s (system search)", used ? ", " : "", SG_LIBRARY);
        }
    }
    if (!lib) {
        char text[sizeof tried + 32];
        snprintf(text, sizeof text, "looked in %s", tried);
        return refuse(out, SG_OPEN_NO_LIBRARY, why, why_len, text);
    }
    // The same library loaded again is the same Steam: a second session would shut the first down when it closed.
    int free_at = -1;
    for (int i = 0; i < SG_SESSIONS_MAX; ++i) {
        if (g_open_libs[i] == lib) return refuse(out, SG_OPEN_ALREADY, why, why_len, candidate[0] ? candidate : SG_LIBRARY);
        if (!g_open_libs[i] && free_at < 0) free_at = i;
    }
    if (free_at < 0) return refuse(out, SG_OPEN_FAILED, why, why_len, "too many sessions");

    SgSteam *s = calloc(1, sizeof *s);
    if (!s) return refuse(out, SG_OPEN_FAILED, why, why_len, "out of memory");
#define SG_RESOLVE(ret, name, args) \
    s->f.name = (ret(*) args)library_symbol(lib, #name); \
    if (!s->f.name) { \
        free(s); \
        char text[SG_PATH_MAX + 160]; \
        snprintf(text, sizeof text, "%s has no " #name ": it is not from Steamworks SDK 1.65", candidate); \
        return refuse(out, SG_OPEN_OLD_LIBRARY, why, why_len, text); \
    }
    SG_STEAM_FUNCTIONS(SG_RESOLVE)
#undef SG_RESOLVE

    if (app_id != 0) {
        // What steam_appid.txt would say, for a run that Steam did not start.
        char id[16];
        snprintf(id, sizeof id, "%u", app_id);
        set_env_once("SteamAppId", id);
        set_env_once("SteamGameId", id);
    }
    char err[SG_STEAM_ERR_MSG + 1];
    memset(err, 0, sizeof err);
    int32_t init = s->f.SteamAPI_InitFlat(err);
    err[SG_STEAM_ERR_MSG] = '\0';
    if (init != SG_INIT_OK) {
        free(s);
        uint32_t outcome = init == SG_INIT_NO_STEAM_CLIENT ? SG_OPEN_NO_CLIENT : init == SG_INIT_VERSION_MISMATCH ? SG_OPEN_VERSION_MISMATCH : SG_OPEN_FAILED;
        return refuse(out, outcome, why, why_len, err[0] ? err : "SteamAPI_InitFlat failed");
    }
    s->f.SteamAPI_ManualDispatch_Init();
    s->pipe = s->f.SteamAPI_GetHSteamPipe();
    s->user = s->f.SteamAPI_SteamUser_v023();
    s->friends = s->f.SteamAPI_SteamFriends_v018();
    s->utils = s->f.SteamAPI_SteamUtils_v011();
    s->mm = s->f.SteamAPI_SteamMatchmaking_v009();
    s->sockets = s->f.SteamAPI_SteamNetworkingSockets_SteamAPI_v013();
    s->net_utils = s->f.SteamAPI_SteamNetworkingUtils_SteamAPI_v004();
    s->stats = s->f.SteamAPI_SteamUserStats_v013();
    s->cloud = s->f.SteamAPI_SteamRemoteStorage_v016();
    if (!s->user || !s->friends || !s->utils || !s->mm || !s->sockets || !s->net_utils || !s->stats || !s->cloud) {
        s->f.SteamAPI_Shutdown();
        free(s);
        return refuse(out, SG_OPEN_VERSION_MISMATCH, why, why_len, "the Steam client lacks an interface of SDK 1.65: update Steam");
    }
    content_open(s, lib);
    s->logged_on = s->f.SteamAPI_ISteamUser_BLoggedOn(s->user) ? 1u : 0u;
    // So that the relay is ready by the time a lobby is.
    s->f.SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess(s->net_utils);
    // The library stays loaded for the rest of the run: Steam's threads may outlive SteamAPI_Shutdown.
    s->lib = lib;
    g_open_libs[free_at] = lib;
    out->handle = (uint64_t)(uintptr_t)s;
    out->outcome = SG_OPEN_OK;
    out->why_len = 0;
    return out->handle;
}

/* ---- Events ---- */

static void event_free(SgEventItem *e) {
    free(e->ids);
    free(e->text);
    memset(e, 0, sizeof *e);
}

/* How much the game needs an event, when the queue is full and one must go: lobby data first, as the game can read it
   again; then members coming and going, and Steam's servers, which it can ask again; answers and join requests last. */
static int event_need(uint32_t kind) {
    switch (kind) {
        case SG_EV_LOBBY_DATA: return 0;
        case SG_EV_MEMBER_JOINED:
        case SG_EV_MEMBER_LEFT:
        case SG_EV_SERVERS: return 1;
        default: return 2;
    }
}

static SgEventItem *event_at(SgSteam *s, uint32_t i) { return &s->events[(s->ev_head + i) % SG_EVENTS_MAX]; }

/* Drops the oldest of the least needed events waiting, and counts it. */
static void event_drop_one(SgSteam *s) {
    uint32_t victim = 0;
    int need = 3;
    for (uint32_t i = 0; i < s->ev_len && need > 0; ++i) {
        int n = event_need(event_at(s, i)->ev.kind);
        if (n < need) {
            need = n;
            victim = i;
        }
    }
    event_free(event_at(s, victim));
    for (uint32_t i = victim; i + 1 < s->ev_len; ++i) *event_at(s, i) = *event_at(s, i + 1);
    memset(event_at(s, s->ev_len - 1), 0, sizeof(SgEventItem));
    s->ev_len -= 1;
    s->ev_dropped += 1;
}

static SgEventItem *event_push(SgSteam *s, uint32_t kind) {
    if (s->ev_len == SG_EVENTS_MAX) event_drop_one(s); // the game has not polled Online for a long time
    SgEventItem *e = &s->events[(s->ev_head + s->ev_len) % SG_EVENTS_MAX];
    memset(e, 0, sizeof *e);
    e->ev.kind = kind;
    s->ev_len += 1;
    return e;
}

/* What Steam says of packs and mods. It is news only: whoever takes it asks Steam for the state. So the same news twice is once,
   and when there is no room, one that says to ask about everything stands for all of it. */
static void content_push(SgSteam *s, uint32_t kind, uint32_t app, uint64_t item, int32_t result) {
    if (app && app != s->f.SteamAPI_ISteamUtils_GetAppID(s->utils) && kind != SG_CN_DLC) {
        s->cn_foreign += 1;
        return;
    }
    for (uint32_t i = 0; i < s->cn_len; ++i) {
        SgContentEvent *w = &s->content[(s->cn_head + i) % SG_CONTENT_EVENTS_MAX];
        if (w->kind == SG_CN_LOOK_AGAIN) return;
        if (w->kind != kind || w->item != item || w->app != app) continue;
        w->result = result;
        return;
    }
    if (s->cn_len == SG_CONTENT_EVENTS_MAX) {
        s->cn_dropped += SG_CONTENT_EVENTS_MAX + 1u;
        s->cn_head = s->cn_len = 0;
        kind = SG_CN_LOOK_AGAIN;
        app = 0;
        item = 0;
        result = 0;
    }
    s->content[(s->cn_head + s->cn_len) % SG_CONTENT_EVENTS_MAX] = (SgContentEvent){ .kind = kind, .app = app, .item = item, .result = result };
    s->cn_len += 1;
}

/* ---- The relay ---- */

static void relay_status_changed(SgSteam *s, const SgConnectionStatusChanged *cb);
static void relay_service(SgSteam *s);

static void on_call_result(SgSteam *s, const SgAPICallCompleted *done) {
    union { SgLobbyCreated created; SgLobbyEnter enter; SgLobbyMatchList list; SgCloudWriteDone write; uint8_t bytes[256]; } r;
    memset(&r, 0, sizeof r);
    bool failed = true;
    if (done->param_size > sizeof r) return;
    if (!s->f.SteamAPI_ManualDispatch_GetAPICallResult(s->pipe, done->call, &r, (int32_t)done->param_size, done->callback, &failed)) failed = true;
    switch (done->callback) {
        case SG_CB_LOBBY_CREATED: {
            SgEventItem *e = event_push(s, SG_EV_LOBBY_CREATED);
            e->ev.request = done->call;
            e->ev.ok = !failed && r.created.result == SG_RESULT_OK && r.created.lobby != 0;
            e->ev.lobby = e->ev.ok ? r.created.lobby : 0;
            e->ev.code = failed ? 0u : (uint32_t)r.created.result;
            break;
        }
        case SG_CB_LOBBY_ENTER: {
            SgEventItem *e = event_push(s, SG_EV_LOBBY_ENTERED);
            e->ev.request = done->call;
            e->ev.ok = !failed && r.enter.response == SG_ENTER_SUCCESS;
            e->ev.lobby = failed ? 0 : r.enter.lobby;
            e->ev.code = failed ? 0u : r.enter.response;
            break;
        }
        case SG_CB_LOBBY_MATCH_LIST: {
            SgEventItem *e = event_push(s, SG_EV_LOBBIES_FOUND);
            e->ev.request = done->call;
            e->ev.ok = !failed;
            uint32_t n = failed ? 0u : r.list.count;
            if (n > SG_FOUND_MAX) n = SG_FOUND_MAX;
            if (n) e->ids = calloc(n, sizeof(uint64_t));
            if (!e->ids) n = 0;
            for (uint32_t i = 0; i < n; ++i) e->ids[i] = s->f.SteamAPI_ISteamMatchmaking_GetLobbyByIndex(s->mm, (int32_t)i);
            e->ev.count = n;
            break;
        }
        case SG_CB_CLOUD_WRITE_DONE:
            if (done->call != s->cloud_call) break;
            s->cloud_call = 0;
            s->cloud_result = failed ? 0u : (uint32_t)r.write.result;
            s->cloud_write = !failed && r.write.result == SG_RESULT_OK ? SG_CLOUD_WRITTEN : SG_CLOUD_WRITE_FAILED;
            free(s->cloud_bytes);
            s->cloud_bytes = NULL;
            break;
        default: break;
    }
}

static void on_callback(SgSteam *s, const SgCallbackMsg *msg) {
    const uint8_t *p = msg->param;
    size_t size = msg->param_size > 0 ? (size_t)msg->param_size : 0;
    switch (msg->callback) {
        case SG_CB_API_CALL_COMPLETED:
            if (size >= sizeof(SgAPICallCompleted)) on_call_result(s, (const SgAPICallCompleted *)p);
            break;
        case SG_CB_LOBBY_DATA_UPDATE:
            if (size >= sizeof(SgLobbyDataUpdate)) {
                const SgLobbyDataUpdate *u = (const SgLobbyDataUpdate *)p;
                if (!u->success) break;
                uint64_t account = u->member == u->lobby ? 0 : u->member;
                // It says only that something changed: one waiting for the same lobby and account says it already.
                bool told = false;
                for (uint32_t i = 0; i < s->ev_len && !told; ++i) {
                    const SgSteamEvent *w = &event_at(s, i)->ev;
                    told = w->kind == SG_EV_LOBBY_DATA && w->lobby == u->lobby && w->account == account;
                }
                if (told) break;
                SgEventItem *e = event_push(s, SG_EV_LOBBY_DATA);
                e->ev.ok = 1;
                e->ev.lobby = u->lobby;
                e->ev.account = account;
            }
            break;
        case SG_CB_LOBBY_CHAT_UPDATE:
            if (size >= sizeof(SgLobbyChatUpdate)) {
                const SgLobbyChatUpdate *u = (const SgLobbyChatUpdate *)p;
                SgEventItem *e = event_push(s, (u->state_change & SG_MEMBER_ENTERED) ? SG_EV_MEMBER_JOINED : SG_EV_MEMBER_LEFT);
                e->ev.ok = 1;
                e->ev.lobby = u->lobby;
                e->ev.account = u->changed;
                e->ev.code = u->state_change;
            }
            break;
        case SG_CB_GAME_OVERLAY_ACTIVATED:
            if (size >= sizeof(SgGameOverlayActivated)) s->overlay_open = ((const SgGameOverlayActivated *)p)->active != 0;
            break;
        case SG_CB_FLOATING_KEYBOARD_DISMISSED: s->keyboard = false; break;
        case SG_CB_GAME_LOBBY_JOIN_REQUESTED:
            if (size >= sizeof(SgLobbyJoinRequested)) {
                SgLobbyJoinRequested u;
                memcpy(&u, p, sizeof u);
                SgEventItem *e = event_push(s, SG_EV_JOIN_LOBBY);
                e->ev.ok = 1;
                e->ev.lobby = u.lobby;
                e->ev.account = u.friend_id;
            }
            break;
        case SG_CB_GAME_RICH_PRESENCE_JOIN_REQUESTED:
            if (size >= sizeof(SgRichPresenceJoinRequested)) {
                const SgRichPresenceJoinRequested *u = (const SgRichPresenceJoinRequested *)p;
                // Another player wrote it: it need not end, and is copied as bytes, unread.
                size_t n = 0;
                while (n < sizeof u->connect && u->connect[n]) n++;
                SgEventItem *e = event_push(s, SG_EV_JOIN_CONNECT);
                e->ev.ok = 1;
                memcpy(&e->ev.account, p, sizeof e->ev.account); // friend_id, first and packed to 1
                if (n) e->text = malloc(n);
                if (e->text) memcpy(e->text, u->connect, n);
                e->ev.count = e->text ? (uint32_t)n : 0u;
            }
            break;
        case SG_CB_SERVERS_CONNECTED:
        case SG_CB_SERVERS_DISCONNECTED: {
            s->logged_on = msg->callback == SG_CB_SERVERS_CONNECTED;
            SgEventItem *e = event_push(s, SG_EV_SERVERS);
            e->ev.ok = s->logged_on;
            break;
        }
        case SG_CB_USER_STATS_STORED:
            if (size >= sizeof(SgUserStatsStored)) {
                SgUserStatsStored u;
                memcpy(&u, p, sizeof u);
                if ((u.game & 0xFFFFFFu) != (s->f.SteamAPI_ISteamUtils_GetAppID(s->utils) & 0xFFFFFFu)) break;
                if (u.result == SG_RESULT_OK) s->stats_sent += 1;
                else if (u.result == SG_RESULT_INVALID_PARAM) s->stats_refused += 1;
                else s->stats_failed += 1;
            }
            break;
        case SG_CB_CLOUD_CHANGED: s->cloud_changes += 1; break;
        // Copied, as nothing says that Steam aligns them.
        case SG_CB_DLC_INSTALLED:
            if (size >= sizeof(SgDlcInstalled)) {
                SgDlcInstalled u;
                memcpy(&u, p, sizeof u);
                content_push(s, SG_CN_DLC, u.app, 0, SG_RESULT_OK);
            }
            break;
        case SG_CB_ITEM_INSTALLED:
            if (size >= offsetof(SgItemInstalled, item) + sizeof(uint64_t)) {
                SgItemInstalled u;
                memset(&u, 0, sizeof u);
                memcpy(&u, p, offsetof(SgItemInstalled, item) + sizeof(uint64_t));
                content_push(s, SG_CN_ITEM, u.app, u.item, SG_RESULT_OK);
            }
            break;
        case SG_CB_ITEM_DOWNLOADED:
            if (size >= offsetof(SgItemDownloaded, result) + sizeof(int32_t)) {
                SgItemDownloaded u;
                memset(&u, 0, sizeof u);
                memcpy(&u, p, offsetof(SgItemDownloaded, result) + sizeof(int32_t));
                content_push(s, SG_CN_ITEM_RESULT, u.app, u.item, u.result);
            }
            break;
        case SG_CB_SUBSCRIPTIONS_CHANGED:
            if (size >= sizeof(SgSubscriptionsChanged)) {
                SgSubscriptionsChanged u;
                memcpy(&u, p, sizeof u);
                content_push(s, SG_CN_SUBSCRIPTIONS, u.app, 0, SG_RESULT_OK);
            }
            break;
        case SG_CB_CONNECTION_STATUS_CHANGED:
            if (size >= sizeof(SgConnectionStatusChanged)) relay_status_changed(s, (const SgConnectionStatusChanged *)p);
            break;
        // LobbyEnter_t and LobbyCreated_t also come as callbacks. Only their call results become events, so LobbyEntered always
        // answers a join_lobby; joining from an invitation goes through JoinRequested and join_lobby too.
        default: break;
    }
}

/* Runs Steam's callbacks: the only place they run. */
static void pump(SgSteam *s) {
    s->f.SteamAPI_ManualDispatch_RunFrame(s->pipe);
    SgCallbackMsg msg;
    for (int guard = 0; guard < 4096 && s->f.SteamAPI_ManualDispatch_GetNextCallback(s->pipe, &msg); ++guard) {
        on_callback(s, &msg);
        s->f.SteamAPI_ManualDispatch_FreeLastCallback(s->pipe);
    }
    relay_service(s);
}

void sausage_steam_status(uint64_t h, SgSteamStatus *out, size_t out_len) {
    if (out_len == 0) return;
    SgSteam *s = steam_of(h);
    *out = (SgSteamStatus){
        .account = s->f.SteamAPI_ISteamUser_GetSteamID(s->user),
        .app_id = s->f.SteamAPI_ISteamUtils_GetAppID(s->utils),
        .logged_on = s->f.SteamAPI_ISteamUser_BLoggedOn(s->user) ? 1u : 0u,
        .overlay = s->f.SteamAPI_ISteamUtils_IsOverlayEnabled(s->utils) ? 1u : 0u,
        .relay = s->relay.open ? 1u : 0u,
        .dropped = s->ev_dropped,
    };
}

static bool on_deck(SgSteam *s) { return s->f.SteamAPI_ISteamUtils_IsRunningOnSteamHardware(s->utils) == SG_HARDWARE_STEAM_DECK; }

void sausage_steam_host(uint64_t h, SgSteamHost *out, size_t out_len) {
    if (out_len == 0) return;
    SgSteam *s = steam_of(h);
    pump(s);
    *out = (SgSteamHost){
        .steam_deck = on_deck(s) ? 1u : 0u,
        .big_picture = s->f.SteamAPI_ISteamUtils_IsSteamInBigPictureMode(s->utils) ? 1u : 0u,
        .overlay_open = s->overlay_open ? 1u : 0u,
    };
}

// A NaN fails the comparisons.
static int32_t whole(float v) { return v > -1e6f && v < 1e6f ? (int32_t)v : 0; }

uint32_t sausage_steam_keyboard(uint64_t h, uint32_t on, const SgSteamRect *area, size_t area_len) {
    SgSteam *s = steam_of(h);
    if (!on) {
        if (s->keyboard) s->f.SteamAPI_ISteamUtils_DismissFloatingGamepadTextInput(s->utils);
        s->typing = s->keyboard = false;
        return 0;
    }
    const SgSteamRect r = area_len ? *area : (SgSteamRect){ 0 };
    // A keyboard that is there stays, also when its box moves.
    const bool another = memcmp(&r, &s->typed_into, sizeof r) != 0;
    s->typed_into = r;
    if (s->typing && (s->keyboard || !another)) return s->keyboard ? 1 : 0;
    s->typing = true;
    s->keyboard = (on_deck(s) || s->f.SteamAPI_ISteamUtils_IsSteamInBigPictureMode(s->utils))
        && s->f.SteamAPI_ISteamUtils_ShowFloatingGamepadTextInput(s->utils, SG_KEYBOARD_SINGLE_LINE, whole(r.x), whole(r.y), whole(r.w), whole(r.h));
    return s->keyboard ? 1 : 0;
}

uint32_t sausage_steam_next(uint64_t h, SgSteamEvent *out, size_t out_len, uint64_t *ids, size_t ids_len, uint8_t *text, size_t text_len) {
    if (out_len == 0) return 0;
    SgSteam *s = steam_of(h);
    if (s->ev_len == 0) pump(s);
    if (s->ev_len == 0) {
        *out = (SgSteamEvent){ .kind = SG_EV_NONE };
        return 0;
    }
    SgEventItem *e = &s->events[s->ev_head];
    *out = e->ev;
    if (e->ids) {
        uint32_t n = e->ev.count < ids_len ? e->ev.count : (uint32_t)ids_len;
        memcpy(ids, e->ids, n * sizeof(uint64_t));
        out->count = n;
    } else if (e->text) {
        uint32_t n = e->ev.count < text_len ? e->ev.count : (uint32_t)text_len;
        memcpy(text, e->text, n);
        out->count = n;
    } else {
        out->count = 0;
    }
    event_free(e);
    s->ev_head = (s->ev_head + 1) % SG_EVENTS_MAX;
    s->ev_len -= 1;
    return 1;
}

/* ---- Lobbies, names, presence ---- */

/* A NUL-ended copy of a key or value Blood passed, or false when it is too long or has a NUL. */
static bool c_text(char *out, size_t cap, const uint8_t *in, size_t len) {
    if (len >= cap || (len && memchr(in, 0, len))) return false;
    if (len) memcpy(out, in, len);
    out[len] = '\0';
    return true;
}

static uint64_t copy_out(const char *value, uint8_t *out, size_t out_len) {
    if (!value) return 0;
    size_t n = strlen(value);
    if (out_len) memcpy(out, value, n < out_len ? n : out_len);
    return n;
}

static int32_t lobby_type_of(uint32_t kind) {
    switch (kind) {
        case 1: return SG_LOBBY_FRIENDS_ONLY;
        case 2: return SG_LOBBY_PUBLIC;
        case 3: return SG_LOBBY_INVISIBLE;
        default: return SG_LOBBY_PRIVATE;
    }
}

uint64_t sausage_steam_create_lobby(uint64_t h, uint32_t kind, uint32_t max_members) {
    SgSteam *s = steam_of(h);
    if (max_members == 0 || max_members > SG_LOBBY_MEMBERS_MAX) return 0;
    return s->f.SteamAPI_ISteamMatchmaking_CreateLobby(s->mm, lobby_type_of(kind), (int32_t)max_members);
}

uint64_t sausage_steam_join_lobby(uint64_t h, uint64_t lobby) {
    SgSteam *s = steam_of(h);
    return lobby ? s->f.SteamAPI_ISteamMatchmaking_JoinLobby(s->mm, lobby) : 0;
}

uint64_t sausage_steam_find_lobbies(uint64_t h, const SgLobbyFilter *filters, size_t n_filters, const uint8_t *text, size_t text_len, uint32_t slots, uint32_t max_results, uint32_t distance) {
    SgSteam *s = steam_of(h);
    char key[SG_LOBBY_KEY_MAX + 1], value[SG_LOBBY_VALUE_MAX + 1];
    // Check them all before adding any: Steam keeps filters until the next request.
    for (size_t i = 0; i < n_filters; ++i) {
        const SgLobbyFilter *f = &filters[i];
        if ((uint64_t)f->key_at + f->key_len > text_len || (uint64_t)f->value_at + f->value_len > text_len) return 0;
        if (!c_text(key, sizeof key, text + f->key_at, f->key_len) || !key[0]) return 0;
        if (!f->numeric && !c_text(value, sizeof value, text + f->value_at, f->value_len)) return 0;
        if (f->compare < SG_CMP_LESS_OR_EQUAL || f->compare > SG_CMP_NOT_EQUAL) return 0;
    }
    for (size_t i = 0; i < n_filters; ++i) {
        const SgLobbyFilter *f = &filters[i];
        c_text(key, sizeof key, text + f->key_at, f->key_len);
        if (f->numeric) {
            s->f.SteamAPI_ISteamMatchmaking_AddRequestLobbyListNumericalFilter(s->mm, key, f->number, f->compare);
        } else {
            c_text(value, sizeof value, text + f->value_at, f->value_len);
            s->f.SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter(s->mm, key, value, f->compare);
        }
    }
    if (slots) s->f.SteamAPI_ISteamMatchmaking_AddRequestLobbyListFilterSlotsAvailable(s->mm, (int32_t)slots);
    if (max_results) s->f.SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter(s->mm, (int32_t)(max_results < SG_FOUND_MAX ? max_results : SG_FOUND_MAX));
    s->f.SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter(s->mm, distance <= SG_DISTANCE_WORLDWIDE ? (int32_t)distance : SG_DISTANCE_DEFAULT);
    return s->f.SteamAPI_ISteamMatchmaking_RequestLobbyList(s->mm);
}

void sausage_steam_leave_lobby(uint64_t h, uint64_t lobby) {
    SgSteam *s = steam_of(h);
    if (lobby) s->f.SteamAPI_ISteamMatchmaking_LeaveLobby(s->mm, lobby);
}

uint64_t sausage_steam_lobby_data(uint64_t h, uint64_t lobby, const uint8_t *key, size_t key_len, uint8_t *out, size_t out_len) {
    SgSteam *s = steam_of(h);
    char k[SG_LOBBY_KEY_MAX + 1];
    if (!c_text(k, sizeof k, key, key_len)) return 0;
    return copy_out(s->f.SteamAPI_ISteamMatchmaking_GetLobbyData(s->mm, lobby, k), out, out_len);
}

uint32_t sausage_steam_set_lobby_data(uint64_t h, uint64_t lobby, const uint8_t *key, size_t key_len, const uint8_t *value, size_t value_len) {
    SgSteam *s = steam_of(h);
    char k[SG_LOBBY_KEY_MAX + 1], v[SG_LOBBY_VALUE_MAX + 1];
    if (!c_text(k, sizeof k, key, key_len) || !k[0] || !c_text(v, sizeof v, value, value_len)) return 0;
    return s->f.SteamAPI_ISteamMatchmaking_SetLobbyData(s->mm, lobby, k, v) ? 1u : 0u;
}

uint64_t sausage_steam_member_data(uint64_t h, uint64_t lobby, uint64_t member, const uint8_t *key, size_t key_len, uint8_t *out, size_t out_len) {
    SgSteam *s = steam_of(h);
    char k[SG_LOBBY_KEY_MAX + 1];
    if (!c_text(k, sizeof k, key, key_len)) return 0;
    return copy_out(s->f.SteamAPI_ISteamMatchmaking_GetLobbyMemberData(s->mm, lobby, member, k), out, out_len);
}

uint32_t sausage_steam_set_member_data(uint64_t h, uint64_t lobby, const uint8_t *key, size_t key_len, const uint8_t *value, size_t value_len) {
    SgSteam *s = steam_of(h);
    char k[SG_LOBBY_KEY_MAX + 1], v[SG_LOBBY_VALUE_MAX + 1];
    if (!c_text(k, sizeof k, key, key_len) || !k[0] || !c_text(v, sizeof v, value, value_len)) return 0;
    s->f.SteamAPI_ISteamMatchmaking_SetLobbyMemberData(s->mm, lobby, k, v);
    return 1;
}

uint32_t sausage_steam_members(uint64_t h, uint64_t lobby, uint64_t *out, size_t out_len) {
    SgSteam *s = steam_of(h);
    int32_t n = s->f.SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(s->mm, lobby);
    if (n < 0) n = 0;
    uint32_t written = 0;
    for (int32_t i = 0; i < n && written < out_len; ++i) {
        uint64_t m = s->f.SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(s->mm, lobby, i);
        if (m) out[written++] = m;
    }
    return written;
}

uint64_t sausage_steam_lobby_owner(uint64_t h, uint64_t lobby) {
    SgSteam *s = steam_of(h);
    return s->f.SteamAPI_ISteamMatchmaking_GetLobbyOwner(s->mm, lobby);
}

uint32_t sausage_steam_member_limit(uint64_t h, uint64_t lobby) {
    SgSteam *s = steam_of(h);
    int32_t n = s->f.SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit(s->mm, lobby);
    return n > 0 ? (uint32_t)n : 0u;
}

uint32_t sausage_steam_set_joinable(uint64_t h, uint64_t lobby, uint32_t joinable) {
    SgSteam *s = steam_of(h);
    return s->f.SteamAPI_ISteamMatchmaking_SetLobbyJoinable(s->mm, lobby, joinable != 0) ? 1u : 0u;
}

uint32_t sausage_steam_set_lobby_kind(uint64_t h, uint64_t lobby, uint32_t kind) {
    SgSteam *s = steam_of(h);
    return s->f.SteamAPI_ISteamMatchmaking_SetLobbyType(s->mm, lobby, lobby_type_of(kind)) ? 1u : 0u;
}

uint32_t sausage_steam_invite(uint64_t h, uint64_t lobby) {
    SgSteam *s = steam_of(h);
    // The overlay hooks only when Steam started the game, or started before its window.
    if (!lobby || !s->f.SteamAPI_ISteamUtils_IsOverlayEnabled(s->utils)) return 0;
    s->f.SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog(s->friends, lobby);
    return 1;
}

uint32_t sausage_steam_set_presence(uint64_t h, const uint8_t *key, size_t key_len, const uint8_t *value, size_t value_len) {
    SgSteam *s = steam_of(h);
    char k[SG_PRESENCE_KEY_MAX + 1], v[SG_PRESENCE_VALUE_MAX + 1];
    if (!c_text(k, sizeof k, key, key_len) || !k[0] || !c_text(v, sizeof v, value, value_len)) return 0;
    return s->f.SteamAPI_ISteamFriends_SetRichPresence(s->friends, k, v) ? 1u : 0u;
}

void sausage_steam_clear_presence(uint64_t h) {
    SgSteam *s = steam_of(h);
    s->f.SteamAPI_ISteamFriends_ClearRichPresence(s->friends);
}

uint64_t sausage_steam_name_of(uint64_t h, uint64_t account, uint8_t *out, size_t out_len) {
    SgSteam *s = steam_of(h);
    uint64_t me = s->f.SteamAPI_ISteamUser_GetSteamID(s->user);
    const char *name = account == 0 || account == me ? s->f.SteamAPI_ISteamFriends_GetPersonaName(s->friends)
                                                      : s->f.SteamAPI_ISteamFriends_GetFriendPersonaName(s->friends, account);
    return copy_out(name, out, out_len);
}

uint64_t sausage_steam_game_language(uint64_t h, uint8_t *out, size_t out_len) {
    SgSteam *s = steam_of(h);
    return s->language ? copy_out(s->af.SteamAPI_ISteamApps_GetCurrentGameLanguage(s->language), out, out_len) : 0;
}

/* ---- Awards and stats ---- */

void sausage_steam_stats(uint64_t h, SgSteamStats *out, size_t out_len) {
    if (out_len == 0) return;
    SgSteam *s = steam_of(h);
    pump(s);
    *out = (SgSteamStats){
        .account = s->f.SteamAPI_ISteamUser_GetSteamID(s->user),
        .sent = s->stats_sent,
        .failed = s->stats_failed,
        .refused = s->stats_refused,
    };
}

uint32_t sausage_steam_award(uint64_t h, const uint8_t *name, size_t name_len) {
    SgSteam *s = steam_of(h);
    char n[SG_STAT_NAME_MAX];
    bool achieved = false;
    if (!c_text(n, sizeof n, name, name_len) || !s->f.SteamAPI_ISteamUserStats_GetAchievement(s->stats, n, &achieved)) return 0;
    return achieved ? 2u : 1u;
}

uint32_t sausage_steam_unlock(uint64_t h, const uint8_t *name, size_t name_len) {
    SgSteam *s = steam_of(h);
    char n[SG_STAT_NAME_MAX];
    return c_text(n, sizeof n, name, name_len) && s->f.SteamAPI_ISteamUserStats_SetAchievement(s->stats, n) ? 1u : 0u;
}

uint32_t sausage_steam_stat(uint64_t h, const uint8_t *name, size_t name_len, uint32_t decimal, double *out, size_t out_len) {
    SgSteam *s = steam_of(h);
    char n[SG_STAT_NAME_MAX];
    if (out_len == 0 || !c_text(n, sizeof n, name, name_len)) return 0;
    if (decimal) {
        float v = 0;
        if (!s->f.SteamAPI_ISteamUserStats_GetStatFloat(s->stats, n, &v)) return 0;
        *out = v;
    } else {
        int32_t v = 0;
        if (!s->f.SteamAPI_ISteamUserStats_GetStatInt32(s->stats, n, &v)) return 0;
        *out = v;
    }
    return 1;
}

uint32_t sausage_steam_set_stat(uint64_t h, const uint8_t *name, size_t name_len, uint32_t decimal, double value) {
    SgSteam *s = steam_of(h);
    char n[SG_STAT_NAME_MAX];
    if (!c_text(n, sizeof n, name, name_len)) return 0;
    // A NaN fails the comparisons.
    if (decimal) return value >= -3.4028234e38 && value <= 3.4028234e38 && s->f.SteamAPI_ISteamUserStats_SetStatFloat(s->stats, n, (float)value) ? 1u : 0u;
    return value >= -2147483648.0 && value <= 2147483647.0 && s->f.SteamAPI_ISteamUserStats_SetStatInt32(s->stats, n, (int32_t)value) ? 1u : 0u;
}

uint32_t sausage_steam_send_stats(uint64_t h) {
    SgSteam *s = steam_of(h);
    return s->f.SteamAPI_ISteamUserStats_StoreStats(s->stats) ? 1u : 0u;
}

/* ---- The cloud ---- */

void sausage_steam_cloud(uint64_t h, SgSteamCloud *out, size_t out_len) {
    if (out_len == 0) return;
    SgSteam *s = steam_of(h);
    pump(s);
    *out = (SgSteamCloud){
        .account = s->f.SteamAPI_ISteamUser_GetSteamID(s->user),
        .account_on = s->f.SteamAPI_ISteamRemoteStorage_IsCloudEnabledForAccount(s->cloud) ? 1u : 0u,
        .app_on = s->f.SteamAPI_ISteamRemoteStorage_IsCloudEnabledForApp(s->cloud) ? 1u : 0u,
        .changes = s->cloud_changes,
        .write = s->cloud_write,
        .write_result = s->cloud_result,
    };
    if (!s->f.SteamAPI_ISteamRemoteStorage_GetQuota(s->cloud, &out->total, &out->available)) out->total = out->available = 0;
}

uint64_t sausage_steam_cloud_files(uint64_t h, SgCloudFile *out, size_t out_len, uint8_t *names, size_t names_len) {
    SgSteam *s = steam_of(h);
    int32_t n = s->f.SteamAPI_ISteamRemoteStorage_GetFileCount(s->cloud);
    size_t used = 0, written = 0;
    for (int32_t i = 0; i < n && written < out_len; ++i) {
        int32_t size = 0;
        const char *name = s->f.SteamAPI_ISteamRemoteStorage_GetFileNameAndSize(s->cloud, i, &size);
        size_t len = name ? strlen(name) : 0;
        if (len == 0 || size < 0 || len > names_len - used) continue;
        memcpy(names + used, name, len);
        out[written++] = (SgCloudFile){ .name_at = (uint32_t)used, .name_len = (uint32_t)len, .bytes = (uint32_t)size };
        used += len;
    }
    return written;
}

static bool cloud_name(char out[SG_CLOUD_NAME_MAX], const uint8_t *name, size_t len) { return len > 0 && c_text(out, SG_CLOUD_NAME_MAX, name, len); }

int64_t sausage_steam_cloud_size(uint64_t h, const uint8_t *name, size_t name_len) {
    SgSteam *s = steam_of(h);
    char n[SG_CLOUD_NAME_MAX];
    if (!cloud_name(n, name, name_len) || !s->f.SteamAPI_ISteamRemoteStorage_FileExists(s->cloud, n)) return -1;
    return s->f.SteamAPI_ISteamRemoteStorage_GetFileSize(s->cloud, n);
}

uint64_t sausage_steam_cloud_read(uint64_t h, const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len) {
    SgSteam *s = steam_of(h);
    char n[SG_CLOUD_NAME_MAX];
    if (out_len == 0 || out_len > SG_CLOUD_FILE_MAX || !cloud_name(n, name, name_len)) return 0;
    int32_t got = s->f.SteamAPI_ISteamRemoteStorage_FileRead(s->cloud, n, out, (int32_t)out_len);
    return got > 0 ? (uint64_t)got : 0u;
}

uint32_t sausage_steam_cloud_write(uint64_t h, const uint8_t *name, size_t name_len, const uint8_t *data, size_t len) {
    SgSteam *s = steam_of(h);
    char n[SG_CLOUD_NAME_MAX];
    if (s->cloud_write == SG_CLOUD_WRITING || len == 0 || len > SG_CLOUD_FILE_MAX || !cloud_name(n, name, name_len)) return 0;
    s->cloud_bytes = malloc(len);
    if (!s->cloud_bytes) return 0;
    memcpy(s->cloud_bytes, data, len);
    s->cloud_call = s->f.SteamAPI_ISteamRemoteStorage_FileWriteAsync(s->cloud, n, s->cloud_bytes, (uint32_t)len);
    if (!s->cloud_call) {
        free(s->cloud_bytes);
        s->cloud_bytes = NULL;
        return 0;
    }
    s->cloud_write = SG_CLOUD_WRITING;
    s->cloud_result = 0;
    return 1;
}

uint32_t sausage_steam_cloud_delete(uint64_t h, const uint8_t *name, size_t name_len) {
    SgSteam *s = steam_of(h);
    char n[SG_CLOUD_NAME_MAX];
    return cloud_name(n, name, name_len) && s->f.SteamAPI_ISteamRemoteStorage_FileDelete(s->cloud, n) ? 1u : 0u;
}

/* ---- DLC and the Workshop ---- */

void sausage_steam_content(uint64_t h, SgSteamContent *out, size_t out_len, uint8_t *why, size_t why_len) {
    if (out_len == 0) return;
    SgSteam *s = steam_of(h);
    uint32_t dlc = say(why, why_len, s->apps_why);
    *out = (SgSteamContent){
        .dlc = s->apps != NULL,
        .workshop = s->ugc != NULL,
        .dlc_why_len = dlc,
        .workshop_why_len = say(why + dlc, why_len - dlc, s->ugc_why),
        .dropped = s->cn_dropped,
        .foreign = s->cn_foreign,
    };
}

uint32_t sausage_steam_content_next(uint64_t h, SgContentEvent *out, size_t out_len) {
    if (out_len == 0) return 0;
    SgSteam *s = steam_of(h);
    if (s->cn_len == 0) pump(s);
    if (s->cn_len == 0) {
        *out = (SgContentEvent){ .kind = SG_CN_NONE };
        return 0;
    }
    *out = s->content[s->cn_head];
    s->cn_head = (s->cn_head + 1) % SG_CONTENT_EVENTS_MAX;
    s->cn_len -= 1;
    return 1;
}

void sausage_steam_dlcs(uint64_t h, SgDlc *dlcs, size_t n) {
    SgSteam *s = steam_of(h);
    for (size_t i = 0; i < n; ++i) {
        SgDlc d = { .app = dlcs[i].app };
        if (s->apps && d.app) {
            d.owned = s->af.SteamAPI_ISteamApps_BIsSubscribedApp(s->apps, d.app) ? 1u : 0u;
            d.installed = s->af.SteamAPI_ISteamApps_BIsDlcInstalled(s->apps, d.app) ? 1u : 0u;
            // It answers only while it downloads.
            d.downloading = s->af.SteamAPI_ISteamApps_GetDlcDownloadProgress(s->apps, d.app, &d.done, &d.total) ? 1u : 0u;
            if (!d.downloading) d.done = d.total = 0;
            else if (d.done > d.total) d.done = d.total;
        }
        dlcs[i] = d;
    }
}

uint32_t sausage_steam_install_dlc(uint64_t h, uint32_t app) {
    SgSteam *s = steam_of(h);
    if (!s->apps || !app) return 0;
    s->af.SteamAPI_ISteamApps_InstallDLC(s->apps, app);
    return 1;
}

static bool item_stands(uint32_t state) {
    return (state & SG_ITEM_INSTALLED) && !(state & (SG_ITEM_NEEDS_UPDATE | SG_ITEM_DOWNLOADING | SG_ITEM_DOWNLOAD_PENDING));
}

uint32_t sausage_steam_items(uint64_t h, SgWorkshopItem *out, size_t out_len) {
    SgSteam *s = steam_of(h);
    if (!s->ugc) return 0;
    uint32_t all = s->uf.SteamAPI_ISteamUGC_GetNumSubscribedItems(s->ugc, false);
    uint32_t want = all < SG_SUBSCRIBED_MAX ? all : SG_SUBSCRIBED_MAX;
    if (want > out_len) want = (uint32_t)out_len;
    uint64_t *ids = want ? calloc(want, sizeof *ids) : NULL;
    if (!ids) return all;
    uint32_t got = s->uf.SteamAPI_ISteamUGC_GetSubscribedItems(s->ugc, ids, want, false);
    if (got > want) got = want;
    char folder[SG_PATH_MAX];
    for (uint32_t i = 0; i < got; ++i) {
        SgWorkshopItem it = { .id = ids[i], .state = s->uf.SteamAPI_ISteamUGC_GetItemState(s->ugc, ids[i]) };
        if ((it.state & SG_ITEM_INSTALLED) && !s->uf.SteamAPI_ISteamUGC_GetItemInstallInfo(s->ugc, ids[i], &it.bytes, folder, sizeof folder, &it.stamp)) it.bytes = 0, it.stamp = 0;
        if ((it.state & (SG_ITEM_NEEDS_UPDATE | SG_ITEM_DOWNLOADING)) && !s->uf.SteamAPI_ISteamUGC_GetItemDownloadInfo(s->ugc, ids[i], &it.done, &it.total)) it.done = it.total = 0;
        out[i] = it;
    }
    free(ids);
    // The list grew shorter between the two calls.
    return got < want ? got : all;
}

uint64_t sausage_steam_item_folder(uint64_t h, uint64_t item, uint8_t *out, size_t out_len) {
    SgSteam *s = steam_of(h);
    if (!s->ugc || !item_stands(s->uf.SteamAPI_ISteamUGC_GetItemState(s->ugc, item))) return 0;
    char folder[SG_PATH_MAX + 1];
    memset(folder, 0, sizeof folder);
    uint64_t bytes = 0;
    uint32_t stamp = 0;
    if (!s->uf.SteamAPI_ISteamUGC_GetItemInstallInfo(s->ugc, item, &bytes, folder, SG_PATH_MAX, &stamp)) return 0;
    return copy_out(folder, out, out_len);
}

uint32_t sausage_steam_download_item(uint64_t h, uint64_t item) {
    SgSteam *s = steam_of(h);
    return s->ugc && item && s->uf.SteamAPI_ISteamUGC_DownloadItem(s->ugc, item, false) ? 1u : 0u;
}

/* ---- The relay ---- */

/* Room in the queue of what the game polls. Each peer whose Connected was queued is owed a place for its Disconnected,
   so that a full queue never loses one; a message is read from Steam only when it and what it can release fit. */
static uint32_t owed(const SgRelay *r) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < r->n_conns; ++i) n += r->conns[i].told;
    return n;
}

static bool item_room(const SgRelay *r, uint32_t n) { return r->items_len + n + owed(r) <= SG_ITEMS_MAX; }

/* Queues an item; the caller has made sure of its room. Returns false only when a message's copy could not be made. */
static bool item_push(SgRelay *r, uint32_t kind, uint32_t peer_id, uint64_t account, uint32_t channel, const uint8_t *data, uint32_t length) {
    if (r->items_len == SG_ITEMS_MAX) return false; // cannot happen while callers check item_room
    uint8_t *copy = NULL;
    if (length) {
        copy = malloc(length);
        if (!copy) return false;
        memcpy(copy, data, length);
    }
    r->items[(r->items_head + r->items_len) % SG_ITEMS_MAX] = (SgItem){ kind, peer_id, channel, length, account, copy };
    r->items_len += 1;
    r->bytes_queued += length;
    return true;
}

/* Tells the game a peer went, if it was told the peer came. Always has room: see owed(). */
static void tell_gone(SgRelay *r, SgConn *c) {
    if (!c->told) return;
    c->told = false;
    item_push(r, 2, c->peer_id, c->account, 0, NULL, 0);
}

static void conn_free(SgConn *c) {
    for (uint32_t i = 0; i < c->n_held; ++i) free(c->held[i].data);
    free(c->tx_reliable);
    memset(c, 0, sizeof *c);
}

static SgConn *conn_new(SgRelay *r, SgHSteamNetConnection conn, uint64_t account, uint32_t state) {
    for (uint32_t i = 0; i < r->n_conns; ++i) {
        SgConn *c = &r->conns[i];
        if (c->state != SG_SLOT_FREE) continue;
        uint32_t *counters = calloc((size_t)r->channels * 4u, sizeof(uint32_t));
        if (!counters) return NULL;
        memset(c, 0, sizeof *c);
        c->state = state;
        c->conn = conn;
        c->account = account;
        c->tx_reliable = counters;
        c->tx_unreliable = counters + r->channels;
        c->rx_reliable = counters + 2u * r->channels;
        c->rx_unreliable = counters + 3u * r->channels;
        return c;
    }
    return NULL;
}

static SgConn *conn_of(SgRelay *r, SgHSteamNetConnection conn) {
    for (uint32_t i = 0; i < r->n_conns; ++i)
        if (r->conns[i].state != SG_SLOT_FREE && r->conns[i].conn == conn) return &r->conns[i];
    return NULL;
}

static SgConn *conn_of_account(SgRelay *r, uint64_t account) {
    for (uint32_t i = 0; i < r->n_conns; ++i)
        if (r->conns[i].state != SG_SLOT_FREE && r->conns[i].account == account) return &r->conns[i];
    return NULL;
}

/* Peers as the game counts them: connected, or gone but with messages still to hand over. */
static uint32_t connected_count(const SgRelay *r) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < r->n_conns; ++i) n += r->conns[i].state == SG_SLOT_CONNECTED || r->conns[i].state == SG_SLOT_CLOSING;
    return n;
}

/* Those who hold or are about to hold a peer's place. */
static uint32_t taken_count(const SgRelay *r) {
    uint32_t n = connected_count(r);
    for (uint32_t i = 0; i < r->n_conns; ++i) n += r->conns[i].state == SG_SLOT_ACCEPTED;
    return n;
}

static bool is_refused(const SgRelay *r, uint64_t account) {
    for (uint32_t i = 0; i < r->n_refused; ++i)
        if (r->refused[i] == account) return true;
    return false;
}

static bool is_member(SgSteam *s, uint64_t lobby, uint64_t account) {
    int32_t n = s->f.SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(s->mm, lobby);
    for (int32_t i = 0; i < n; ++i)
        if (s->f.SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(s->mm, lobby, i) == account) return true;
    return false;
}

static void close_conn(SgSteam *s, SgHSteamNetConnection conn, int32_t reason, const char *why, bool linger) {
    s->f.SteamAPI_ISteamNetworkingSockets_CloseConnection(s->sockets, conn, reason, why, linger);
}

/* Ends a slot at once: the game hears Disconnected if it heard Connected, and messages still in Steam are dropped. */
static void conn_end(SgSteam *s, SgConn *c, int32_t reason, const char *why, bool linger) {
    SgRelay *r = &s->relay;
    tell_gone(r, c);
    close_conn(s, c->conn, reason, why, linger);
    conn_free(c);
}

/* A connection refused before the game heard of it. */
static void conn_refuse(SgSteam *s, SgConn *c, const char *why) {
    conn_end(s, c, SG_END_APP_MIN + 1, why, false);
    s->relay.stats.refused += 1;
}

static void relay_status_changed(SgSteam *s, const SgConnectionStatusChanged *cb) {
    SgRelay *r = &s->relay;
    int32_t state = cb->info.state;
    SgConn *c = r->open ? conn_of(r, cb->conn) : NULL;
    switch (state) {
        case SG_CONN_CONNECTING: {
            if (c || !r->open || !r->listen || cb->info.listen_socket != r->listen) {
                if (!c) close_conn(s, cb->conn, SG_END_APP_MIN + 1, "not listening", false);
                break;
            }
            uint64_t account = cb->info.remote.type == SG_IDENTITY_STEAMID ? cb->info.remote.value.steam_id : 0;
            if (!account || is_refused(r, account)) {
                close_conn(s, cb->conn, SG_END_APP_MIN + 1, "refused", false);
                r->stats.refused += 1;
                break;
            }
            // One place per account. Steam vouches for the account, so a second connection is the same player, whose game
            // may have crashed: the new one replaces the old, whose peer the game hears go first.
            SgConn *same = conn_of_account(r, account);
            if (same) conn_end(s, same, SG_END_APP_MIN + 2, "replaced by a new connection", false);
            SgConn *waiting = conn_new(r, cb->conn, account, SG_SLOT_WAITING);
            if (!waiting && r->lobby && is_member(s, r->lobby, account)) {
                // No place to wait in: one who waits without being a member gives way to one who is.
                SgConn *gives = NULL;
                for (uint32_t i = 0; i < r->n_conns; ++i) {
                    SgConn *w = &r->conns[i];
                    if (w->state == SG_SLOT_WAITING && !is_member(s, r->lobby, w->account) && (!gives || w->deadline_ms < gives->deadline_ms)) gives = w;
                }
                if (gives) {
                    conn_refuse(s, gives, "not a member of the lobby");
                    waiting = conn_new(r, cb->conn, account, SG_SLOT_WAITING);
                }
            }
            if (!waiting) {
                close_conn(s, cb->conn, SG_END_APP_MIN + 1, "no room", false);
                r->stats.refused += 1;
                break;
            }
            // The lobby's roster may reach this machine after the connection does.
            waiting->deadline_ms = now_ms() + r->member_wait_ms;
            break;
        }
        case SG_CONN_CONNECTED:
            if (c && (c->state == SG_SLOT_ACCEPTED || c->state == SG_SLOT_DIALING)) {
                if (!item_room(r, 2)) {
                    // The game has not polled for so long that it could not be told this one goes too.
                    if (c->state == SG_SLOT_DIALING) item_push(r, 2, 0, 0, 0, NULL, 0); // a guest's queue holds only this
                    conn_refuse(s, c, "no room");
                    break;
                }
                c->state = SG_SLOT_CONNECTED;
                c->peer_id = r->listen ? r->next_id++ : 1u;
                c->told = true;
                item_push(r, 1, c->peer_id, c->account, 0, NULL, 0);
            }
            break;
        case SG_CONN_CLOSED_BY_PEER:
        case SG_CONN_PROBLEM_DETECTED_LOCALLY:
            if (c && c->state == SG_SLOT_CONNECTED) {
                // What arrived before it went is still to be read: relay_service hands it over, then Disconnected. Steam
                // keeps a closed connection's messages until CloseConnection ([G] steamnetworkingtypes.h,
                // k_ESteamNetworkingConnectionState_ClosedByPeer).
                c->state = SG_SLOT_CLOSING;
                break;
            }
            if (c && c->state == SG_SLOT_CLOSING) break;
            if (c) {
                if (c->state == SG_SLOT_DIALING) item_push(r, 2, 0, 0, 0, NULL, 0); // nobody answered
                conn_free(c);
            }
            close_conn(s, cb->conn, 0, NULL, false);
            break;
        default: break;
    }
}

/* Queues a message for the game. False when it was lost here, for want of memory. */
static bool deliver(SgRelay *r, SgConn *c, uint32_t channel, uint32_t seq, const uint8_t *data, uint32_t length) {
    if (seq) c->rx_unreliable[channel] = seq;
    if (!item_push(r, 3, c->peer_id, c->account, channel, data, length)) {
        r->stats.dropped += 1;
        return false;
    }
    r->stats.packets_received += 1;
    r->stats.bytes_received += length;
    return true;
}

/* Hands over held unreliable messages whose reliable one has now come, in the order they were sent. */
static void release_held(SgRelay *r, SgConn *c, uint32_t channel) {
    for (;;) {
        int best = -1;
        for (uint32_t i = 0; i < c->n_held; ++i) {
            SgHeld *h = &c->held[i];
            if (h->channel != channel) continue;
            if (h->after < c->rx_reliable[channel] || h->seq <= c->rx_unreliable[channel]) {
                c->bytes_held -= h->length;
                free(h->data);
                c->held[i--] = c->held[--c->n_held];
                r->stats.late += 1;
                continue;
            }
            if (h->after == c->rx_reliable[channel] && (best < 0 || h->seq < c->held[best].seq)) best = (int)i;
        }
        if (best < 0) return;
        SgHeld h = c->held[best];
        c->held[best] = c->held[--c->n_held];
        c->bytes_held -= h.length;
        deliver(r, c, channel, h.seq, h.data, h.length);
        free(h.data);
    }
}

static uint32_t read_u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void write_u32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* One message from a peer. Its header comes from another machine and is checked before anything is read. Returns false
   when a reliable message was lost here: the connection must end rather than go on with a hole. */
static bool receive(SgRelay *r, SgConn *c, const SgNetworkingMessage *m) {
    const uint8_t *d = (const uint8_t *)m->data;
    uint32_t size = m->size > 0 ? (uint32_t)m->size : 0u;
    bool steam_reliable = (m->flags & SG_SEND_RELIABLE) != 0;
    if (size < SG_HEADER_SHORT || !d || d[0] >= r->channels || d[1] > SG_RELAY_UNORDERED || (d[1] == SG_RELAY_RELIABLE) != steam_reliable) {
        r->stats.malformed += 1;
        return true;
    }
    uint32_t channel = d[0];
    if (d[1] == SG_RELAY_UNORDERED) {
        deliver(r, c, channel, 0, d + SG_HEADER_SHORT, size - SG_HEADER_SHORT);
        return true;
    }
    if (d[1] == SG_RELAY_RELIABLE) {
        if (!deliver(r, c, channel, 0, d + SG_HEADER_SHORT, size - SG_HEADER_SHORT)) return false;
        c->rx_reliable[channel] += 1;
        release_held(r, c, channel);
        return true;
    }
    if (size < SG_HEADER_UNRELIABLE) {
        r->stats.malformed += 1;
        return true;
    }
    uint32_t after = read_u32(d + 2), seq = read_u32(d + 6);
    if (seq == 0 || seq <= c->rx_unreliable[channel] || after < c->rx_reliable[channel]) {
        r->stats.late += 1;
        return true;
    }
    if (after == c->rx_reliable[channel]) {
        deliver(r, c, channel, seq, d + SG_HEADER_UNRELIABLE, size - SG_HEADER_UNRELIABLE);
        return true;
    }
    // Its reliable one has not come yet: hold it a while, as ENet does, if there is room.
    uint32_t length = size - SG_HEADER_UNRELIABLE;
    uint8_t *copy = c->n_held < SG_HELD_MAX && c->bytes_held + length <= SG_HELD_BYTES_MAX ? malloc(length + 1u) : NULL;
    if (!copy) {
        r->stats.dropped += 1;
        return true;
    }
    memcpy(copy, d + SG_HEADER_UNRELIABLE, length);
    c->held[c->n_held++] = (SgHeld){ channel, after, seq, length, copy };
    c->bytes_held += length;
    return true;
}

/* Reads a batch of what waits on one connection. False when there is no room for one. */
static bool drain(SgSteam *s, SgConn *c) {
    SgRelay *r = &s->relay;
    SgNetworkingMessage *msgs[SG_BATCH];
    // A batch, and as many held messages as it can release.
    if (!item_room(r, SG_BATCH + SG_HELD_MAX + 1u) || r->bytes_queued >= SG_BYTES_MAX) return false;
    int32_t n = s->f.SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnConnection(s->sockets, c->conn, msgs, SG_BATCH);
    bool whole = true;
    for (int32_t k = 0; k < n; ++k) {
        if (whole) whole = receive(r, c, msgs[k]);
        s->f.SteamAPI_SteamNetworkingMessage_t_Release(msgs[k]);
    }
    c->empty = n < SG_BATCH;
    // A reliable message is lost: what follows would have a hole in it.
    if (!whole) conn_end(s, c, SG_END_APP_MIN + 3, "a message was lost", false);
    // Gone, and all it sent handed over: now the game hears it went.
    else if (c->empty && c->state == SG_SLOT_CLOSING) conn_end(s, c, 0, NULL, false);
    return true;
}

/* Everybody in turn, a batch each, so that one who sends without end leaves the others their share of the room. Who had no
   turn when it was full is the first in the next round. */
static void drain_all(SgSteam *s) {
    SgRelay *r = &s->relay;
    for (uint32_t i = 0; i < r->n_conns; ++i) r->conns[i].empty = false;
    for (bool more = true; more;) {
        more = false;
        for (uint32_t k = 0; k < r->n_conns; ++k) {
            uint32_t at = (r->next_conn + k) % r->n_conns;
            SgConn *c = &r->conns[at];
            if ((c->state != SG_SLOT_CONNECTED && c->state != SG_SLOT_CLOSING) || c->empty) continue;
            if (!drain(s, c)) {
                r->next_conn = at;
                return;
            }
            more = true;
        }
    }
}

static void relay_service(SgSteam *s) {
    SgRelay *r = &s->relay;
    if (!r->open) return;
    uint64_t now = now_ms();
    for (uint32_t i = 0; i < r->n_conns; ++i) {
        SgConn *c = &r->conns[i];
        if (c->state != SG_SLOT_WAITING) continue;
        if (is_refused(r, c->account)) {
            conn_refuse(s, c, "refused");
        } else if (!r->lobby || is_member(s, r->lobby, c->account)) {
            // Counted now, not when it began to wait: all who waited may be let in at once.
            if (taken_count(r) >= r->max_peers) {
                conn_refuse(s, c, "full");
            } else if (s->f.SteamAPI_ISteamNetworkingSockets_AcceptConnection(s->sockets, c->conn) == SG_RESULT_OK) {
                c->state = SG_SLOT_ACCEPTED;
            } else {
                close_conn(s, c->conn, 0, NULL, false);
                conn_free(c);
            }
        } else if (now >= c->deadline_ms) {
            conn_refuse(s, c, "not a member of the lobby");
        }
    }
    drain_all(s);
}

static void relay_close(SgSteam *s) {
    SgRelay *r = &s->relay;
    if (!r->open) return;
    for (uint32_t i = 0; i < r->n_conns; ++i) {
        SgConn *c = &r->conns[i];
        if (c->state == SG_SLOT_FREE) continue;
        // Linger, so that what was sent reliably still goes.
        close_conn(s, c->conn, SG_END_APP_MIN, "closed", c->state == SG_SLOT_CONNECTED);
        conn_free(c);
    }
    if (r->listen) s->f.SteamAPI_ISteamNetworkingSockets_CloseListenSocket(s->sockets, r->listen);
    for (uint32_t i = 0; i < r->items_len; ++i) free(r->items[(r->items_head + i) % SG_ITEMS_MAX].data);
    free(r->items);
    free(r->held_item.data);
    free(r->conns);
    free(r->refused);
    memset(r, 0, sizeof *r);
}

static uint32_t relay_open(SgSteam *s, uint32_t channels, uint32_t slots) {
    relay_close(s);
    SgRelay *r = &s->relay;
    r->conns = calloc(slots, sizeof *r->conns);
    // All of it at once, so that telling the game a peer came or went never needs memory.
    r->items = calloc(SG_ITEMS_MAX, sizeof *r->items);
    if (!r->conns || !r->items) {
        free(r->conns);
        free(r->items);
        memset(r, 0, sizeof *r);
        return 1;
    }
    r->n_conns = slots;
    r->channels = channels;
    r->next_id = 1;
    r->open = 1;
    r->stats.channels = channels;
    return 0;
}

uint32_t sausage_steam_listen(uint64_t h, int32_t port, uint32_t channels, uint32_t max_peers, uint64_t lobby, uint32_t member_wait_ms) {
    SgSteam *s = steam_of(h);
    if (channels == 0 || channels > SG_CHANNELS_MAX || max_peers == 0 || max_peers > SG_LOBBY_MEMBERS_MAX || port < 0) return 1;
    // Room for those still waiting to be let in, beside those connected.
    if (relay_open(s, channels, max_peers * 2u)) return 1;
    SgRelay *r = &s->relay;
    r->listen = s->f.SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P(s->sockets, port, 0, NULL);
    if (!r->listen) {
        relay_close(s);
        return 2;
    }
    r->max_peers = max_peers;
    r->lobby = lobby;
    r->member_wait_ms = member_wait_ms;
    r->stats.listening = 1;
    r->stats.max_peers = max_peers;
    return 0;
}

uint32_t sausage_steam_dial(uint64_t h, uint64_t host, int32_t port, uint32_t channels) {
    SgSteam *s = steam_of(h);
    if (channels == 0 || channels > SG_CHANNELS_MAX || !host || port < 0) return 1;
    if (relay_open(s, channels, 1)) return 1;
    SgRelay *r = &s->relay;
    SgNetworkingIdentity id;
    memset(&id, 0, sizeof id);
    id.type = SG_IDENTITY_STEAMID;
    id.size = (int32_t)sizeof(uint64_t);
    id.value.steam_id = host;
    SgHSteamNetConnection conn = s->f.SteamAPI_ISteamNetworkingSockets_ConnectP2P(s->sockets, &id, port, 0, NULL);
    if (!conn || !conn_new(r, conn, host, SG_SLOT_DIALING)) {
        if (conn) close_conn(s, conn, 0, NULL, false);
        relay_close(s);
        return 2;
    }
    r->max_peers = 1;
    r->stats.max_peers = 1;
    return 0;
}

void sausage_steam_hang_up(uint64_t h) { relay_close(steam_of(h)); }

static void forget_handed(SgRelay *r) {
    r->bytes_queued -= r->held_item.length;
    free(r->held_item.data);
    r->held_item = (SgItem){ 0 };
}

void sausage_steam_relay_poll(uint64_t h, SgRelayPoll *out, size_t out_len) {
    if (out_len == 0) return;
    *out = (SgRelayPoll){ 0 };
    SgSteam *s = steam_of(h);
    SgRelay *r = &s->relay;
    if (!r->open) return;
    forget_handed(r);
    if (r->items_len == 0) pump(s);
    if (!r->open || r->items_len == 0) return;
    r->held_item = r->items[r->items_head];
    r->items[r->items_head] = (SgItem){ 0 };
    r->items_head = (r->items_head + 1) % SG_ITEMS_MAX;
    r->items_len -= 1;
    *out = (SgRelayPoll){ r->held_item.kind, r->held_item.peer_id, r->held_item.channel, r->held_item.length };
}

uint64_t sausage_steam_relay_take(uint64_t h, uint8_t *out, size_t out_len) {
    const SgItem *held = &steam_of(h)->relay.held_item;
    size_t n = held->length < out_len ? held->length : out_len;
    if (n) memcpy(out, held->data, n);
    return n;
}

static bool send_one(SgSteam *s, SgConn *c, uint32_t channel, const uint8_t *data, size_t len, uint32_t how) {
    bool reliable = how == SG_RELAY_RELIABLE, numbered = how == SG_RELAY_UNRELIABLE;
    size_t header = numbered ? SG_HEADER_UNRELIABLE : SG_HEADER_SHORT;
    if (how == SG_RELAY_UNORDERED && len > SG_RELAY_UNORDERED_MAX) return false;
    if (len > SG_MAX_MESSAGE_SEND - header) return false;
    uint8_t small[1400];
    uint8_t *frame = len + header <= sizeof small ? small : malloc(len + header);
    if (!frame) return false;
    frame[0] = (uint8_t)channel;
    frame[1] = (uint8_t)how;
    if (numbered) {
        write_u32(frame + 2, c->tx_reliable[channel]);
        write_u32(frame + 6, c->tx_unreliable[channel] + 1u);
    }
    if (len) memcpy(frame + header, data, len);
    int32_t flags = (reliable ? SG_SEND_RELIABLE : SG_SEND_UNRELIABLE) | SG_SEND_NO_NAGLE;
    int32_t result = s->f.SteamAPI_ISteamNetworkingSockets_SendMessageToConnection(s->sockets, c->conn, frame, (uint32_t)(len + header), flags, NULL);
    if (frame != small) free(frame);
    if (result != SG_RESULT_OK) return false;
    if (reliable) c->tx_reliable[channel] += 1;
    if (numbered) c->tx_unreliable[channel] += 1;
    s->relay.stats.packets_sent += 1;
    s->relay.stats.bytes_sent += len;
    return true;
}

void sausage_steam_relay_send(uint64_t h, uint32_t peer_id, uint32_t channel, const uint8_t *data, size_t len, uint32_t how) {
    SgSteam *s = steam_of(h);
    SgRelay *r = &s->relay;
    if (!r->open) return;
    if (channel >= r->channels || how > SG_RELAY_UNORDERED) {
        r->stats.failed_sends += 1;
        return;
    }
    bool found = false;
    for (uint32_t i = 0; i < r->n_conns; ++i) {
        SgConn *c = &r->conns[i];
        if (c->state != SG_SLOT_CONNECTED || (peer_id && c->peer_id != peer_id)) continue;
        found = true;
        if (!send_one(s, c, channel, data, len, how)) r->stats.failed_sends += 1;
    }
    if (!found) r->stats.failed_sends += 1;
}

/* Takes a peer's messages out of the queue: the game wants no more of them. */
static void forget_messages(SgRelay *r, uint32_t peer_id) {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < r->items_len; ++i) {
        SgItem *it = &r->items[(r->items_head + i) % SG_ITEMS_MAX];
        if (it->kind == 3 && it->peer_id == peer_id) {
            r->bytes_queued -= it->length;
            free(it->data);
            continue;
        }
        r->items[(r->items_head + kept++) % SG_ITEMS_MAX] = *it;
    }
    r->items_len = kept;
}

void sausage_steam_relay_drop(uint64_t h, uint32_t peer_id) {
    SgSteam *s = steam_of(h);
    SgRelay *r = &s->relay;
    if (!r->open || !peer_id) return;
    for (uint32_t i = 0; i < r->n_conns; ++i) {
        SgConn *c = &r->conns[i];
        if ((c->state != SG_SLOT_CONNECTED && c->state != SG_SLOT_CLOSING) || c->peer_id != peer_id) continue;
        forget_messages(r, peer_id);
        // Linger, so that what was sent reliably still goes: perhaps the reason.
        conn_end(s, c, SG_END_APP_MIN, "dropped", true);
        return;
    }
}

void sausage_steam_relay_stats(uint64_t h, SgRelayStats *out, size_t out_len) {
    if (out_len == 0) return;
    SgRelay *r = &steam_of(h)->relay;
    *out = r->stats;
    out->peers = r->open ? connected_count(r) : 0u;
    out->queued = r->open ? r->items_len : 0u;
    out->queued_bytes = r->open ? r->bytes_queued - r->held_item.length : 0u;
    for (uint32_t i = 0; r->open && i < r->n_conns; ++i) out->queued_bytes += r->conns[i].bytes_held;
}

uint32_t sausage_steam_relay_peers(uint64_t h, SgRelayPeer *out, size_t out_len) {
    SgSteam *s = steam_of(h);
    SgRelay *r = &s->relay;
    uint32_t n = 0;
    for (uint32_t i = 0; r->open && i < r->n_conns && n < out_len; ++i) {
        SgConn *c = &r->conns[i];
        if (c->state != SG_SLOT_CONNECTED && c->state != SG_SLOT_CLOSING) continue;
        SgRealTimeStatus st;
        memset(&st, 0, sizeof st);
        bool known = s->f.SteamAPI_ISteamNetworkingSockets_GetConnectionRealTimeStatus(s->sockets, c->conn, &st, 0, NULL) == SG_RESULT_OK;
        float quality = known && st.quality_local >= 0.0f && st.quality_local <= 1.0f ? st.quality_local : 0.0f;
        out[n++] = (SgRelayPeer){
            c->peer_id, known && st.ping_ms > 0 ? (uint32_t)st.ping_ms : 0u, c->account, quality,
            known && st.pending_reliable > 0 ? (uint32_t)st.pending_reliable : 0u,
        };
    }
    return n;
}

uint32_t sausage_steam_kick(uint64_t h, uint64_t account) {
    SgSteam *s = steam_of(h);
    SgRelay *r = &s->relay;
    if (!r->open || !account) return 0;
    if (!is_refused(r, account)) {
        if (r->n_refused == r->cap_refused) {
            uint32_t cap = r->cap_refused ? r->cap_refused * 2u : 64u;
            uint64_t *grown = realloc(r->refused, (size_t)cap * sizeof *grown);
            if (grown) {
                r->refused = grown;
                r->cap_refused = cap;
            }
        }
        // Without memory for it the account is closed but not refused, and sausage_steam_refused says so.
        if (r->n_refused < r->cap_refused) r->refused[r->n_refused++] = account;
    }
    uint32_t closed = 0;
    for (uint32_t i = 0; i < r->n_conns; ++i) {
        SgConn *c = &r->conns[i];
        if (c->state == SG_SLOT_FREE || c->account != account) continue;
        closed += c->told;
        conn_end(s, c, SG_END_APP_MIN + 1, "kicked", true);
    }
    return closed;
}

uint32_t sausage_steam_refused(uint64_t h, uint64_t account) { return is_refused(&steam_of(h)->relay, account) ? 1u : 0u; }

/* Whose a peer is, also after its connection ended, while its Connected, messages or Disconnected still wait for the game
   or are the one it was handed last. */
uint64_t sausage_steam_account_of(uint64_t h, uint32_t peer_id) {
    SgRelay *r = &steam_of(h)->relay;
    if (!r->open || !peer_id) return 0;
    for (uint32_t i = 0; i < r->n_conns; ++i)
        if ((r->conns[i].state == SG_SLOT_CONNECTED || r->conns[i].state == SG_SLOT_CLOSING) && r->conns[i].peer_id == peer_id) return r->conns[i].account;
    if (r->held_item.kind && r->held_item.peer_id == peer_id) return r->held_item.account;
    for (uint32_t i = 0; i < r->items_len; ++i) {
        const SgItem *it = &r->items[(r->items_head + i) % SG_ITEMS_MAX];
        if (it->peer_id == peer_id) return it->account;
    }
    return 0;
}

void sausage_steam_close(uint64_t h) {
    SgSteam *s = steam_of(h);
    if (!s) return;
    relay_close(s);
    for (uint32_t i = 0; i < s->ev_len; ++i) event_free(&s->events[(s->ev_head + i) % SG_EVENTS_MAX]);
    s->f.SteamAPI_Shutdown();
    for (int i = 0; i < SG_SESSIONS_MAX; ++i)
        if (g_open_libs[i] == s->lib) g_open_libs[i] = NULL;
    // The bytes of a write that has not ended (cloud_bytes) stay: Steam's threads may still read them, and the program ends.
    free(s);
}

void sausage_steam_ask_join(uint64_t h, uint64_t lobby) {
    if (!lobby) return;
    SgEventItem *e = event_push(steam_of(h), SG_EV_JOIN_LOBBY);
    e->ev.ok = 1;
    e->ev.lobby = lobby;
}
