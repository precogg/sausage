/*
 * A stand-in for libsteam_api, for packages/steam's tests only (ADR 0068). It exports the flat symbols the shim loads,
 * with the shapes in ../csrc/steam_flat.h, and plays lobbies and the relay inside one process. It talks to no Steam
 * client and no network, and holds nothing of Valve's.
 *
 * A test builds it once and copies it into a folder per player: <world>/<player>/libsteam_api.so, beside a
 * fake_steam.cfg of `key=value` lines:
 *   account=76561198000000001   the player's Steam ID
 *   name=Ann                    their persona name; name_hex=... gives raw bytes instead
 *   init=ok|no_client|version|failed
 *   logged_on=1  overlay=1  app=480
 *   hardware=1  big_picture=1   where Steam runs: 1 is a Steam Deck; none and no without them
 *   connect_hex=...             at start, every other player is told this player's connect string was clicked
 *   lobby_data=key=hex          raw data put in each lobby this player makes
 *   mangle_every=2  lose_reliable=1   what only a changed game does: every second message is cut short, no reliable one arrives
 *   language=french             what the player chose for the game; none without it
 *   awards=a,b                  achievements published for the app; stats=wins:int,distance:float the same for stats
 *   stats_late=N                the client knows none of them before its Nth RunFrame
 *   store=ok|fail|refuse|silent|declined   how StoreStats ends; refuse puts the stats back to what the server has
 *   quota=1000                  bytes in the cloud for the account; cloud_account=0 and cloud_app=0 are the player's switches
 *   cloud_late=N                a write to the cloud ends N RunFrames later; cloud_fail=1 lets each fail
 *   cloud_short=1               a read from the cloud gives half of the file; cloud_short=2 gives nothing
 * What an account has unlocked, counted and put in the cloud stays in the world when its player closes. A second player with
 * the same account is another computer of theirs: what one writes to the cloud, the other is told of as a change from outside.
 * Each unlock, set and store adds a line to <player>/stats.txt.
 * Setting rich presence `fake_overlay` to 1 or 0 opens and closes this player's overlay, and `fake_keyboard` to anything has
 * them send the floating keyboard away. Each call about that keyboard adds a line to <player>/keyboard.txt: `show x,y,w,h` or
 * `dismiss`.
 * DLC and the Workshop are in <player>/content.cfg, which is read again in each RunFrame: when it changed, all of it counts anew.
 *   dlc=APP|owned|installed|frames|bytes|from|to   owned and installed are 0 or 1. InstallDLC downloads `bytes` in as many
 *                               RunFrames, puts the file `from` at `to` and says so. 0 frames: it stands still. -1: nothing begins
 *   item=ID|state|stamp|folder|frames|result|next  state is EItemState in decimal. DownloadItem ends after as many RunFrames with
 *                               this EResult, and with 1 the item is installed in the folder `next`, a second newer. -1: it is
 *                               refused, as offline
 *   many=N|ID                   N more subscribed items from this id on, not installed
 *   say=dlc|APP  say=item|APP|ID  say=result|APP|ID|RESULT  say=list|APP   callbacks as from Steam, whatever is true
 *   flood=N                     N results of N items
 * What the game asked for is in <player>/content.txt: `install APP`, `download ID`.
 * Copies in one <world> folder find each other through <world>/fake_world, which holds the address of their shared
 * state: they are one library loaded several times into the same process, which the file names too.
 *
 * What it does in Steam's place: a lobby join or a sign-in has an answer at once, messages arrive at once and in
 * order, and an overlay invite or a connect string in rich presence is taken as clicked by every other player.
 */
#if !defined(_WIN32)
#define _GNU_SOURCE
#endif
#include "steam_flat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define FK_API __declspec(dllexport)
#else
#include <dlfcn.h>
#include <unistd.h>
#define FK_API __attribute__((visibility("default")))
#endif

#define FK_USERS 8
#define FK_LOBBIES 32
#define FK_CONNS 64
#define FK_KEYS 64
#define FK_MEMBERS 32
#define FK_FOUND 256

typedef struct FkKv {
    uint64_t member; // 0 for the lobby's own data
    char key[SG_LOBBY_KEY_MAX + 1];
    char *value;
} FkKv;

typedef struct FkLobby {
    uint64_t id, owner;
    int32_t type, max;
    bool joinable;
    uint64_t members[FK_MEMBERS];
    int32_t n;
    FkKv kv[FK_KEYS];
} FkLobby;

typedef struct FkCallback {
    struct FkCallback *next;
    int32_t id, size;
    uint8_t data[];
} FkCallback;

typedef struct FkResult {
    struct FkResult *next;
    SgSteamAPICall call;
    int32_t id, size;
    uint8_t data[];
} FkResult;

typedef struct FkMsg {
    struct FkMsg *next;
    int32_t flags;
    uint32_t size;
    uint8_t data[];
} FkMsg;

#define FK_STATS 16
#define FK_FILES 32
#define FK_NAME 128

typedef struct FkStat {
    char name[FK_NAME];
    bool award, decimal;
    double value; // 1 for an unlocked achievement
} FkStat;

typedef struct FkFile {
    char name[SG_CLOUD_NAME_MAX];
    uint8_t *data;
    uint32_t size;
} FkFile;

/* What Steam's servers have of an account. */
typedef struct FkAccount {
    uint64_t account;
    FkStat stats[FK_STATS];
    int32_t n_stats;
    FkFile files[FK_FILES];
} FkAccount;

#define FK_DLCS 16
#define FK_ITEMS 512
#define FK_PATH 1024

typedef struct FkDlc {
    uint32_t app;
    bool owned, installed, asked;
    int32_t frames, left; // of a download; `left` counts down
    uint64_t bytes;
    char from[FK_PATH], to[FK_PATH];
} FkDlc;

typedef struct FkItem {
    uint64_t id;
    uint32_t state, stamp;
    int32_t frames, left, result;
    bool asked;
    char folder[FK_PATH], next[FK_PATH];
} FkItem;

/* What this copy says of DLC and the Workshop. Each player has a copy of the library, so it need not be in the world. */
static struct {
    char *text; // content.cfg as it was read last
    size_t len;
    FkDlc dlcs[FK_DLCS];
    int32_t n_dlcs;
    FkItem items[FK_ITEMS];
    int32_t n_items;
} C;

typedef struct FkUser {
    bool alive;
    uint64_t account;
    char name[SG_PERSONA_NAME_MAX + 1];
    uint32_t app;
    bool logged_on, overlay;
    int32_t listen_port; // -1 for none
    SgHSteamListenSocket listen;
    FkCallback *callbacks, *callbacks_tail;
    bool handed; // the head of `callbacks` was handed out and is freed by FreeLastCallback
    FkResult *results;
    char presence_key[32][SG_PRESENCE_KEY_MAX + 1];
    char presence_value[32][SG_PRESENCE_VALUE_MAX + 1];
    int32_t n_presence;
    uint64_t found[FK_FOUND];
    int32_t n_found;
    // The filters of the next lobby request.
    struct { char key[SG_LOBBY_KEY_MAX + 1]; char value[SG_LOBBY_VALUE_MAX + 1]; int32_t number, cmp; bool numeric; } filters[16];
    int32_t n_filters, slots, max_results;
    uint32_t mangle_every, sent; // every mangle_every-th message this player sends arrives cut to one byte
    uint32_t lose_reliable;      // no reliable message of this player arrives, though it hears that it was sent
    bool shuffle;               // each unreliable message this player sends arrives twice, and ahead of the one before
    uint32_t relay_inits;
    int32_t hardware;
    bool big_picture;
    FkAccount *server;
    FkStat stats[FK_STATS]; // the client's own copy
    int32_t n_stats;
    uint32_t frames, stats_late, cloud_late;
    char store[16];
    uint64_t quota;
    bool cloud_account, cloud_app, cloud_fail;
    uint32_t cloud_short;
    // The write under way: its bytes are read when it ends, as from memory that Steam did not copy.
    SgSteamAPICall write_call;
    uint32_t write_at;
    char write_name[SG_CLOUD_NAME_MAX];
    const void *write_data;
    uint32_t write_size;
} FkUser;

typedef struct FkConn {
    bool used;
    SgHSteamNetConnection handle;
    int32_t owner, peer; // user index; peer connection index or -1
    int32_t state;
    uint64_t remote;
    SgHSteamListenSocket listen;
    FkMsg *head, *tail;
} FkConn;

typedef struct FkWorld {
    FkUser users[FK_USERS];
    FkLobby lobbies[FK_LOBBIES];
    FkConn conns[FK_CONNS];
    FkAccount accounts[FK_USERS];
    uint64_t next_lobby, next_call;
    uint32_t next_handle;
} FkWorld;

