#pragma once
#include <stddef.h>
#include <stdint.h>

// The structs match their namesakes in packages/steam/src/ffi.blood field for field. Every string that crosses here is
// (pointer, length); nothing is kept that Blood passed in.

// How sausage_steam_open ended.
enum {
    SG_OPEN_OK,
    SG_OPEN_NO_LIBRARY,       // no libsteam_api where it was looked for
    SG_OPEN_OLD_LIBRARY,      // a libsteam_api from another SDK: a pinned symbol is missing
    SG_OPEN_NO_CLIENT,        // the Steam client is not running, or not signed in to an account that owns the app
    SG_OPEN_VERSION_MISMATCH, // the client is older than the library
    SG_OPEN_FAILED,           // Steam said no for another reason
    SG_OPEN_BAD_PATH,
    SG_OPEN_ALREADY,          // this library already has an open session: Steam's state is one per process
};

typedef struct SgSteamOpened {
    uint64_t handle;  // 0 unless outcome is SG_OPEN_OK
    uint32_t outcome; // SG_OPEN_*
    uint32_t why_len; // bytes written to `why`
} SgSteamOpened;

typedef struct SgSteamStatus {
    uint64_t account;  // the signed-in Steam ID
    uint32_t app_id;
    uint32_t logged_on; // 0 while Steam's servers are out of reach
    uint32_t overlay;   // the overlay can open
    uint32_t relay;     // a relay socket or connection is open
    uint32_t dropped;   // events the game had not taken when the queue was full, dropped (least needed first)
    uint32_t pad;
} SgSteamStatus;

// Where the game runs, as Steam has it now (ADR 0073).
typedef struct SgSteamHost {
    uint32_t steam_deck;
    uint32_t big_picture;
    uint32_t overlay_open; // the overlay is over the game and has the input
} SgSteamHost;

// The box that is typed into, in pixels of the window.
typedef struct SgSteamRect { float x, y, w, h; } SgSteamRect;

enum {
    SG_EV_NONE,
    SG_EV_LOBBY_CREATED, // request, ok, lobby
    SG_EV_LOBBY_ENTERED, // request, ok, lobby, code = EChatRoomEnterResponse: only the answer to a join (see on_callback)
    SG_EV_LOBBIES_FOUND, // request, ok, count ids
    SG_EV_LOBBY_DATA,    // lobby, account (0 for the lobby's own data)
    SG_EV_MEMBER_JOINED, // lobby, account
    SG_EV_MEMBER_LEFT,   // lobby, account, code = how (SG_MEMBER_*)
    SG_EV_JOIN_LOBBY,    // lobby, account = the friend
    SG_EV_JOIN_CONNECT,  // account = the friend, text = their connect string, unchecked
    SG_EV_SERVERS,       // ok: Steam's servers came back (1) or went (0)
};

typedef struct SgSteamEvent {
    uint32_t kind; // SG_EV_*
    uint32_t ok;
    uint64_t request;
    uint64_t lobby;
    uint64_t account;
    uint32_t count; // ids written, or text bytes written
    uint32_t code;
} SgSteamEvent;

// Awards and stats (ADR 0094). The counts only rise: they are how often StoreStats was answered.
typedef struct SgSteamStats {
    uint64_t account;
    uint32_t sent;
    uint32_t failed;
    uint32_t refused; // kept, but for stats that broke a rule: Steam put its own values back
    uint32_t pad;
} SgSteamStats;

enum { SG_CLOUD_IDLE, SG_CLOUD_WRITING, SG_CLOUD_WRITTEN, SG_CLOUD_WRITE_FAILED };

typedef struct SgSteamCloud {
    uint64_t account;
    uint64_t total, available; // bytes of the player's quota for this app
    uint32_t account_on, app_on; // the player's two switches
    uint32_t changes; // how often Steam said that files changed from outside while the game runs
    uint32_t write;   // SG_CLOUD_*: the last write
    uint32_t write_result; // its EResult; 0 when the call itself failed
    uint32_t pad;
} SgSteamCloud;