static FkWorld *W;
static int32_t me = -1;
static char g_lobby_data_key[SG_LOBBY_KEY_MAX + 1];
static uint8_t g_lobby_data_value[SG_LOBBY_VALUE_MAX];
static size_t g_lobby_data_len;

// The interface pointers only need to be distinct and not NULL.
static int g_iface[10];

/* ---- Where this copy is, and its setup ---- */

static bool own_path(char *out, size_t cap) {
#if defined(_WIN32)
    HMODULE self = NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(void *)&own_path, &self)) return false;
    DWORD n = GetModuleFileNameA(self, out, (DWORD)cap);
    return n > 0 && n < cap;
#else
    Dl_info info;
    if (!dladdr((void *)&own_path, &info) || !info.dli_fname || strlen(info.dli_fname) >= cap) return false;
    strcpy(out, info.dli_fname);
    return true;
#endif
}

static void cut_last(char *path) {
    size_t n = strlen(path);
    while (n > 0 && path[n - 1] != '/' && path[n - 1] != '\\') n--;
    path[n > 0 ? n - 1 : 0] = '\0';
}

static size_t from_hex(const char *hex, uint8_t *out, size_t cap) {
    size_t n = 0;
    for (; hex[0] && hex[1] && n < cap; hex += 2) {
        unsigned v;
        if (sscanf(hex, "%2x", &v) != 1) break;
        out[n++] = (uint8_t)v;
    }
    return n;
}

/* Of this copy's player. */
static char g_language[128];

typedef struct FkSetup {
    uint64_t account;
    char name[SG_PERSONA_NAME_MAX + 1];
    char init[32];
    uint32_t app;
    bool logged_on, overlay;
    uint32_t mangle_every, lose_reliable;
    bool shuffle;
    uint8_t connect[256];
    size_t connect_len;
    int32_t hardware;
    bool big_picture;
    char language[128];
    char awards[512], stats[512], store[16];
    uint32_t stats_late, cloud_late;
    uint64_t quota;
    bool cloud_account, cloud_app, cloud_fail;
    uint32_t cloud_short;
} FkSetup;

static void read_setup(const char *dir, FkSetup *s) {
    memset(s, 0, sizeof *s);
    strcpy(s->init, "ok");
    strcpy(s->name, "Player");
    s->logged_on = s->overlay = s->cloud_account = s->cloud_app = true;
    s->quota = 1u << 20;
    strcpy(s->store, "ok");
    s->app = 480;
    g_lobby_data_len = 0;
    g_lobby_data_key[0] = '\0';
    char path[4200];
    snprintf(path, sizeof path, "%s/fake_steam.cfg", dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[20000];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line, *v = eq + 1;
        if (!strcmp(k, "account")) s->account = strtoull(v, NULL, 10);
        else if (!strcmp(k, "name")) snprintf(s->name, sizeof s->name, "%s", v);
        else if (!strcmp(k, "name_hex")) s->name[from_hex(v, (uint8_t *)s->name, SG_PERSONA_NAME_MAX)] = '\0';
        else if (!strcmp(k, "init")) snprintf(s->init, sizeof s->init, "%s", v);
        else if (!strcmp(k, "app")) s->app = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "logged_on")) s->logged_on = v[0] == '1';
        else if (!strcmp(k, "overlay")) s->overlay = v[0] == '1';
        else if (!strcmp(k, "hardware")) s->hardware = (int32_t)strtol(v, NULL, 10);
        else if (!strcmp(k, "big_picture")) s->big_picture = v[0] == '1';
        else if (!strcmp(k, "language")) snprintf(s->language, sizeof s->language, "%s", v);
        else if (!strcmp(k, "mangle_every")) s->mangle_every = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "lose_reliable")) s->lose_reliable = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "shuffle")) s->shuffle = v[0] == '1';
        else if (!strcmp(k, "awards")) snprintf(s->awards, sizeof s->awards, "%s", v);
        else if (!strcmp(k, "stats")) snprintf(s->stats, sizeof s->stats, "%s", v);
        else if (!strcmp(k, "stats_late")) s->stats_late = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "store")) snprintf(s->store, sizeof s->store, "%s", v);
        else if (!strcmp(k, "quota")) s->quota = strtoull(v, NULL, 10);
        else if (!strcmp(k, "cloud_account")) s->cloud_account = v[0] == '1';
        else if (!strcmp(k, "cloud_app")) s->cloud_app = v[0] == '1';
        else if (!strcmp(k, "cloud_fail")) s->cloud_fail = v[0] == '1';
        else if (!strcmp(k, "cloud_short")) s->cloud_short = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "cloud_late")) s->cloud_late = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "connect_hex")) s->connect_len = from_hex(v, s->connect, sizeof s->connect);
        else if (!strcmp(k, "lobby_data")) {
            const char *eq2 = strchr(v, '=');
            if (!eq2 || (size_t)(eq2 - v) > SG_LOBBY_KEY_MAX) continue;
            memcpy(g_lobby_data_key, v, (size_t)(eq2 - v));
            g_lobby_data_key[eq2 - v] = '\0';
            g_lobby_data_len = from_hex(eq2 + 1, g_lobby_data_value, sizeof g_lobby_data_value);
        }
    }
    fclose(f);
}

static unsigned long long this_process(void) {
#if defined(_WIN32)
    return GetCurrentProcessId();
#else
    return (unsigned long long)getpid();
#endif
}

static FkWorld *find_world(const char *world_dir) {
    char path[4200];
    snprintf(path, sizeof path, "%s/fake_world", world_dir);
    FILE *f = fopen(path, "r");
    if (f) {
        unsigned long long at = 0, process = 0;
        int got = fscanf(f, "%llx %llu", &at, &process);
        fclose(f);
        // One that ran before leaves its file, and its address says nothing here.
        if (got == 2 && at && process == this_process()) return (FkWorld *)(uintptr_t)at;
    }
    FkWorld *w = calloc(1, sizeof *w);
    w->next_lobby = 0x0186000000000001ull;
    w->next_call = 1000;
    w->next_handle = 1;
    f = fopen(path, "wb");
    if (f) {
        fprintf(f, "%llx %llu\n", (unsigned long long)(uintptr_t)w, this_process());
        fclose(f);
    }
    return w;
}

/* ---- Callbacks and call results ---- */

static void post(int32_t user, int32_t id, const void *data, int32_t size) {
    if (user < 0 || !W->users[user].alive) return;
    FkCallback *c = malloc(sizeof *c + (size_t)size);
    c->next = NULL;
    c->id = id;
    c->size = size;
    memcpy(c->data, data, (size_t)size);
    FkUser *u = &W->users[user];
    if (u->callbacks_tail) u->callbacks_tail->next = c;
    else u->callbacks = c;
    u->callbacks_tail = c;
}

static SgSteamAPICall answer(int32_t id, const void *data, int32_t size) {
    FkResult *r = malloc(sizeof *r + (size_t)size);
    r->call = W->next_call++;
    r->id = id;
    r->size = size;
    memcpy(r->data, data, (size_t)size);
    r->next = W->users[me].results;
    W->users[me].results = r;
    SgAPICallCompleted done = { r->call, id, (uint32_t)size };
    post(me, SG_CB_API_CALL_COMPLETED, &done, (int32_t)sizeof done);
    return r->call;
}

/* ---- Lobbies ---- */

static FkLobby *lobby_of(uint64_t id) {
    for (int i = 0; i < FK_LOBBIES; ++i)
        if (W->lobbies[i].id && W->lobbies[i].id == id) return &W->lobbies[i];
    return NULL;
}

static int32_t user_of(uint64_t account) {
    for (int i = 0; i < FK_USERS; ++i)
        if (W->users[i].alive && W->users[i].account == account) return i;
    return -1;
}

static bool in_lobby(const FkLobby *l, uint64_t account) {
    for (int i = 0; l && i < l->n; ++i)
        if (l->members[i] == account) return true;
    return false;
}

static FkKv *kv_of(FkLobby *l, uint64_t member, const char *key, bool make) {
    for (int i = 0; i < FK_KEYS; ++i)
        if (l->kv[i].value && l->kv[i].member == member && !strcmp(l->kv[i].key, key)) return &l->kv[i];
    if (!make) return NULL;
    for (int i = 0; i < FK_KEYS; ++i)
        if (!l->kv[i].value) {
            l->kv[i].member = member;
            snprintf(l->kv[i].key, sizeof l->kv[i].key, "%s", key);
            l->kv[i].value = calloc(1, 1);
            return &l->kv[i];
        }
    return NULL;
}

static void kv_set(FkLobby *l, uint64_t member, const char *key, const void *value, size_t len) {
    FkKv *kv = kv_of(l, member, key, true);
    if (!kv) return;
    free(kv->value);
    kv->value = malloc(len + 1);
    memcpy(kv->value, value, len);
    kv->value[len] = '\0';
}

static void tell_members(FkLobby *l, int32_t id, const void *data, int32_t size, uint64_t except) {
    for (int i = 0; i < l->n; ++i)
        if (l->members[i] != except) post(user_of(l->members[i]), id, data, size);
}

static void leave(FkLobby *l, uint64_t account) {
    int k = -1;
    for (int i = 0; i < l->n; ++i)
        if (l->members[i] == account) k = i;
    if (k < 0) return;
    l->members[k] = l->members[--l->n];
    SgLobbyChatUpdate u = { l->id, account, account, SG_MEMBER_LEFT };
    tell_members(l, SG_CB_LOBBY_CHAT_UPDATE, &u, (int32_t)sizeof u, 0);
    if (l->n == 0) {
        for (int i = 0; i < FK_KEYS; ++i) free(l->kv[i].value);
        memset(l, 0, sizeof *l);
    } else if (l->owner == account) {
        l->owner = l->members[0];
    }
}

/* ---- The relay ---- */

static FkConn *conn_of(SgHSteamNetConnection h) {
    for (int i = 0; i < FK_CONNS; ++i)
        if (W->conns[i].used && W->conns[i].handle == h && W->conns[i].owner == me) return &W->conns[i];
    return NULL;
}

static int32_t conn_new(int32_t owner, uint64_t remote, SgHSteamListenSocket listen) {
    for (int i = 0; i < FK_CONNS; ++i)
        if (!W->conns[i].used) {
            W->conns[i] = (FkConn){ true, W->next_handle++, owner, -1, SG_CONN_CONNECTING, remote, listen, NULL, NULL };
            return i;
        }
    return -1;
}

static void tell_state(int32_t index, int32_t old_state) {
    FkConn *c = &W->conns[index];
    SgConnectionStatusChanged cb;
    memset(&cb, 0, sizeof cb);
    cb.conn = c->handle;
    cb.info.remote.type = SG_IDENTITY_STEAMID;
    cb.info.remote.size = 8;
    cb.info.remote.value.steam_id = c->remote;
    cb.info.listen_socket = c->listen;
    cb.info.state = c->state;
    cb.old_state = old_state;
    post(c->owner, SG_CB_CONNECTION_STATUS_CHANGED, &cb, (int32_t)sizeof cb);
}

static void conn_drop(FkConn *c) {
    for (FkMsg *m = c->head, *next; m; m = next) {
        next = m->next;
        free(m);
    }
    memset(c, 0, sizeof *c);
}

static void conn_close(int32_t index) {
    FkConn *c = &W->conns[index];
    if (c->peer >= 0 && W->conns[c->peer].used && W->conns[c->peer].peer == index) {
        FkConn *p = &W->conns[c->peer];
        int32_t old = p->state;
        p->peer = -1;
        if (old == SG_CONN_CONNECTING || old == SG_CONN_CONNECTED) {
            p->state = SG_CONN_CLOSED_BY_PEER;
            tell_state((int32_t)(p - W->conns), old);
        }
    }
    conn_drop(c);
}

/* ---- Awards, stats and the cloud ---- */

static bool note_in(const char *name, const char *line) {
    char path[4096], file[4200];
    if (!own_path(path, sizeof path)) return false;
    cut_last(path);
    snprintf(file, sizeof file, "%s/%s", path, name);
    FILE *f = fopen(file, "ab");
    if (!f) return false;
    fprintf(f, "%s\n", line);
    fclose(f);
    return true;
}

static FkAccount *account_of(uint64_t account) {
    for (int i = 0; i < FK_USERS; ++i)
        if (W->accounts[i].account == account || !W->accounts[i].account) {
            W->accounts[i].account = account;
            return &W->accounts[i];
        }
    return &W->accounts[FK_USERS - 1];
}

static FkStat *find_stat(FkStat *all, int32_t n, const char *name, bool award) {
    for (int i = 0; i < n; ++i)
        if (all[i].award == award && !strcmp(all[i].name, name)) return &all[i];
    return NULL;
}

/* Publishes `a,b` or `wins:int,distance:float` for the account, and copies what the server has to the client. */
static void publish(FkUser *u, const char *list, bool award) {
    char text[512];
    snprintf(text, sizeof text, "%s", list);
    for (char *p = strtok(text, ","); p; p = strtok(NULL, ",")) {
        char *kind = award ? NULL : strchr(p, ':');
        if (kind) *kind++ = '\0';
        FkAccount *a = u->server;
        if (!find_stat(a->stats, a->n_stats, p, award) && a->n_stats < FK_STATS) {
            FkStat *s = &a->stats[a->n_stats++];
            snprintf(s->name, sizeof s->name, "%s", p);
            s->award = award;
            s->decimal = kind && !strcmp(kind, "float");
        }
    }
    memcpy(u->stats, u->server->stats, sizeof u->stats);
    u->n_stats = u->server->n_stats;
}

static FkStat *my_stat(const char *name, bool award) {
    FkUser *u = &W->users[me];
    return u->frames < u->stats_late ? NULL : find_stat(u->stats, u->n_stats, name, award);
}

static FkFile *my_file(const char *name, bool make) {
    FkFile *files = W->users[me].server->files;
    for (int i = 0; i < FK_FILES; ++i)
        if (files[i].data && !strcmp(files[i].name, name)) return &files[i];
    for (int i = 0; make && i < FK_FILES; ++i)
        if (!files[i].data) {
            snprintf(files[i].name, sizeof files[i].name, "%s", name);
            return &files[i];
        }
    return NULL;
}

static uint64_t cloud_used(void) {
    uint64_t n = 0;
    for (int i = 0; i < FK_FILES; ++i) n += W->users[me].server->files[i].data ? W->users[me].server->files[i].size : 0;
    return n;
}

/* The account's other computers get the change, as with dynamic sync. */
static void tell_others(void) {
    uint8_t none = 0;
    for (int i = 0; i < FK_USERS; ++i)
        if (i != me && W->users[i].alive && W->users[i].server == W->users[me].server) post(i, SG_CB_CLOUD_CHANGED, &none, 1);
}

/* An answer to a call that was given its number before. */
static void answer_later(SgSteamAPICall call, int32_t id, const void *data, int32_t size) {
    FkResult *r = malloc(sizeof *r + (size_t)size);
    r->call = call;
    r->id = id;
    r->size = size;
    memcpy(r->data, data, (size_t)size);
    r->next = W->users[me].results;
    W->users[me].results = r;
    SgAPICallCompleted done = { call, id, (uint32_t)size };
    post(me, SG_CB_API_CALL_COMPLETED, &done, (int32_t)sizeof done);
}

static void end_write(void) {
    FkUser *u = &W->users[me];
    if (!u->write_call || u->frames < u->write_at) return;
    FkFile *old = my_file(u->write_name, false);
    SgCloudWriteDone r = { SG_RESULT_OK };
    if (u->cloud_fail) r.result = 2; // k_EResultFail
    else if (cloud_used() - (old ? old->size : 0) + u->write_size > u->quota) r.result = 25; // k_EResultLimitExceeded
    else {
        FkFile *f = my_file(u->write_name, true);
        if (!f) r.result = 25;
        else {
            free(f->data);
            f->data = malloc(u->write_size);
            f->size = u->write_size;
            memcpy(f->data, u->write_data, u->write_size);
            tell_others();
        }
    }
    answer_later(u->write_call, SG_CB_CLOUD_WRITE_DONE, &r, (int32_t)sizeof r);
    u->write_call = 0;
}

/* ---- DLC and the Workshop ---- */

/* The fields of a line, ended where `|` was. Those that are not there are "". */
static void fields_of(char *line, char **out, int n) {
    static char none[1];
    for (int i = 0; i < n; ++i) {
        out[i] = line ? line : none;
        char *bar = line ? strchr(line, '|') : NULL;
        if (bar) *bar++ = '\0';
        line = bar;
    }
}

static void say_dlc(uint32_t app) {
    SgDlcInstalled u = { app };
    post(me, SG_CB_DLC_INSTALLED, &u, (int32_t)sizeof u);
}

static void say_result(uint32_t app, uint64_t id, int32_t result) {
    SgItemDownloaded u;
    memset(&u, 0, sizeof u);
    u.app = app;
    u.item = id;
    u.result = result;
    post(me, SG_CB_ITEM_DOWNLOADED, &u, (int32_t)sizeof u);
}