typedef struct SgCloudFile {
    uint32_t name_at, name_len; // in the text beside
    uint32_t bytes;
    uint32_t pad;
} SgCloudFile;

// One lobby filter. Its key and value are at `*_at` in the text passed beside them.
typedef struct SgLobbyFilter {
    uint32_t key_at, key_len;
    uint32_t value_at, value_len;
    int32_t number;
    int32_t compare; // ELobbyComparison
    uint32_t numeric;
    uint32_t pad;
} SgLobbyFilter;

// As packages/net's SgNetPoll.
typedef struct SgRelayPoll {
    uint32_t kind; // 0 none, 1 connected, 2 disconnected, 3 packet
    uint32_t peer_id;
    uint32_t channel;
    uint32_t length;
} SgRelayPoll;

typedef struct SgRelayStats {
    uint32_t listening;  // 1 for a host, 0 for a guest
    uint32_t peers;
    uint32_t max_peers;
    uint32_t channels;
    uint64_t bytes_sent, bytes_received;
    uint32_t packets_sent, packets_received;
    uint32_t failed_sends; // to nobody, on a channel there is not, too big, or refused by Steam
    uint32_t refused;      // connections closed unheard: a refused account, not a member in time, or no room
    uint32_t malformed;    // messages dropped because their header was wrong
    uint32_t late;         // unreliable messages dropped as ENet drops them: late, twice, or after a newer reliable one
    uint32_t dropped;      // messages lost here: no memory, or an unreliable one with no room to wait
    uint32_t queued;       // events and messages waiting for the game's poll
    uint64_t queued_bytes; // bytes of messages waiting, also those held for order
} SgRelayStats;

typedef struct SgRelayPeer {
    uint32_t peer_id;
    uint32_t ping_ms;
    uint64_t account;
    float quality; // share of packets delivered, 0..1, as Steam measures it locally
    uint32_t pending_reliable;
} SgRelayPeer;

uint64_t sausage_steam_open(const uint8_t *path, size_t path_len, uint32_t app_id, SgSteamOpened *out, size_t out_len, uint8_t *why, size_t why_len);
void sausage_steam_close(uint64_t s);
void sausage_steam_status(uint64_t s, SgSteamStatus *out, size_t out_len);

// Runs Steam's callbacks first, as a game may ask for nothing else.
void sausage_steam_host(uint64_t s, SgSteamHost *out, size_t out_len);

// Text input is on or off, told as often as one likes. On a Steam Deck and in Big Picture, Steam's keyboard comes when it goes
// on, and once the player sent it away, when another box is typed into. Returns 1 while it is there.
uint32_t sausage_steam_keyboard(uint64_t s, uint32_t on, const SgSteamRect *area, size_t area_len);

// Runs Steam's callbacks if nothing is waiting, then hands over the oldest event. Returns 1 for an event, 0 for none.
uint32_t sausage_steam_next(uint64_t s, SgSteamEvent *out, size_t out_len, uint64_t *ids, size_t ids_len, uint8_t *text, size_t text_len);

// Each returns the request id an event answers later, or 0 when Steam refused at once.
uint64_t sausage_steam_create_lobby(uint64_t s, uint32_t kind, uint32_t max_members);
uint64_t sausage_steam_join_lobby(uint64_t s, uint64_t lobby);
uint64_t sausage_steam_find_lobbies(uint64_t s, const SgLobbyFilter *filters, size_t n_filters, const uint8_t *text, size_t text_len, uint32_t slots, uint32_t max_results, uint32_t distance);

void sausage_steam_leave_lobby(uint64_t s, uint64_t lobby);
// Copy a value out; returns its whole length, which may be more than was written.
uint64_t sausage_steam_lobby_data(uint64_t s, uint64_t lobby, const uint8_t *key, size_t key_len, uint8_t *out, size_t out_len);
uint32_t sausage_steam_set_lobby_data(uint64_t s, uint64_t lobby, const uint8_t *key, size_t key_len, const uint8_t *value, size_t value_len);
uint64_t sausage_steam_member_data(uint64_t s, uint64_t lobby, uint64_t member, const uint8_t *key, size_t key_len, uint8_t *out, size_t out_len);
uint32_t sausage_steam_set_member_data(uint64_t s, uint64_t lobby, const uint8_t *key, size_t key_len, const uint8_t *value, size_t value_len);
uint32_t sausage_steam_members(uint64_t s, uint64_t lobby, uint64_t *out, size_t out_len);
uint64_t sausage_steam_lobby_owner(uint64_t s, uint64_t lobby);
uint32_t sausage_steam_member_limit(uint64_t s, uint64_t lobby);
uint32_t sausage_steam_set_joinable(uint64_t s, uint64_t lobby, uint32_t joinable);
uint32_t sausage_steam_set_lobby_kind(uint64_t s, uint64_t lobby, uint32_t kind);
uint32_t sausage_steam_invite(uint64_t s, uint64_t lobby);
uint32_t sausage_steam_set_presence(uint64_t s, const uint8_t *key, size_t key_len, const uint8_t *value, size_t value_len);
void sausage_steam_clear_presence(uint64_t s);
uint64_t sausage_steam_name_of(uint64_t s, uint64_t account, uint8_t *out, size_t out_len);

// The session's one relay: a host listens on a virtual port, a guest dials a host's account. 0 on success, else why.
uint32_t sausage_steam_listen(uint64_t s, int32_t port, uint32_t channels, uint32_t max_peers, uint64_t lobby, uint32_t member_wait_ms);
uint32_t sausage_steam_dial(uint64_t s, uint64_t host, int32_t port, uint32_t channels);
void sausage_steam_hang_up(uint64_t s);
void sausage_steam_relay_poll(uint64_t s, SgRelayPoll *out, size_t out_len);
uint64_t sausage_steam_relay_take(uint64_t s, uint8_t *out, size_t out_len);
// `how` is SG_RELAY_UNRELIABLE and so on; at most SG_RELAY_UNORDERED_MAX bytes go unordered.
enum { SG_RELAY_UNRELIABLE, SG_RELAY_RELIABLE, SG_RELAY_UNORDERED };
enum { SG_RELAY_UNORDERED_MAX = 1348 }; // platform.MAX_UNORDERED
void sausage_steam_relay_send(uint64_t s, uint32_t peer_id, uint32_t channel, const uint8_t *data, size_t len, uint32_t how);
// Ends one connection, without refusing its account. The game is told as Disconnected.
void sausage_steam_relay_drop(uint64_t s, uint32_t peer_id);
void sausage_steam_relay_stats(uint64_t s, SgRelayStats *out, size_t out_len);
uint32_t sausage_steam_relay_peers(uint64_t s, SgRelayPeer *out, size_t out_len);
// Closes every connection of `account` and refuses it from now on. Returns the peers closed.
uint32_t sausage_steam_kick(uint64_t s, uint64_t account);
uint32_t sausage_steam_refused(uint64_t s, uint64_t account);
uint64_t sausage_steam_account_of(uint64_t s, uint32_t peer_id);

// The language that the player chose for this game in Steam, by Steam's name for it, as "french". Returns the whole length; 0 when
// the library or Steam does not say.
uint64_t sausage_steam_game_language(uint64_t s, uint8_t *out, size_t out_len);

// Queues a join request as if Steam had sent one: for `+connect_lobby` among the program's arguments.
void sausage_steam_ask_join(uint64_t s, uint64_t lobby);

// Runs Steam's callbacks first.
void sausage_steam_stats(uint64_t s, SgSteamStats *out, size_t out_len);
// 0 for a name that Steam does not know (yet), 1 for a locked achievement, 2 for an unlocked one.
uint32_t sausage_steam_award(uint64_t s, const uint8_t *name, size_t name_len);
uint32_t sausage_steam_unlock(uint64_t s, const uint8_t *name, size_t name_len);
// 0 for a stat that Steam does not have, or has as the other kind.
uint32_t sausage_steam_stat(uint64_t s, const uint8_t *name, size_t name_len, uint32_t decimal, double *out, size_t out_len);
uint32_t sausage_steam_set_stat(uint64_t s, const uint8_t *name, size_t name_len, uint32_t decimal, double value);
// 0 when Steam refused at once; else one of the counts rises later.
uint32_t sausage_steam_send_stats(uint64_t s);