static void content_line(char *line) {
    char *eq = strchr(line, '=');
    if (!eq) return;
    *eq = '\0';
    char *v[7];
    fields_of(eq + 1, v, 7);
    if (!strcmp(line, "dlc") && C.n_dlcs < FK_DLCS) {
        FkDlc *d = &C.dlcs[C.n_dlcs++];
        d->app = (uint32_t)strtoul(v[0], NULL, 10);
        d->owned = v[1][0] == '1';
        d->installed = v[2][0] == '1';
        d->frames = (int32_t)strtol(v[3], NULL, 10);
        d->bytes = strtoull(v[4], NULL, 10);
        snprintf(d->from, sizeof d->from, "%s", v[5]);
        snprintf(d->to, sizeof d->to, "%s", v[6]);
    } else if (!strcmp(line, "item") && C.n_items < FK_ITEMS) {
        FkItem *it = &C.items[C.n_items++];
        it->id = strtoull(v[0], NULL, 10);
        it->state = (uint32_t)strtoul(v[1], NULL, 10);
        it->stamp = (uint32_t)strtoul(v[2], NULL, 10);
        snprintf(it->folder, sizeof it->folder, "%s", v[3]);
        it->frames = (int32_t)strtol(v[4], NULL, 10);
        it->result = (int32_t)strtol(v[5], NULL, 10);
        snprintf(it->next, sizeof it->next, "%s", v[6]);
    } else if (!strcmp(line, "many")) {
        for (uint64_t i = 0, n = strtoull(v[0], NULL, 10), id = strtoull(v[1], NULL, 10); i < n && C.n_items < FK_ITEMS; ++i)
            C.items[C.n_items++] = (FkItem){ .id = id + i, .state = SG_ITEM_SUBSCRIBED, .frames = -1 };
    } else if (!strcmp(line, "flood")) {
        for (uint64_t i = 0, n = strtoull(v[0], NULL, 10); i < n; ++i) say_result(W->users[me].app, i + 1, SG_RESULT_OK);
    } else if (!strcmp(line, "say")) {
        uint32_t app = (uint32_t)strtoul(v[1], NULL, 10);
        uint64_t id = strtoull(v[2], NULL, 10);
        if (!strcmp(v[0], "dlc")) say_dlc(app);
        if (!strcmp(v[0], "result")) say_result(app, id, (int32_t)strtol(v[3], NULL, 10));
        if (!strcmp(v[0], "list")) {
            SgSubscriptionsChanged u = { app };
            post(me, SG_CB_SUBSCRIPTIONS_CHANGED, &u, (int32_t)sizeof u);
        }
        if (!strcmp(v[0], "item")) {
            SgItemInstalled u;
            memset(&u, 0, sizeof u);
            u.app = app;
            u.item = id;
            post(me, SG_CB_ITEM_INSTALLED, &u, (int32_t)sizeof u);
        }
    }
}

static char *whole_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    *len = 0;
    if (!f) return NULL;
    char *text = NULL;
    size_t cap = 0, got = 0;
    do {
        *len += got;
        if (*len == cap) text = realloc(text, (cap = cap ? cap * 2 : 4096) + 1);
    } while ((got = fread(text + *len, 1, cap - *len, f)) > 0);
    fclose(f);
    text[*len] = '\0';
    return text;
}

static void copy_file(const char *from, const char *to) {
    size_t len;
    char *data = whole_file(from, &len);
    // As Steam does: whole, or not there.
    char part[FK_PATH + 8];
    snprintf(part, sizeof part, "%s.tmp", to);
    FILE *f = data ? fopen(part, "wb") : NULL;
    if (f) {
        fwrite(data, 1, len, f);
        fclose(f);
        rename(part, to);
    }
    free(data);
}

static void content_frame(void) {
    char path[4096], file[4200];
    if (!own_path(path, sizeof path)) return;
    cut_last(path);
    snprintf(file, sizeof file, "%s/content.cfg", path);
    size_t len;
    char *text = whole_file(file, &len);
    if (text && (!C.text || len != C.len || memcmp(text, C.text, len))) {
        free(C.text);
        memset(&C, 0, sizeof C);
        C.len = len;
        C.text = malloc(len + 1);
        memcpy(C.text, text, len + 1);
        for (char *line = text, *end; line && *line; line = end) {
            end = strchr(line, '\n');
            if (end) *end++ = '\0';
            line[strcspn(line, "\r")] = '\0';
            content_line(line);
        }
    }
    free(text);
    for (int i = 0; i < C.n_dlcs; ++i) {
        FkDlc *d = &C.dlcs[i];
        if (!d->asked || d->installed || d->frames <= 0 || --d->left > 0) continue;
        d->installed = true;
        if (d->from[0]) copy_file(d->from, d->to);
        say_dlc(d->app);
    }
    for (int i = 0; i < C.n_items; ++i) {
        FkItem *it = &C.items[i];
        if (!it->asked || --it->left > 0) continue;
        it->asked = false;
        it->state &= ~(uint32_t)(SG_ITEM_DOWNLOADING | SG_ITEM_DOWNLOAD_PENDING);
        if (it->result == SG_RESULT_OK) {
            it->state = (it->state | SG_ITEM_INSTALLED) & ~(uint32_t)SG_ITEM_NEEDS_UPDATE;
            it->stamp += 1;
            snprintf(it->folder, sizeof it->folder, "%s", it->next);
        }
        say_result(W->users[me].app, it->id, it->result);
    }
}

static FkDlc *dlc_of(uint32_t app) {
    for (int i = 0; i < C.n_dlcs; ++i)
        if (C.dlcs[i].app == app) return &C.dlcs[i];
    return NULL;
}

static FkItem *item_of(uint64_t id) {
    for (int i = 0; i < C.n_items; ++i)
        if (C.items[i].id == id) return &C.items[i];
    return NULL;
}

static void note_content(const char *what, uint64_t id) {
    char line[64];
    snprintf(line, sizeof line, "%s %llu", what, (unsigned long long)id);
    note_in("content.txt", line);
}

/* ---- The flat API ---- */

FK_API SgISteamApps *SteamAPI_SteamApps_v008(void) { return (SgISteamApps *)&g_iface[8]; }
FK_API bool SteamAPI_ISteamApps_BIsSubscribedApp(SgISteamApps *self, uint32_t app) { (void)self; FkDlc *d = dlc_of(app); return d && d->owned; }
FK_API bool SteamAPI_ISteamApps_BIsDlcInstalled(SgISteamApps *self, uint32_t app) { (void)self; FkDlc *d = dlc_of(app); return d && d->owned && d->installed; }

FK_API void SteamAPI_ISteamApps_InstallDLC(SgISteamApps *self, uint32_t app) {
    (void)self;
    note_content("install", app);
    FkDlc *d = dlc_of(app);
    if (!d || !d->owned || d->installed || d->asked || d->frames < 0) return;
    d->asked = true;
    d->left = d->frames;
}

#ifndef FAKE_NO_LANGUAGE
FK_API const char *SteamAPI_ISteamApps_GetCurrentGameLanguage(SgISteamApps *self) { (void)self; return g_language; }
#endif

#ifndef FAKE_NO_DLC // built with it, the library lacks one of the functions for DLC
FK_API bool SteamAPI_ISteamApps_GetDlcDownloadProgress(SgISteamApps *self, uint32_t app, uint64_t *downloaded, uint64_t *total) {
    (void)self;
    FkDlc *d = dlc_of(app);
    if (!d || !d->asked || d->installed) return false;
    *total = d->bytes;
    *downloaded = d->frames > 0 ? d->bytes * (uint64_t)(d->frames - d->left) / (uint64_t)d->frames : 0;
    return true;
}
#endif

// Another version than the documentation names: the shim takes the one that it finds.
#ifndef FAKE_NO_WORKSHOP
FK_API SgISteamUGC *SteamAPI_SteamUGC_v021(void) { return (SgISteamUGC *)&g_iface[9]; }
#endif
FK_API uint32_t SteamAPI_ISteamUGC_GetNumSubscribedItems(SgISteamUGC *self, bool include_disabled) { (void)self; (void)include_disabled; return (uint32_t)C.n_items; }

FK_API uint32_t SteamAPI_ISteamUGC_GetSubscribedItems(SgISteamUGC *self, uint64_t *items, uint32_t max_items, bool include_disabled) {
    (void)self;
    (void)include_disabled;
    uint32_t n = 0;
    for (; n < max_items && n < (uint32_t)C.n_items; ++n) items[n] = C.items[n].id;
    return n;
}

FK_API uint32_t SteamAPI_ISteamUGC_GetItemState(SgISteamUGC *self, uint64_t item) { (void)self; FkItem *it = item_of(item); return it ? it->state : 0; }