// Runs Steam's callbacks first.
void sausage_steam_cloud(uint64_t s, SgSteamCloud *out, size_t out_len);
// Returns how many files were written.
uint64_t sausage_steam_cloud_files(uint64_t s, SgCloudFile *out, size_t out_len, uint8_t *names, size_t names_len);
// A file's size, or -1.
int64_t sausage_steam_cloud_size(uint64_t s, const uint8_t *name, size_t name_len);
// Reads the whole file, from Steam's copy on this disk. Returns the bytes read; 0 when it does not fit.
uint64_t sausage_steam_cloud_read(uint64_t s, const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len);
// Begins the session's one write; `write` in the status has its end.
uint32_t sausage_steam_cloud_write(uint64_t s, const uint8_t *name, size_t name_len, const uint8_t *data, size_t len);
uint32_t sausage_steam_cloud_delete(uint64_t s, const uint8_t *name, size_t name_len);

// DLC and the Workshop (ADR 0089). Either may be missing alone, when the library or the client lacks it.
typedef struct SgSteamContent {
    uint32_t dlc, workshop;     // 1 when it is there
    uint32_t dlc_why_len, workshop_why_len; // in `why`, one after the other: what is missing
    uint32_t dropped;  // events for which there was no room; one SG_CN_LOOK_AGAIN stands for all of them
    uint32_t foreign;  // events of other apps, which Steam sends to every game that runs
} SgSteamContent;

enum {
    SG_CN_NONE,
    SG_CN_DLC,           // app: it is installed now
    SG_CN_ITEM,          // item: installed or updated
    SG_CN_ITEM_RESULT,   // item, result: an EResult, 1 for a download that went well
    SG_CN_SUBSCRIPTIONS, // the player subscribed to an item, or left one
    SG_CN_LOOK_AGAIN,    // more happened than there was room for: ask about everything
};

typedef struct SgContentEvent {
    uint32_t kind; // SG_CN_*
    uint32_t app;
    uint64_t item;
    int32_t result;
    uint32_t pad;
} SgContentEvent;

typedef struct SgDlc {
    uint32_t app; // given; the rest is written
    uint32_t owned;
    uint32_t installed;
    uint32_t downloading;
    uint64_t done, total; // while it downloads
} SgDlc;

typedef struct SgWorkshopItem {
    uint64_t id;
    uint64_t bytes;       // on the disk, once it is there
    uint64_t done, total; // while it downloads
    uint32_t state;       // SG_ITEM_* of steam_flat.h, as Steam has them
    uint32_t stamp;       // seconds since 1970 of its last update; 0 while it is not there
} SgWorkshopItem;

void sausage_steam_content(uint64_t s, SgSteamContent *out, size_t out_len, uint8_t *why, size_t why_len);
// Runs Steam's callbacks if nothing is waiting, then hands over the oldest event. Returns 1 for an event, 0 for none.
uint32_t sausage_steam_content_next(uint64_t s, SgContentEvent *out, size_t out_len);
// Fills in each of `dlcs`. All zero without DLC.
void sausage_steam_dlcs(uint64_t s, SgDlc *dlcs, size_t n);
// Asks Steam to download and install it. Steam says how it goes: this says only whether it was asked.
uint32_t sausage_steam_install_dlc(uint64_t s, uint32_t app);
// The items that the player subscribed to, without those they turned off. Returns how many there are, which may be more than fit.
uint32_t sausage_steam_items(uint64_t s, SgWorkshopItem *out, size_t out_len);
// Where an installed item is; returns the whole length, 0 while it is not to be read. A legacy item's is the file itself.
uint64_t sausage_steam_item_folder(uint64_t s, uint64_t item, uint8_t *out, size_t out_len);
// Asks for the newest version. 0 when Steam refused at once, as when it is offline.
uint32_t sausage_steam_download_item(uint64_t s, uint64_t item);