FK_API bool SteamAPI_ISteamUGC_GetItemInstallInfo(SgISteamUGC *self, uint64_t item, uint64_t *bytes, char *folder, uint32_t folder_size, uint32_t *stamp) {
    (void)self;
    FkItem *it = item_of(item);
    if (!it || !(it->state & SG_ITEM_INSTALLED) || folder_size == 0) return false;
    *bytes = 1;
    *stamp = it->stamp;
    snprintf(folder, folder_size, "%s", it->folder);
    return true;
}

FK_API bool SteamAPI_ISteamUGC_GetItemDownloadInfo(SgISteamUGC *self, uint64_t item, uint64_t *downloaded, uint64_t *total) {
    (void)self;
    FkItem *it = item_of(item);
    if (!it || !it->asked) return false;
    *total = 1000;
    *downloaded = it->frames > 0 ? 1000u * (uint64_t)(it->frames - it->left) / (uint64_t)it->frames : 0;
    return true;
}

FK_API bool SteamAPI_ISteamUGC_DownloadItem(SgISteamUGC *self, uint64_t item, bool high_priority) {
    (void)self;
    (void)high_priority;
    note_content("download", item);
    FkItem *it = item_of(item);
    if (!it || it->frames < 0) return false;
    if (it->asked) return true;
    it->asked = true;
    it->left = it->frames;
    it->state |= SG_ITEM_DOWNLOADING;
    return true;
}

FK_API int32_t SteamAPI_InitFlat(char *err_msg) {
    char path[4096];
    if (!own_path(path, sizeof path)) {
        snprintf(err_msg, SG_STEAM_ERR_MSG, "fake: cannot find itself");
        return SG_INIT_FAILED_GENERIC;
    }
    cut_last(path);
    FkSetup s;
    read_setup(path, &s);
    if (!strcmp(s.init, "no_client")) {
        snprintf(err_msg, SG_STEAM_ERR_MSG, "Steam is not running (fake)");
        return SG_INIT_NO_STEAM_CLIENT;
    }
    if (!strcmp(s.init, "version")) {
        snprintf(err_msg, SG_STEAM_ERR_MSG, "Steam client is out of date (fake)");
        return SG_INIT_VERSION_MISMATCH;
    }
    if (strcmp(s.init, "ok")) {
        // A message with bytes no diagnostic should carry.
        snprintf(err_msg, SG_STEAM_ERR_MSG, "fake\x01" "failure\n\xff");
        return SG_INIT_FAILED_GENERIC;
    }
    cut_last(path);
    W = find_world(path);
    me = -1;
    for (int i = 0; i < FK_USERS && me < 0; ++i)
        if (!W->users[i].alive) me = i;
    if (me < 0) {
        snprintf(err_msg, SG_STEAM_ERR_MSG, "fake: too many players");
        return SG_INIT_FAILED_GENERIC;
    }
    FkUser *u = &W->users[me];
    memset(u, 0, sizeof *u);
    u->alive = true;
    u->account = s.account ? s.account : 76561198000000000ull + (uint64_t)me;
    memcpy(u->name, s.name, sizeof u->name);
    u->app = s.app;
    u->logged_on = s.logged_on;
    u->overlay = s.overlay;
    u->mangle_every = s.mangle_every;
    u->lose_reliable = s.lose_reliable;
    u->shuffle = s.shuffle;
    u->hardware = s.hardware;
    u->big_picture = s.big_picture;
    snprintf(g_language, sizeof g_language, "%s", s.language);
    u->listen_port = -1;
    u->server = account_of(u->account);
    u->stats_late = s.stats_late;
    u->cloud_late = s.cloud_late;
    memcpy(u->store, s.store, sizeof u->store);
    u->quota = s.quota;
    u->cloud_account = s.cloud_account;
    u->cloud_app = s.cloud_app;
    u->cloud_fail = s.cloud_fail;
    u->cloud_short = s.cloud_short;
    publish(u, s.awards, true);
    publish(u, s.stats, false);
    if (s.connect_len) {
        SgRichPresenceJoinRequested j;
        memset(&j, 0, sizeof j);
        j.friend_id = u->account;
        memcpy(j.connect, s.connect, s.connect_len);
        for (int i = 0; i < FK_USERS; ++i)
            if (i != me) post(i, SG_CB_GAME_RICH_PRESENCE_JOIN_REQUESTED, &j, (int32_t)sizeof j);
    }
    return SG_INIT_OK;
}

FK_API void SteamAPI_Shutdown(void) {
    if (!W || me < 0) return;
    FkUser *u = &W->users[me];
    for (int i = 0; i < FK_LOBBIES; ++i)
        if (W->lobbies[i].id) leave(&W->lobbies[i], u->account);
    for (int i = 0; i < FK_CONNS; ++i)
        if (W->conns[i].used && W->conns[i].owner == me) conn_close(i);
    for (FkCallback *c = u->callbacks, *n; c; c = n) { n = c->next; free(c); }
    for (FkResult *r = u->results, *n; r; r = n) { n = r->next; free(r); }
    memset(u, 0, sizeof *u);
    free(C.text);
    memset(&C, 0, sizeof C);
    me = -1;
}

FK_API SgHSteamPipe SteamAPI_GetHSteamPipe(void) { return me + 1; }
FK_API void SteamAPI_ManualDispatch_Init(void) {}
FK_API void SteamAPI_ManualDispatch_RunFrame(SgHSteamPipe pipe) {
    (void)pipe;
    W->users[me].frames += 1;
    end_write();
    content_frame();
}

FK_API bool SteamAPI_ManualDispatch_GetNextCallback(SgHSteamPipe pipe, SgCallbackMsg *msg) {
    (void)pipe;
    FkUser *u = &W->users[me];
    if (!u->callbacks || u->handed) return false;
    u->handed = true;
    msg->user = me + 1;
    msg->callback = u->callbacks->id;
    msg->param = u->callbacks->data;
    msg->param_size = u->callbacks->size;
    return true;
}

FK_API void SteamAPI_ManualDispatch_FreeLastCallback(SgHSteamPipe pipe) {
    (void)pipe;
    FkUser *u = &W->users[me];
    if (!u->handed || !u->callbacks) return;
    FkCallback *c = u->callbacks;
    u->callbacks = c->next;
    if (!u->callbacks) u->callbacks_tail = NULL;
    u->handed = false;
    free(c);
}

FK_API bool SteamAPI_ManualDispatch_GetAPICallResult(SgHSteamPipe pipe, SgSteamAPICall call, void *out, int32_t out_size, int32_t expected, bool *failed) {
    (void)pipe;
    for (FkResult **at = &W->users[me].results; *at; at = &(*at)->next) {
        FkResult *r = *at;
        if (r->call != call) continue;
        if (r->id != expected || r->size != out_size) return false;
        memcpy(out, r->data, (size_t)out_size);
        *failed = false;
        *at = r->next;
        free(r);
        return true;
    }
    return false;
}

#ifndef FAKE_OLD_SDK // built with it, the copy looks like a library from another SDK
FK_API SgISteamUser *SteamAPI_SteamUser_v023(void) { return (SgISteamUser *)&g_iface[0]; }
#endif
FK_API SgISteamFriends *SteamAPI_SteamFriends_v018(void) { return (SgISteamFriends *)&g_iface[1]; }
FK_API SgISteamUtils *SteamAPI_SteamUtils_v011(void) { return (SgISteamUtils *)&g_iface[2]; }
FK_API SgISteamMatchmaking *SteamAPI_SteamMatchmaking_v009(void) { return (SgISteamMatchmaking *)&g_iface[3]; }
FK_API SgISteamNetworkingSockets *SteamAPI_SteamNetworkingSockets_SteamAPI_v013(void) { return (SgISteamNetworkingSockets *)&g_iface[4]; }
FK_API SgISteamNetworkingUtils *SteamAPI_SteamNetworkingUtils_SteamAPI_v004(void) { return (SgISteamNetworkingUtils *)&g_iface[5]; }
FK_API SgISteamUserStats *SteamAPI_SteamUserStats_v013(void) { return (SgISteamUserStats *)&g_iface[6]; }
FK_API SgISteamRemoteStorage *SteamAPI_SteamRemoteStorage_v016(void) { return (SgISteamRemoteStorage *)&g_iface[7]; }

FK_API bool SteamAPI_ISteamUserStats_GetStatInt32(SgISteamUserStats *self, const char *name, int32_t *out) {
    (void)self;
    FkStat *s = my_stat(name, false);
    if (!s || s->decimal) return false;
    *out = (int32_t)s->value;
    return true;
}

FK_API bool SteamAPI_ISteamUserStats_GetStatFloat(SgISteamUserStats *self, const char *name, float *out) {
    (void)self;
    FkStat *s = my_stat(name, false);
    if (!s || !s->decimal) return false;
    *out = (float)s->value;
    return true;
}

static bool set_stat(const char *name, bool decimal, double value) {
    char line[256];
    snprintf(line, sizeof line, "set %s %g", name, value);
    note_in("stats.txt", line);
    FkStat *s = my_stat(name, false);
    if (!s || s->decimal != decimal) return false;
    s->value = value;
    return true;
}

FK_API bool SteamAPI_ISteamUserStats_SetStatInt32(SgISteamUserStats *self, const char *name, int32_t value) { (void)self; return set_stat(name, false, value); }
FK_API bool SteamAPI_ISteamUserStats_SetStatFloat(SgISteamUserStats *self, const char *name, float value) { (void)self; return set_stat(name, true, value); }

FK_API bool SteamAPI_ISteamUserStats_GetAchievement(SgISteamUserStats *self, const char *name, bool *achieved) {
    (void)self;
    FkStat *s = my_stat(name, true);
    if (s) *achieved = s->value != 0;
    return s != NULL;
}

FK_API bool SteamAPI_ISteamUserStats_SetAchievement(SgISteamUserStats *self, const char *name) {
    (void)self;
    char line[256];
    snprintf(line, sizeof line, "unlock %s", name);
    note_in("stats.txt", line);
    FkStat *s = my_stat(name, true);
    if (s) s->value = 1;
    return s != NULL;
}

FK_API bool SteamAPI_ISteamUserStats_StoreStats(SgISteamUserStats *self) {
    (void)self;
    FkUser *u = &W->users[me];
    note_in("stats.txt", "store");
    if (!strcmp(u->store, "declined")) return false;
    if (!strcmp(u->store, "silent")) return true;
    SgUserStatsStored r;
    memset(&r, 0, sizeof r);
    r.game = u->app;
    r.result = !strcmp(u->store, "ok") ? SG_RESULT_OK : !strcmp(u->store, "refuse") ? SG_RESULT_INVALID_PARAM : 2;
    for (int i = 0; i < u->n_stats && r.result != 2; ++i) {
        FkStat *mine = &u->stats[i], *kept = &u->server->stats[i];
        if (mine->award || r.result == SG_RESULT_OK) kept->value = mine->value;
        else mine->value = kept->value;
    }
    post(me, SG_CB_USER_STATS_STORED, &r, (int32_t)sizeof r);
    return true;
}

FK_API SgSteamAPICall SteamAPI_ISteamRemoteStorage_FileWriteAsync(SgISteamRemoteStorage *self, const char *file, const void *data, uint32_t size) {
    (void)self;
    FkUser *u = &W->users[me];
    if (u->write_call || strlen(file) >= SG_CLOUD_NAME_MAX) return 0;
    u->write_call = W->next_call++;
    u->write_at = u->frames + u->cloud_late;
    strcpy(u->write_name, file);
    u->write_data = data;
    u->write_size = size;
    return u->write_call;
}

FK_API int32_t SteamAPI_ISteamRemoteStorage_FileRead(SgISteamRemoteStorage *self, const char *file, void *out, int32_t size) {
    (void)self;
    FkFile *f = my_file(file, false);
    if (!f || size < 0) return 0;
    int32_t n = (uint32_t)size < f->size ? size : (int32_t)f->size;
    if (W->users[me].cloud_short) n = W->users[me].cloud_short == 1 ? n / 2 : 0;
    memcpy(out, f->data, (size_t)n);
    return n;
}

FK_API bool SteamAPI_ISteamRemoteStorage_FileDelete(SgISteamRemoteStorage *self, const char *file) {
    (void)self;
    FkFile *f = my_file(file, false);
    if (!f) return false;
    free(f->data);
    memset(f, 0, sizeof *f);
    tell_others();
    return true;
}

FK_API bool SteamAPI_ISteamRemoteStorage_FileExists(SgISteamRemoteStorage *self, const char *file) { (void)self; return my_file(file, false) != NULL; }

FK_API int32_t SteamAPI_ISteamRemoteStorage_GetFileSize(SgISteamRemoteStorage *self, const char *file) {
    (void)self;
    FkFile *f = my_file(file, false);
    return f ? (int32_t)f->size : 0;
}

FK_API int32_t SteamAPI_ISteamRemoteStorage_GetFileCount(SgISteamRemoteStorage *self) {
    (void)self;
    int32_t n = 0;
    for (int i = 0; i < FK_FILES; ++i) n += W->users[me].server->files[i].data != NULL;
    return n;
}

FK_API const char *SteamAPI_ISteamRemoteStorage_GetFileNameAndSize(SgISteamRemoteStorage *self, int32_t index, int32_t *size) {
    (void)self;
    FkFile *files = W->users[me].server->files;
    for (int i = 0; i < FK_FILES; ++i)
        if (files[i].data && index-- == 0) {
            *size = (int32_t)files[i].size;
            return files[i].name;
        }
    return "";
}

FK_API bool SteamAPI_ISteamRemoteStorage_GetQuota(SgISteamRemoteStorage *self, uint64_t *total, uint64_t *available) {
    (void)self;
    uint64_t used = cloud_used();
    *total = W->users[me].quota;
    *available = used < *total ? *total - used : 0;
    return true;
}

FK_API bool SteamAPI_ISteamRemoteStorage_IsCloudEnabledForAccount(SgISteamRemoteStorage *self) { (void)self; return W->users[me].cloud_account; }
FK_API bool SteamAPI_ISteamRemoteStorage_IsCloudEnabledForApp(SgISteamRemoteStorage *self) { (void)self; return W->users[me].cloud_app; }

FK_API uint64_t SteamAPI_ISteamUser_GetSteamID(SgISteamUser *self) { (void)self; return W->users[me].account; }
FK_API bool SteamAPI_ISteamUser_BLoggedOn(SgISteamUser *self) { (void)self; return W->users[me].logged_on; }
FK_API const char *SteamAPI_ISteamFriends_GetPersonaName(SgISteamFriends *self) { (void)self; return W->users[me].name; }

FK_API const char *SteamAPI_ISteamFriends_GetFriendPersonaName(SgISteamFriends *self, uint64_t user) {
    (void)self;
    int32_t i = user_of(user);
    return i < 0 ? "[unknown]" : W->users[i].name;
}

FK_API bool SteamAPI_ISteamFriends_SetRichPresence(SgISteamFriends *self, const char *key, const char *value) {
    (void)self;
    FkUser *u = &W->users[me];
    if (strlen(key) > SG_PRESENCE_KEY_MAX || strlen(value) > SG_PRESENCE_VALUE_MAX) return false;
    int k = -1;
    for (int i = 0; i < u->n_presence; ++i)
        if (!strcmp(u->presence_key[i], key)) k = i;
    if (k < 0) {
        if (u->n_presence == 30) return false;
        k = u->n_presence++;
    }
    snprintf(u->presence_key[k], sizeof u->presence_key[k], "%s", key);
    snprintf(u->presence_value[k], sizeof u->presence_value[k], "%s", value);
    if (!strcmp(key, "fake_overlay")) {
        SgGameOverlayActivated a = { value[0] == '1', true, u->app, 0 };
        post(me, SG_CB_GAME_OVERLAY_ACTIVATED, &a, (int32_t)sizeof a);
    }
    if (!strcmp(key, "fake_keyboard")) {
        uint32_t app = u->app;
        post(me, SG_CB_FLOATING_KEYBOARD_DISMISSED, &app, (int32_t)sizeof app);
    }
    if (!strcmp(key, "connect") && value[0]) {
        // Every friend presses "Join Game".
        SgRichPresenceJoinRequested j;
        memset(&j, 0, sizeof j);
        j.friend_id = u->account;
        snprintf(j.connect, sizeof j.connect, "%s", value);
        for (int i = 0; i < FK_USERS; ++i)
            if (i != me) post(i, SG_CB_GAME_RICH_PRESENCE_JOIN_REQUESTED, &j, (int32_t)sizeof j);
    }
    return true;
}

FK_API void SteamAPI_ISteamFriends_ClearRichPresence(SgISteamFriends *self) { (void)self; W->users[me].n_presence = 0; }

FK_API void SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog(SgISteamFriends *self, uint64_t lobby) {
    (void)self;
    // Every friend accepts the invite.
    SgLobbyJoinRequested j = { lobby, W->users[me].account };
    for (int i = 0; i < FK_USERS; ++i)
        if (i != me) post(i, SG_CB_GAME_LOBBY_JOIN_REQUESTED, &j, (int32_t)sizeof j);
}

FK_API bool SteamAPI_ISteamUtils_IsOverlayEnabled(SgISteamUtils *self) { (void)self; return W->users[me].overlay; }
FK_API uint32_t SteamAPI_ISteamUtils_GetAppID(SgISteamUtils *self) { (void)self; return W->users[me].app; }
FK_API int32_t SteamAPI_ISteamUtils_IsRunningOnSteamHardware(SgISteamUtils *self) { (void)self; return W->users[me].hardware; }
FK_API bool SteamAPI_ISteamUtils_IsSteamInBigPictureMode(SgISteamUtils *self) { (void)self; return W->users[me].big_picture; }

static bool note_keyboard(const char *line) { return note_in("keyboard.txt", line); }

FK_API bool SteamAPI_ISteamUtils_ShowFloatingGamepadTextInput(SgISteamUtils *self, int32_t mode, int32_t x, int32_t y, int32_t width, int32_t height) {
    (void)self;
    char line[128];
    snprintf(line, sizeof line, "show %d,%d,%d,%d", x, y, width, height);
    return mode == SG_KEYBOARD_SINGLE_LINE && note_keyboard(line);
}

FK_API bool SteamAPI_ISteamUtils_DismissFloatingGamepadTextInput(SgISteamUtils *self) { (void)self; return note_keyboard("dismiss"); }

FK_API SgSteamAPICall SteamAPI_ISteamMatchmaking_CreateLobby(SgISteamMatchmaking *self, int32_t type, int32_t max_members) {
    (void)self;
    SgLobbyCreated r = { 2, 0 }; // k_EResultFail
    for (int i = 0; i < FK_LOBBIES; ++i) {
        FkLobby *l = &W->lobbies[i];
        if (l->id) continue;
        memset(l, 0, sizeof *l);
        l->id = W->next_lobby++;
        l->owner = W->users[me].account;
        l->type = type;
        l->max = max_members < FK_MEMBERS ? max_members : FK_MEMBERS;
        l->joinable = true;
        l->members[l->n++] = l->owner;
        if (g_lobby_data_len) kv_set(l, 0, g_lobby_data_key, g_lobby_data_value, g_lobby_data_len);
        r = (SgLobbyCreated){ SG_RESULT_OK, l->id };
        break;
    }
    return answer(SG_CB_LOBBY_CREATED, &r, (int32_t)sizeof r);
}

FK_API SgSteamAPICall SteamAPI_ISteamMatchmaking_JoinLobby(SgISteamMatchmaking *self, uint64_t lobby) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    uint64_t account = W->users[me].account;
    SgLobbyEnter r = { lobby, 0, false, 2 }; // DoesntExist
    if (l && in_lobby(l, account)) r.response = SG_ENTER_SUCCESS;
    else if (l && !l->joinable) r.response = 3; // NotAllowed
    else if (l && l->n >= l->max) r.response = 4; // Full
    else if (l) {
        l->members[l->n++] = account;
        r.response = SG_ENTER_SUCCESS;
        SgLobbyChatUpdate u = { l->id, account, account, SG_MEMBER_ENTERED };
        tell_members(l, SG_CB_LOBBY_CHAT_UPDATE, &u, (int32_t)sizeof u, account);
    }
    return answer(SG_CB_LOBBY_ENTER, &r, (int32_t)sizeof r);
}

FK_API void SteamAPI_ISteamMatchmaking_LeaveLobby(SgISteamMatchmaking *self, uint64_t lobby) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    if (l) leave(l, W->users[me].account);
}

static bool compare(int64_t have, int64_t want, int32_t cmp) {
    switch (cmp) {
        case SG_CMP_LESS_OR_EQUAL: return have <= want;
        case SG_CMP_LESS: return have < want;
        case SG_CMP_EQUAL: return have == want;
        case SG_CMP_GREATER: return have > want;
        case SG_CMP_GREATER_OR_EQUAL: return have >= want;
        default: return have != want;
    }
}

FK_API SgSteamAPICall SteamAPI_ISteamMatchmaking_RequestLobbyList(SgISteamMatchmaking *self) {
    (void)self;
    FkUser *u = &W->users[me];
    u->n_found = 0;
    for (int i = 0; i < FK_LOBBIES && u->n_found < FK_FOUND; ++i) {
        FkLobby *l = &W->lobbies[i];
        if (!l->id || !l->joinable || (l->type != SG_LOBBY_PUBLIC && l->type != SG_LOBBY_INVISIBLE)) continue;
        if (u->slots && l->max - l->n < u->slots) continue;
        bool ok = true;
        for (int f = 0; f < u->n_filters && ok; ++f) {
            FkKv *kv = kv_of(l, 0, u->filters[f].key, false);
            const char *have = kv ? kv->value : "";
            if (u->filters[f].numeric) ok = compare(strtoll(have, NULL, 10), u->filters[f].number, u->filters[f].cmp);
            else ok = u->filters[f].cmp == SG_CMP_NOT_EQUAL ? strcmp(have, u->filters[f].value) != 0 : strcmp(have, u->filters[f].value) == 0;
        }
        if (ok && (!u->max_results || u->n_found < u->max_results)) u->found[u->n_found++] = l->id;
    }
    u->n_filters = u->slots = u->max_results = 0;
    SgLobbyMatchList r = { (uint32_t)u->n_found };
    return answer(SG_CB_LOBBY_MATCH_LIST, &r, (int32_t)sizeof r);
}

static void add_filter(const char *key, const char *value, int32_t number, int32_t cmp, bool numeric) {
    FkUser *u = &W->users[me];
    if (u->n_filters == 16) return;
    snprintf(u->filters[u->n_filters].key, sizeof u->filters[0].key, "%s", key);
    snprintf(u->filters[u->n_filters].value, sizeof u->filters[0].value, "%s", value ? value : "");
    u->filters[u->n_filters].number = number;
    u->filters[u->n_filters].cmp = cmp;
    u->filters[u->n_filters].numeric = numeric;
    u->n_filters++;
}

FK_API void SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter(SgISteamMatchmaking *self, const char *key, const char *value, int32_t cmp) { (void)self; add_filter(key, value, 0, cmp, false); }
FK_API void SteamAPI_ISteamMatchmaking_AddRequestLobbyListNumericalFilter(SgISteamMatchmaking *self, const char *key, int32_t value, int32_t cmp) { (void)self; add_filter(key, NULL, value, cmp, true); }
FK_API void SteamAPI_ISteamMatchmaking_AddRequestLobbyListFilterSlotsAvailable(SgISteamMatchmaking *self, int32_t slots) { (void)self; W->users[me].slots = slots; }
FK_API void SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter(SgISteamMatchmaking *self, int32_t distance) { (void)self; (void)distance; }
FK_API void SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter(SgISteamMatchmaking *self, int32_t max_results) { (void)self; W->users[me].max_results = max_results; }

FK_API uint64_t SteamAPI_ISteamMatchmaking_GetLobbyByIndex(SgISteamMatchmaking *self, int32_t index) {
    (void)self;
    FkUser *u = &W->users[me];
    return index >= 0 && index < u->n_found ? u->found[index] : 0;
}

FK_API const char *SteamAPI_ISteamMatchmaking_GetLobbyData(SgISteamMatchmaking *self, uint64_t lobby, const char *key) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    FkKv *kv = l ? kv_of(l, 0, key, false) : NULL;
    return kv ? kv->value : "";
}

FK_API bool SteamAPI_ISteamMatchmaking_SetLobbyData(SgISteamMatchmaking *self, uint64_t lobby, const char *key, const char *value) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    if (!l || l->owner != W->users[me].account) return false;
    kv_set(l, 0, key, value, strlen(value));
    SgLobbyDataUpdate u = { l->id, l->id, 1 };
    tell_members(l, SG_CB_LOBBY_DATA_UPDATE, &u, (int32_t)sizeof u, 0);
    return true;
}

FK_API const char *SteamAPI_ISteamMatchmaking_GetLobbyMemberData(SgISteamMatchmaking *self, uint64_t lobby, uint64_t user, const char *key) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    // Members only, as Steam does it.
    if (!l || !in_lobby(l, W->users[me].account)) return "";
    FkKv *kv = kv_of(l, user, key, false);
    return kv ? kv->value : "";
}

FK_API void SteamAPI_ISteamMatchmaking_SetLobbyMemberData(SgISteamMatchmaking *self, uint64_t lobby, const char *key, const char *value) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    uint64_t account = W->users[me].account;
    if (!l || !in_lobby(l, account)) return;
    kv_set(l, account, key, value, strlen(value));
    SgLobbyDataUpdate u = { l->id, account, 1 };
    tell_members(l, SG_CB_LOBBY_DATA_UPDATE, &u, (int32_t)sizeof u, 0);
}

FK_API int32_t SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(SgISteamMatchmaking *self, uint64_t lobby) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    return l && in_lobby(l, W->users[me].account) ? l->n : 0;
}

FK_API uint64_t SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(SgISteamMatchmaking *self, uint64_t lobby, int32_t index) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    return l && in_lobby(l, W->users[me].account) && index >= 0 && index < l->n ? l->members[index] : 0;
}

FK_API uint64_t SteamAPI_ISteamMatchmaking_GetLobbyOwner(SgISteamMatchmaking *self, uint64_t lobby) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    return l && in_lobby(l, W->users[me].account) ? l->owner : 0;
}

FK_API bool SteamAPI_ISteamMatchmaking_SetLobbyJoinable(SgISteamMatchmaking *self, uint64_t lobby, bool joinable) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    if (!l || l->owner != W->users[me].account) return false;
    l->joinable = joinable;
    return true;
}

FK_API bool SteamAPI_ISteamMatchmaking_SetLobbyType(SgISteamMatchmaking *self, uint64_t lobby, int32_t type) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    if (!l || l->owner != W->users[me].account) return false;
    l->type = type;
    return true;
}

FK_API int32_t SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit(SgISteamMatchmaking *self, uint64_t lobby) {
    (void)self;
    FkLobby *l = lobby_of(lobby);
    return l ? l->max : 0;
}

FK_API SgHSteamListenSocket SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P(SgISteamNetworkingSockets *self, int32_t virtual_port, int32_t n_options, const void *options) {
    (void)self; (void)n_options; (void)options;
    FkUser *u = &W->users[me];
    u->listen_port = virtual_port;
    u->listen = W->next_handle++;
    return u->listen;
}

FK_API SgHSteamNetConnection SteamAPI_ISteamNetworkingSockets_ConnectP2P(SgISteamNetworkingSockets *self, const SgNetworkingIdentity *remote, int32_t virtual_port, int32_t n_options, const void *options) {
    (void)self; (void)n_options; (void)options;
    if (remote->type != SG_IDENTITY_STEAMID) return 0;
    int32_t mine = conn_new(me, remote->value.steam_id, 0);
    if (mine < 0) return 0;
    int32_t host = user_of(remote->value.steam_id);
    if (host < 0 || W->users[host].listen_port != virtual_port) {
        W->conns[mine].state = SG_CONN_PROBLEM_DETECTED_LOCALLY;
        tell_state(mine, SG_CONN_CONNECTING);
        return W->conns[mine].handle;
    }
    int32_t theirs = conn_new(host, W->users[me].account, W->users[host].listen);
    if (theirs < 0) {
        conn_drop(&W->conns[mine]);
        return 0;
    }
    W->conns[mine].peer = theirs;
    W->conns[theirs].peer = mine;
    tell_state(theirs, SG_CONN_NONE);
    return W->conns[mine].handle;
}

FK_API int32_t SteamAPI_ISteamNetworkingSockets_AcceptConnection(SgISteamNetworkingSockets *self, SgHSteamNetConnection conn) {
    (void)self;
    FkConn *c = conn_of(conn);
    if (!c || c->state != SG_CONN_CONNECTING || c->peer < 0) return 2;
    FkConn *p = &W->conns[c->peer];
    c->state = p->state = SG_CONN_CONNECTED;
    tell_state((int32_t)(p - W->conns), SG_CONN_CONNECTING);
    tell_state((int32_t)(c - W->conns), SG_CONN_CONNECTING);
    return SG_RESULT_OK;
}

FK_API bool SteamAPI_ISteamNetworkingSockets_CloseConnection(SgISteamNetworkingSockets *self, SgHSteamNetConnection conn, int32_t reason, const char *debug, bool linger) {
    (void)self; (void)reason; (void)debug; (void)linger;
    FkConn *c = conn_of(conn);
    if (!c) return false;
    conn_close((int32_t)(c - W->conns));
    return true;
}

FK_API bool SteamAPI_ISteamNetworkingSockets_CloseListenSocket(SgISteamNetworkingSockets *self, SgHSteamListenSocket socket) {
    (void)self;
    FkUser *u = &W->users[me];
    if (u->listen != socket) return false;
    u->listen = 0;
    u->listen_port = -1;
    return true;
}

static FkMsg *message(const void *data, uint32_t size, int32_t flags) {
    FkMsg *m = malloc(sizeof *m + size);
    m->next = NULL;
    m->flags = flags & SG_SEND_RELIABLE;
    m->size = size;
    memcpy(m->data, data, size);
    return m;
}

static void enqueue(FkConn *p, FkMsg *m) {
    if (p->tail) p->tail->next = m;
    else p->head = m;
    p->tail = m;
}

FK_API int32_t SteamAPI_ISteamNetworkingSockets_SendMessageToConnection(SgISteamNetworkingSockets *self, SgHSteamNetConnection conn, const void *data, uint32_t size, int32_t flags, int64_t *message_number) {
    (void)self; (void)message_number;
    FkConn *c = conn_of(conn);
    if (!c || c->state != SG_CONN_CONNECTED || c->peer < 0) return 3; // NoConnection
    if (size > SG_MAX_MESSAGE_SEND) return 8; // InvalidParam
    FkConn *p = &W->conns[c->peer];
    FkUser *u = &W->users[me];
    u->sent += 1;
    if (u->lose_reliable && (flags & SG_SEND_RELIABLE)) return SG_RESULT_OK;
    if (u->mangle_every && u->sent % u->mangle_every == 0) size = size ? 1u : 0u;
    FkMsg *m = message(data, size, flags);
    if (u->shuffle && !(flags & SG_SEND_RELIABLE)) {
        // Twice, and ahead of the unreliable message before it if that one still waits: what Steam allows.
        enqueue(p, message(data, size, flags));
        // The message just before the copy, and the one before that.
        FkMsg *prev = NULL, *prev_of_prev = NULL;
        for (FkMsg *q = p->head, *b = NULL; q && q != p->tail; b = q, q = q->next) {
            prev = q;
            prev_of_prev = b;
        }
        if (prev && !(prev->flags & SG_SEND_RELIABLE)) {
            // ... -> prev -> copy  becomes  ... -> m -> prev -> copy
            m->next = prev;
            if (prev_of_prev) prev_of_prev->next = m;
            else p->head = m;
            return SG_RESULT_OK;
        }
        // Nothing to pass: the original goes after its copy.
    }
    enqueue(p, m);
    return SG_RESULT_OK;
}

static void release_message(SgNetworkingMessage *m) {
    free(m->data);
    free(m);
}

FK_API int32_t SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnConnection(SgISteamNetworkingSockets *self, SgHSteamNetConnection conn, SgNetworkingMessage **out, int32_t max_messages) {
    (void)self;
    FkConn *c = conn_of(conn);
    if (!c) return -1;
    int32_t n = 0;
    while (n < max_messages && c->head) {
        FkMsg *m = c->head;
        c->head = m->next;
        if (!c->head) c->tail = NULL;
        SgNetworkingMessage *msg = calloc(1, sizeof *msg);
        msg->data = malloc(m->size ? m->size : 1);
        memcpy(msg->data, m->data, m->size);
        msg->size = (int32_t)m->size;
        msg->conn = conn;
        msg->flags = m->flags;
        msg->release = release_message;
        out[n++] = msg;
        free(m);
    }
    return n;
}

FK_API bool SteamAPI_ISteamNetworkingSockets_GetConnectionInfo(SgISteamNetworkingSockets *self, SgHSteamNetConnection conn, SgConnectionInfo *info) {
    (void)self;
    FkConn *c = conn_of(conn);
    if (!c) return false;
    memset(info, 0, sizeof *info);
    info->remote.type = SG_IDENTITY_STEAMID;
    info->remote.size = 8;
    info->remote.value.steam_id = c->remote;
    info->state = c->state;
    info->listen_socket = c->listen;
    return true;
}

FK_API int32_t SteamAPI_ISteamNetworkingSockets_GetConnectionRealTimeStatus(SgISteamNetworkingSockets *self, SgHSteamNetConnection conn, SgRealTimeStatus *status, int32_t n_lanes, void *lanes) {
    (void)self; (void)n_lanes; (void)lanes;
    FkConn *c = conn_of(conn);
    if (!c) return 3;
    memset(status, 0, sizeof *status);
    status->state = c->state;
    status->ping_ms = 42;
    status->quality_local = status->quality_remote = 1.0f;
    return SG_RESULT_OK;
}

FK_API void SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess(SgISteamNetworkingUtils *self) { (void)self; W->users[me].relay_inits++; }

FK_API void SteamAPI_SteamNetworkingMessage_t_Release(SgNetworkingMessage *self) {
    if (self && self->release) self->release(self);
}
