#pragma once
/*
 * The few parts of Steamworks' flat C API that packages/steam uses, declared here without Valve's headers (ADR 0068).
 * The SDK may not be redistributed, so none of its files are in this repository; libsteam_api is loaded at run time.
 *
 * Pinned to Steamworks SDK 1.65, whose flat accessors carry these interface versions in their names:
 *   SteamUser023, SteamFriends018, SteamUtils011, SteamMatchMaking009, SteamNetworkingSockets013, SteamNetworkingUtils004,
 *   STEAMUSERSTATS_INTERFACE_VERSION013, STEAMREMOTESTORAGE_INTERFACE_VERSION016.
 * A library from another SDK lacks one of the accessors below, and is refused by name before anything is called.
 *
 * Sources, all public:
 *   [D] Steamworks documentation, partner.steamgames.com/doc/api/{steam_api,ISteamMatchmaking,ISteamFriends,
 *       ISteamNetworkingSockets,ISteamNetworkingUtils,ISteamUser,ISteamUtils,ISteamUserStats,ISteamRemoteStorage}: functions, enums, limits, behaviour.
 *   [G] ValveSoftware/GameNetworkingSockets (BSD-3-Clause), include/steam/steamnetworkingtypes.h and
 *       isteamnetworkingsockets.h: the networking structs, the send flags, and the packing rule below.
 *   [R] Noxime/steamworks-rs (MIT / Apache-2.0) at eca4e34, steamworks-sys/src/{linux,windows,macos}_bindings.rs,
 *       generated from SDK 1.65: the flat signatures, callback ids, enum values, and every size and offset asserted here.
 *
 * DLC and the Workshop (ADR 0089, slice 5) come from [D] alone: partner.steamgames.com/doc/api/{ISteamApps,ISteamUGC},
 * doc/store/application/dlc and doc/features/workshop/implementation. What [D] does not say, the check with the real SDK 1.65
 * confirmed: the callback ids, how their structs are packed, and the interface versions (ISteamApps 9, ISteamUGC 21).
 * A library that lacks one of their functions still opens; it only has no DLC, or no Workshop. GetCurrentGameLanguage is the same.
 *
 * Valve packs callback structs to 4 bytes on Linux and macOS and to 8 on Windows (VALVE_CALLBACK_PACK_SMALL / _LARGE,
 * [G] steamnetworkingtypes.h). The asserts hold each struct to the sizes [R] gives for each platform. Only 64-bit
 * targets are supported.
 *
 * Compared with the headers of SDK 1.65 on Linux and Windows, 2026-12-26. After a change here, or for a newer SDK, run
 * `bun tools/steam_sdk_check.ts <sdk>` (packages/steam/check/sdk_check.cpp), which compares each declaration with the SDK's own.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if UINTPTR_MAX != 0xffffffffffffffffu
#error "packages/steam supports 64-bit targets only"
#endif

#if defined(_WIN32)
#define SG_PACK_CALLBACKS _Pragma("pack(push, 8)")
#else
#define SG_PACK_CALLBACKS _Pragma("pack(push, 4)")
#endif
#define SG_PACK_TIGHT _Pragma("pack(push, 1)")
#define SG_PACK_END _Pragma("pack(pop)")

#ifdef __cplusplus
#define SG_STATIC_ASSERT static_assert
#else
#define SG_STATIC_ASSERT _Static_assert
#endif

/* Plain handles and ids [R]. Enums are ints in the C ABI. */
typedef int32_t SgHSteamPipe;
typedef int32_t SgHSteamUser;
typedef uint64_t SgSteamAPICall;   /* 0 is k_uAPICallInvalid */
typedef uint32_t SgHSteamNetConnection; /* 0 is k_HSteamNetConnection_Invalid */
typedef uint32_t SgHSteamListenSocket;  /* 0 is k_HSteamListenSocket_Invalid */

/* ESteamAPIInitResult [R] (SDK 1.58 and later). SteamErrMsg is char[1024] [R]. */
enum { SG_INIT_OK = 0, SG_INIT_FAILED_GENERIC = 1, SG_INIT_NO_STEAM_CLIENT = 2, SG_INIT_VERSION_MISMATCH = 3 };
#define SG_STEAM_ERR_MSG 1024

/* EResult: these are told apart, any other is a failure [D][R]. InvalidParam is a stat that breaks its rules, or a file that
 * is too big or whose name cannot be. */
enum { SG_RESULT_OK = 1, SG_RESULT_INVALID_PARAM = 8 };

/* ELobbyType [D][R] */
enum { SG_LOBBY_PRIVATE = 0, SG_LOBBY_FRIENDS_ONLY = 1, SG_LOBBY_PUBLIC = 2, SG_LOBBY_INVISIBLE = 3 };
/* ELobbyComparison [D][R] */
enum {
    SG_CMP_LESS_OR_EQUAL = -2, SG_CMP_LESS = -1, SG_CMP_EQUAL = 0, SG_CMP_GREATER = 1, SG_CMP_GREATER_OR_EQUAL = 2,
    SG_CMP_NOT_EQUAL = 3,
};
/* ELobbyDistanceFilter [D][R] */
enum { SG_DISTANCE_CLOSE = 0, SG_DISTANCE_DEFAULT = 1, SG_DISTANCE_FAR = 2, SG_DISTANCE_WORLDWIDE = 3 };
/* EChatRoomEnterResponse: Success [D][R] */
enum { SG_ENTER_SUCCESS = 1 };
/* EChatMemberStateChange flags [D][R] */
enum { SG_MEMBER_ENTERED = 1, SG_MEMBER_LEFT = 2, SG_MEMBER_DISCONNECTED = 4, SG_MEMBER_KICKED = 8, SG_MEMBER_BANNED = 16 };

/* Limits [D][R]: k_nMaxLobbyKeyLength, k_cubChatMetadataMax, k_cchMaxRichPresenceKeyLength,
 * k_cchMaxRichPresenceValueLength, k_cchPersonaNameMax; at most 250 members (CreateLobby [D]). */
#define SG_LOBBY_KEY_MAX 255
#define SG_LOBBY_VALUE_MAX 8192
#define SG_PRESENCE_KEY_MAX 64
#define SG_PRESENCE_VALUE_MAX 256
#define SG_PERSONA_NAME_MAX 128
#define SG_LOBBY_MEMBERS_MAX 250
/* k_cchStatNameMax, for achievements too; k_cchFilenameMax; k_unMaxCloudFileChunkSize, the most for one file [D][R]. */
#define SG_STAT_NAME_MAX 128
#define SG_CLOUD_NAME_MAX 260
#define SG_CLOUD_FILE_MAX (100 * 1024 * 1024)

/* ESteamNetworkingConnectionState [G][R] */
enum {
    SG_CONN_NONE = 0, SG_CONN_CONNECTING = 1, SG_CONN_FINDING_ROUTE = 2, SG_CONN_CONNECTED = 3,
    SG_CONN_CLOSED_BY_PEER = 4, SG_CONN_PROBLEM_DETECTED_LOCALLY = 5,
};
/* ESteamNetworkingIdentityType: SteamID [G][R] */
enum { SG_IDENTITY_STEAMID = 16 };
/* Send flags [G]; k_cbMaxSteamNetworkingSocketsMessageSizeSend [G]. */
enum { SG_SEND_UNRELIABLE = 0, SG_SEND_NO_NAGLE = 1, SG_SEND_NO_DELAY = 4, SG_SEND_RELIABLE = 8 };
#define SG_MAX_MESSAGE_SEND (512 * 1024)
/* ESteamNetConnectionEnd: the range an application's own reasons use [G]. */
enum { SG_END_APP_MIN = 1000 };

/* ESteamHardwareType [R]. SDK 1.65 has it in place of IsSteamRunningOnSteamDeck, which its flat API no longer exports. */
enum { SG_HARDWARE_NONE = 0, SG_HARDWARE_STEAM_DECK = 1, SG_HARDWARE_STEAM_MACHINE = 2, SG_HARDWARE_STEAM_FRAME = 3 };
/* EFloatingGamepadTextInputMode: one line, which Enter ends [D][R]. */
enum { SG_KEYBOARD_SINGLE_LINE = 0 };

/* Callback ids: k_iCallback of each struct [R]. */
enum {
    SG_CB_SERVERS_CONNECTED = 101,             /* SteamServersConnected_t */
    SG_CB_SERVERS_DISCONNECTED = 103,          /* SteamServersDisconnected_t */
    SG_CB_GAME_OVERLAY_ACTIVATED = 331,        /* GameOverlayActivated_t */
    SG_CB_GAME_LOBBY_JOIN_REQUESTED = 333,     /* GameLobbyJoinRequested_t */
    SG_CB_GAME_RICH_PRESENCE_JOIN_REQUESTED = 337, /* GameRichPresenceJoinRequested_t */
    SG_CB_LOBBY_ENTER = 504,                   /* LobbyEnter_t */
    SG_CB_LOBBY_DATA_UPDATE = 505,             /* LobbyDataUpdate_t */
    SG_CB_LOBBY_CHAT_UPDATE = 506,             /* LobbyChatUpdate_t */
    SG_CB_LOBBY_MATCH_LIST = 510,              /* LobbyMatchList_t */
    SG_CB_LOBBY_KICKED = 512,                  /* LobbyKicked_t (seen, not read) */
    SG_CB_LOBBY_CREATED = 513,                 /* LobbyCreated_t */
    SG_CB_FLOATING_KEYBOARD_DISMISSED = 738,   /* FloatingGamepadTextInputDismissed_t (seen, not read) */
    SG_CB_API_CALL_COMPLETED = 703,            /* SteamAPICallCompleted_t */
    SG_CB_USER_STATS_STORED = 1102,            /* UserStatsStored_t */
    SG_CB_DLC_INSTALLED = 1005,                /* DlcInstalled_t */
    SG_CB_ITEM_INSTALLED = 3405,               /* ItemInstalled_t */
    SG_CB_ITEM_DOWNLOADED = 3406,              /* DownloadItemResult_t */
    SG_CB_SUBSCRIPTIONS_CHANGED = 3418,        /* UserSubscribedItemsListChanged_t */
    SG_CB_CONNECTION_STATUS_CHANGED = 1221,    /* SteamNetConnectionStatusChangedCallback_t */
    SG_CB_CLOUD_WRITE_DONE = 1331,             /* RemoteStorageFileWriteAsyncComplete_t */
    SG_CB_CLOUD_CHANGED = 1333,                /* RemoteStorageLocalFileChange_t: it has no fields */
};

/* EItemState, flags [D]. */
enum {
    SG_ITEM_SUBSCRIBED = 1, SG_ITEM_LEGACY = 2, SG_ITEM_INSTALLED = 4, SG_ITEM_NEEDS_UPDATE = 8, SG_ITEM_DOWNLOADING = 16,
    SG_ITEM_DOWNLOAD_PENDING = 32,
};

/* The versions of ISteamApps and ISteamUGC that are looked for. [D] names 008 and 015, and is behind the SDK with others, so the
 * one that the library has is taken: a function of the flat API belongs to the library that exports it. The check with the SDK
 * holds its versions to these ranges. */
enum { SG_APPS_VERSION_MIN = 8, SG_APPS_VERSION_MAX = 40, SG_UGC_VERSION_MIN = 15, SG_UGC_VERSION_MAX = 60 };
#define SG_APPS_ACCESSOR "SteamAPI_SteamApps_v%03u"
#define SG_UGC_ACCESSOR "SteamAPI_SteamUGC_v%03u"

SG_PACK_CALLBACKS

/* DlcInstalled_t [D]: 4. */
typedef struct SgDlcInstalled {
    uint32_t app;
} SgDlcInstalled;

/* ItemInstalled_t: its first two fields, which are all that [D] shows. The SDK has more after them. The place of `item` is
 * 4 / 8 by the packing rule. */
typedef struct SgItemInstalled {
    uint32_t app;
    uint64_t item;
} SgItemInstalled;

/* DownloadItemResult_t [D]: 16 / 24 by the packing rule. */
typedef struct SgItemDownloaded {
    uint32_t app;
    uint64_t item;
    int32_t result;
} SgItemDownloaded;

/* UserSubscribedItemsListChanged_t [D]: 4. */
typedef struct SgSubscriptionsChanged {
    uint32_t app;
} SgSubscriptionsChanged;

/* CallbackMsg_t [R]: 20 bytes on Linux/macOS, 24 on Windows. */
typedef struct SgCallbackMsg {
    SgHSteamUser user;
    int32_t callback;
    uint8_t *param;
    int32_t param_size;
} SgCallbackMsg;

/* GameOverlayActivated_t [R]: 12 on every platform. */
typedef struct SgGameOverlayActivated {
    uint8_t active; /* 1 when it came, 0 when it went */
    bool user_initiated;
    uint32_t app;
    uint32_t overlay_pid;
} SgGameOverlayActivated;
SG_STATIC_ASSERT(sizeof(SgGameOverlayActivated) == 12 && offsetof(SgGameOverlayActivated, app) == 4, "GameOverlayActivated_t");

/* SteamAPICallCompleted_t [R]: 16. */
typedef struct SgAPICallCompleted {
    SgSteamAPICall call;
    int32_t callback;
    uint32_t param_size;
} SgAPICallCompleted;

/* LobbyCreated_t [R]: 12 / 16. */
typedef struct SgLobbyCreated {
    int32_t result;
    uint64_t lobby;
} SgLobbyCreated;

/* LobbyEnter_t [R]: 20 / 24. */
typedef struct SgLobbyEnter {
    uint64_t lobby;
    uint32_t chat_permissions;
    bool locked;
    uint32_t response; /* EChatRoomEnterResponse */
} SgLobbyEnter;

/* LobbyDataUpdate_t [R]: 20 / 24. member == lobby when the lobby's own data changed. */
typedef struct SgLobbyDataUpdate {
    uint64_t lobby;
    uint64_t member;
    uint8_t success;
} SgLobbyDataUpdate;

/* LobbyChatUpdate_t [R]: 28 / 32. */
typedef struct SgLobbyChatUpdate {
    uint64_t lobby;
    uint64_t changed;
    uint64_t making_change;
    uint32_t state_change; /* SG_MEMBER_* */
} SgLobbyChatUpdate;

/* LobbyMatchList_t [R]: 4. */
typedef struct SgLobbyMatchList {
    uint32_t count;
} SgLobbyMatchList;

/* UserStatsStored_t [R]: 12 / 16. */
typedef struct SgUserStatsStored {
    uint64_t game; /* CGameID: the app id is in its low 24 bits */
    int32_t result;
} SgUserStatsStored;

/* RemoteStorageFileWriteAsyncComplete_t [R]: 4. */
typedef struct SgCloudWriteDone {
    int32_t result;
} SgCloudWriteDone;

/* SteamNetConnectionRealTimeStatus_t [G][R]: 120. */
typedef struct SgRealTimeStatus {
    int32_t state;
    int32_t ping_ms;
    float quality_local, quality_remote;
    float out_packets_per_s, out_bytes_per_s, in_packets_per_s, in_bytes_per_s;
    int32_t send_rate_bytes_per_s;
    int32_t pending_unreliable, pending_reliable, sent_unacked_reliable;
    int64_t queue_time_us;
    int32_t max_jitter_us;
    uint32_t reserved[15];
} SgRealTimeStatus;

SG_PACK_END

SG_PACK_TIGHT

/* GameLobbyJoinRequested_t [R]: 16 on every platform; CSteamID is packed to 1. */
typedef struct SgLobbyJoinRequested {
    uint64_t lobby;
    uint64_t friend_id;
} SgLobbyJoinRequested;

/* GameRichPresenceJoinRequested_t [R]: 264. The connect string comes from another player. */
typedef struct SgRichPresenceJoinRequested {
    uint64_t friend_id;
    char connect[256];
} SgRichPresenceJoinRequested;

/* SteamNetworkingIdentity [G][R]: 136, packed to 1. */
typedef struct SgNetworkingIdentity {
    int32_t type; /* SG_IDENTITY_* */
    int32_t size; /* of the value: 8 for a Steam ID */
    union {
        uint64_t steam_id;
        char raw[128];
    } value;
} SgNetworkingIdentity;

SG_PACK_END

SG_PACK_CALLBACKS

/* SteamNetConnectionInfo_t [G][R]: 696. */
typedef struct SgConnectionInfo {
    SgNetworkingIdentity remote;
    int64_t user_data;
    SgHSteamListenSocket listen_socket;
    uint8_t addr_remote[18]; /* SteamNetworkingIPAddr, packed to 1 */
    uint16_t pad1;
    uint32_t pop_remote, pop_relay;
    int32_t state; /* SG_CONN_* */
    int32_t end_reason;
    char end_debug[128];
    char description[128];
    int32_t flags;
    uint32_t reserved[63];
} SgConnectionInfo;

/* SteamNetConnectionStatusChangedCallback_t [R]: 704 / 712. */
typedef struct SgConnectionStatusChanged {
    SgHSteamNetConnection conn;
    SgConnectionInfo info;
    int32_t old_state;
} SgConnectionStatusChanged;

SG_PACK_END

/* SteamNetworkingMessage_t [G][R]: 216, natural alignment on every platform. Steam allocates it; only data and size
 * are read here, and Release frees it. */
typedef struct SgNetworkingMessage SgNetworkingMessage;
struct SgNetworkingMessage {
    void *data;
    int32_t size;
    SgHSteamNetConnection conn;
    SgNetworkingIdentity peer;
    int64_t conn_user_data;
    int64_t time_received_us;
    int64_t message_number;
    void (*free_data)(SgNetworkingMessage *);
    void (*release)(SgNetworkingMessage *);
    int32_t channel;
    int32_t flags;
    int64_t user_data;
    uint16_t lane;
    uint16_t pad1;
};

#if defined(_WIN32)
SG_STATIC_ASSERT(sizeof(SgCallbackMsg) == 24, "CallbackMsg_t");
SG_STATIC_ASSERT(offsetof(SgItemInstalled, item) == 8, "ItemInstalled_t");
SG_STATIC_ASSERT(sizeof(SgItemDownloaded) == 24 && offsetof(SgItemDownloaded, item) == 8 && offsetof(SgItemDownloaded, result) == 16, "DownloadItemResult_t");
SG_STATIC_ASSERT(sizeof(SgLobbyCreated) == 16 && offsetof(SgLobbyCreated, lobby) == 8, "LobbyCreated_t");
SG_STATIC_ASSERT(sizeof(SgLobbyEnter) == 24, "LobbyEnter_t");
SG_STATIC_ASSERT(sizeof(SgLobbyDataUpdate) == 24, "LobbyDataUpdate_t");
SG_STATIC_ASSERT(sizeof(SgLobbyChatUpdate) == 32, "LobbyChatUpdate_t");
SG_STATIC_ASSERT(sizeof(SgUserStatsStored) == 16, "UserStatsStored_t");
SG_STATIC_ASSERT(sizeof(SgConnectionStatusChanged) == 712 && offsetof(SgConnectionStatusChanged, info) == 8
    && offsetof(SgConnectionStatusChanged, old_state) == 704, "SteamNetConnectionStatusChangedCallback_t");
#else
SG_STATIC_ASSERT(sizeof(SgCallbackMsg) == 20, "CallbackMsg_t");
SG_STATIC_ASSERT(offsetof(SgItemInstalled, item) == 4, "ItemInstalled_t");
SG_STATIC_ASSERT(sizeof(SgItemDownloaded) == 16 && offsetof(SgItemDownloaded, item) == 4 && offsetof(SgItemDownloaded, result) == 12, "DownloadItemResult_t");
SG_STATIC_ASSERT(sizeof(SgLobbyCreated) == 12 && offsetof(SgLobbyCreated, lobby) == 4, "LobbyCreated_t");
SG_STATIC_ASSERT(sizeof(SgLobbyEnter) == 20, "LobbyEnter_t");
SG_STATIC_ASSERT(sizeof(SgLobbyDataUpdate) == 20, "LobbyDataUpdate_t");
SG_STATIC_ASSERT(sizeof(SgLobbyChatUpdate) == 28, "LobbyChatUpdate_t");
SG_STATIC_ASSERT(sizeof(SgUserStatsStored) == 12, "UserStatsStored_t");
SG_STATIC_ASSERT(sizeof(SgConnectionStatusChanged) == 704 && offsetof(SgConnectionStatusChanged, info) == 4
    && offsetof(SgConnectionStatusChanged, old_state) == 700, "SteamNetConnectionStatusChangedCallback_t");
#endif
SG_STATIC_ASSERT(offsetof(SgCallbackMsg, param) == 8 && offsetof(SgCallbackMsg, param_size) == 16, "CallbackMsg_t");
SG_STATIC_ASSERT(sizeof(SgAPICallCompleted) == 16 && offsetof(SgAPICallCompleted, param_size) == 12, "SteamAPICallCompleted_t");
SG_STATIC_ASSERT(offsetof(SgLobbyEnter, locked) == 12 && offsetof(SgLobbyEnter, response) == 16, "LobbyEnter_t");
SG_STATIC_ASSERT(offsetof(SgLobbyDataUpdate, success) == 16, "LobbyDataUpdate_t");
SG_STATIC_ASSERT(offsetof(SgLobbyChatUpdate, state_change) == 24, "LobbyChatUpdate_t");
SG_STATIC_ASSERT(sizeof(SgLobbyMatchList) == 4, "LobbyMatchList_t");
SG_STATIC_ASSERT(offsetof(SgUserStatsStored, result) == 8, "UserStatsStored_t");
SG_STATIC_ASSERT(sizeof(SgCloudWriteDone) == 4, "RemoteStorageFileWriteAsyncComplete_t");
SG_STATIC_ASSERT(sizeof(SgLobbyJoinRequested) == 16, "GameLobbyJoinRequested_t");
SG_STATIC_ASSERT(sizeof(SgRichPresenceJoinRequested) == 264, "GameRichPresenceJoinRequested_t");
SG_STATIC_ASSERT(sizeof(SgNetworkingIdentity) == 136, "SteamNetworkingIdentity");
SG_STATIC_ASSERT(sizeof(SgConnectionInfo) == 696 && offsetof(SgConnectionInfo, user_data) == 136
    && offsetof(SgConnectionInfo, listen_socket) == 144 && offsetof(SgConnectionInfo, state) == 176
    && offsetof(SgConnectionInfo, end_debug) == 184 && offsetof(SgConnectionInfo, reserved) == 444, "SteamNetConnectionInfo_t");
SG_STATIC_ASSERT(sizeof(SgRealTimeStatus) == 120 && offsetof(SgRealTimeStatus, queue_time_us) == 48
    && offsetof(SgRealTimeStatus, max_jitter_us) == 56, "SteamNetConnectionRealTimeStatus_t");
SG_STATIC_ASSERT(sizeof(SgNetworkingMessage) == 216 && offsetof(SgNetworkingMessage, size) == 8
    && offsetof(SgNetworkingMessage, peer) == 16 && offsetof(SgNetworkingMessage, conn_user_data) == 152
    && offsetof(SgNetworkingMessage, release) == 184 && offsetof(SgNetworkingMessage, lane) == 208, "SteamNetworkingMessage_t");

/*
 * The functions, as pointer types filled by name from the loaded library. Interfaces are opaque. `self` comes from
 * the pinned accessor. The flat API passes a CSteamID as a uint64 (uint64_steamid) and a C++ reference as a pointer.
 * Each line names the flat symbol; the signatures are from [R], their meaning from [D].
 */
typedef struct SgISteamUser SgISteamUser;
typedef struct SgISteamFriends SgISteamFriends;
typedef struct SgISteamUtils SgISteamUtils;
typedef struct SgISteamMatchmaking SgISteamMatchmaking;
typedef struct SgISteamNetworkingSockets SgISteamNetworkingSockets;
typedef struct SgISteamNetworkingUtils SgISteamNetworkingUtils;
typedef struct SgISteamUserStats SgISteamUserStats;
typedef struct SgISteamRemoteStorage SgISteamRemoteStorage;
typedef struct SgISteamApps SgISteamApps;
typedef struct SgISteamUGC SgISteamUGC;

#define SG_STEAM_FUNCTIONS(X) \
    X(int32_t, SteamAPI_InitFlat, (char *err_msg)) \
    X(void, SteamAPI_Shutdown, (void)) \
    X(SgHSteamPipe, SteamAPI_GetHSteamPipe, (void)) \
    X(void, SteamAPI_ManualDispatch_Init, (void)) \
    X(void, SteamAPI_ManualDispatch_RunFrame, (SgHSteamPipe pipe)) \
    X(bool, SteamAPI_ManualDispatch_GetNextCallback, (SgHSteamPipe pipe, SgCallbackMsg *msg)) \
    X(void, SteamAPI_ManualDispatch_FreeLastCallback, (SgHSteamPipe pipe)) \
    X(bool, SteamAPI_ManualDispatch_GetAPICallResult, (SgHSteamPipe pipe, SgSteamAPICall call, void *out, int32_t out_size, int32_t expected, bool *failed)) \
    X(SgISteamUser *, SteamAPI_SteamUser_v023, (void)) \
    X(SgISteamFriends *, SteamAPI_SteamFriends_v018, (void)) \
    X(SgISteamUtils *, SteamAPI_SteamUtils_v011, (void)) \
    X(SgISteamMatchmaking *, SteamAPI_SteamMatchmaking_v009, (void)) \
    X(SgISteamNetworkingSockets *, SteamAPI_SteamNetworkingSockets_SteamAPI_v013, (void)) \
    X(SgISteamNetworkingUtils *, SteamAPI_SteamNetworkingUtils_SteamAPI_v004, (void)) \
    X(uint64_t, SteamAPI_ISteamUser_GetSteamID, (SgISteamUser *self)) \
    X(bool, SteamAPI_ISteamUser_BLoggedOn, (SgISteamUser *self)) \
    X(const char *, SteamAPI_ISteamFriends_GetPersonaName, (SgISteamFriends *self)) \
    X(const char *, SteamAPI_ISteamFriends_GetFriendPersonaName, (SgISteamFriends *self, uint64_t user)) \
    X(bool, SteamAPI_ISteamFriends_SetRichPresence, (SgISteamFriends *self, const char *key, const char *value)) \
    X(void, SteamAPI_ISteamFriends_ClearRichPresence, (SgISteamFriends *self)) \
    X(void, SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog, (SgISteamFriends *self, uint64_t lobby)) \
    X(bool, SteamAPI_ISteamUtils_IsOverlayEnabled, (SgISteamUtils *self)) \
    X(uint32_t, SteamAPI_ISteamUtils_GetAppID, (SgISteamUtils *self)) \
    X(int32_t, SteamAPI_ISteamUtils_IsRunningOnSteamHardware, (SgISteamUtils *self)) \
    X(bool, SteamAPI_ISteamUtils_IsSteamInBigPictureMode, (SgISteamUtils *self)) \
    X(bool, SteamAPI_ISteamUtils_ShowFloatingGamepadTextInput, (SgISteamUtils *self, int32_t mode, int32_t x, int32_t y, int32_t width, int32_t height)) \
    X(bool, SteamAPI_ISteamUtils_DismissFloatingGamepadTextInput, (SgISteamUtils *self)) \
    X(SgSteamAPICall, SteamAPI_ISteamMatchmaking_CreateLobby, (SgISteamMatchmaking *self, int32_t type, int32_t max_members)) \
    X(SgSteamAPICall, SteamAPI_ISteamMatchmaking_JoinLobby, (SgISteamMatchmaking *self, uint64_t lobby)) \
    X(void, SteamAPI_ISteamMatchmaking_LeaveLobby, (SgISteamMatchmaking *self, uint64_t lobby)) \
    X(SgSteamAPICall, SteamAPI_ISteamMatchmaking_RequestLobbyList, (SgISteamMatchmaking *self)) \
    X(void, SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter, (SgISteamMatchmaking *self, const char *key, const char *value, int32_t cmp)) \
    X(void, SteamAPI_ISteamMatchmaking_AddRequestLobbyListNumericalFilter, (SgISteamMatchmaking *self, const char *key, int32_t value, int32_t cmp)) \
    X(void, SteamAPI_ISteamMatchmaking_AddRequestLobbyListFilterSlotsAvailable, (SgISteamMatchmaking *self, int32_t slots)) \
    X(void, SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter, (SgISteamMatchmaking *self, int32_t distance)) \
    X(void, SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter, (SgISteamMatchmaking *self, int32_t max_results)) \
    X(uint64_t, SteamAPI_ISteamMatchmaking_GetLobbyByIndex, (SgISteamMatchmaking *self, int32_t index)) \
    X(const char *, SteamAPI_ISteamMatchmaking_GetLobbyData, (SgISteamMatchmaking *self, uint64_t lobby, const char *key)) \
    X(bool, SteamAPI_ISteamMatchmaking_SetLobbyData, (SgISteamMatchmaking *self, uint64_t lobby, const char *key, const char *value)) \
    X(const char *, SteamAPI_ISteamMatchmaking_GetLobbyMemberData, (SgISteamMatchmaking *self, uint64_t lobby, uint64_t user, const char *key)) \
    X(void, SteamAPI_ISteamMatchmaking_SetLobbyMemberData, (SgISteamMatchmaking *self, uint64_t lobby, const char *key, const char *value)) \
    X(int32_t, SteamAPI_ISteamMatchmaking_GetNumLobbyMembers, (SgISteamMatchmaking *self, uint64_t lobby)) \
    X(uint64_t, SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex, (SgISteamMatchmaking *self, uint64_t lobby, int32_t index)) \
    X(uint64_t, SteamAPI_ISteamMatchmaking_GetLobbyOwner, (SgISteamMatchmaking *self, uint64_t lobby)) \
    X(bool, SteamAPI_ISteamMatchmaking_SetLobbyJoinable, (SgISteamMatchmaking *self, uint64_t lobby, bool joinable)) \
    X(bool, SteamAPI_ISteamMatchmaking_SetLobbyType, (SgISteamMatchmaking *self, uint64_t lobby, int32_t type)) \
    X(int32_t, SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit, (SgISteamMatchmaking *self, uint64_t lobby)) \
    X(SgHSteamListenSocket, SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P, (SgISteamNetworkingSockets *self, int32_t virtual_port, int32_t n_options, const void *options)) \
    X(SgHSteamNetConnection, SteamAPI_ISteamNetworkingSockets_ConnectP2P, (SgISteamNetworkingSockets *self, const SgNetworkingIdentity *remote, int32_t virtual_port, int32_t n_options, const void *options)) \
    X(int32_t, SteamAPI_ISteamNetworkingSockets_AcceptConnection, (SgISteamNetworkingSockets *self, SgHSteamNetConnection conn)) \
    X(bool, SteamAPI_ISteamNetworkingSockets_CloseConnection, (SgISteamNetworkingSockets *self, SgHSteamNetConnection conn, int32_t reason, const char *debug, bool linger)) \
    X(bool, SteamAPI_ISteamNetworkingSockets_CloseListenSocket, (SgISteamNetworkingSockets *self, SgHSteamListenSocket socket)) \
    X(int32_t, SteamAPI_ISteamNetworkingSockets_SendMessageToConnection, (SgISteamNetworkingSockets *self, SgHSteamNetConnection conn, const void *data, uint32_t size, int32_t flags, int64_t *message_number)) \
    X(int32_t, SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnConnection, (SgISteamNetworkingSockets *self, SgHSteamNetConnection conn, SgNetworkingMessage **out, int32_t max_messages)) \
    X(bool, SteamAPI_ISteamNetworkingSockets_GetConnectionInfo, (SgISteamNetworkingSockets *self, SgHSteamNetConnection conn, SgConnectionInfo *info)) \
    X(int32_t, SteamAPI_ISteamNetworkingSockets_GetConnectionRealTimeStatus, (SgISteamNetworkingSockets *self, SgHSteamNetConnection conn, SgRealTimeStatus *status, int32_t n_lanes, void *lanes)) \
    X(void, SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess, (SgISteamNetworkingUtils *self)) \
    X(void, SteamAPI_SteamNetworkingMessage_t_Release, (SgNetworkingMessage *self)) \
    X(SgISteamUserStats *, SteamAPI_SteamUserStats_v013, (void)) \
    X(SgISteamRemoteStorage *, SteamAPI_SteamRemoteStorage_v016, (void)) \
    X(bool, SteamAPI_ISteamUserStats_GetStatInt32, (SgISteamUserStats *self, const char *name, int32_t *out)) \
    X(bool, SteamAPI_ISteamUserStats_GetStatFloat, (SgISteamUserStats *self, const char *name, float *out)) \
    X(bool, SteamAPI_ISteamUserStats_SetStatInt32, (SgISteamUserStats *self, const char *name, int32_t value)) \
    X(bool, SteamAPI_ISteamUserStats_SetStatFloat, (SgISteamUserStats *self, const char *name, float value)) \
    X(bool, SteamAPI_ISteamUserStats_GetAchievement, (SgISteamUserStats *self, const char *name, bool *achieved)) \
    X(bool, SteamAPI_ISteamUserStats_SetAchievement, (SgISteamUserStats *self, const char *name)) \
    X(bool, SteamAPI_ISteamUserStats_StoreStats, (SgISteamUserStats *self)) \
    X(SgSteamAPICall, SteamAPI_ISteamRemoteStorage_FileWriteAsync, (SgISteamRemoteStorage *self, const char *file, const void *data, uint32_t size)) \
    X(int32_t, SteamAPI_ISteamRemoteStorage_FileRead, (SgISteamRemoteStorage *self, const char *file, void *out, int32_t size)) \
    X(bool, SteamAPI_ISteamRemoteStorage_FileDelete, (SgISteamRemoteStorage *self, const char *file)) \
    X(bool, SteamAPI_ISteamRemoteStorage_FileExists, (SgISteamRemoteStorage *self, const char *file)) \
    X(int32_t, SteamAPI_ISteamRemoteStorage_GetFileSize, (SgISteamRemoteStorage *self, const char *file)) \
    X(int32_t, SteamAPI_ISteamRemoteStorage_GetFileCount, (SgISteamRemoteStorage *self)) \
    X(const char *, SteamAPI_ISteamRemoteStorage_GetFileNameAndSize, (SgISteamRemoteStorage *self, int32_t index, int32_t *size)) \
    X(bool, SteamAPI_ISteamRemoteStorage_GetQuota, (SgISteamRemoteStorage *self, uint64_t *total, uint64_t *available)) \
    X(bool, SteamAPI_ISteamRemoteStorage_IsCloudEnabledForAccount, (SgISteamRemoteStorage *self)) \
    X(bool, SteamAPI_ISteamRemoteStorage_IsCloudEnabledForApp, (SgISteamRemoteStorage *self))

/* What a library may lack: without one of these it opens, and has no DLC, or no Workshop. The signatures are from [D]; a C++ bool
 * and an id are passed as they are. SDKs before `include_disabled` ignore an argument too many, as the C ABIs here do. */
#define SG_STEAM_APPS_FUNCTIONS(X) \
    X(bool, SteamAPI_ISteamApps_BIsSubscribedApp, (SgISteamApps *self, uint32_t app)) \
    X(bool, SteamAPI_ISteamApps_BIsDlcInstalled, (SgISteamApps *self, uint32_t app)) \
    X(void, SteamAPI_ISteamApps_InstallDLC, (SgISteamApps *self, uint32_t app)) \
    X(bool, SteamAPI_ISteamApps_GetDlcDownloadProgress, (SgISteamApps *self, uint32_t app, uint64_t *downloaded, uint64_t *total))

/* Of ISteamApps too, and apart: a library that lacks it still has DLC, and one that lacks DLC still has this. */
#define SG_STEAM_LANGUAGE_FUNCTIONS(X) \
    X(const char *, SteamAPI_ISteamApps_GetCurrentGameLanguage, (SgISteamApps *self))

#define SG_STEAM_UGC_FUNCTIONS(X) \
    X(uint32_t, SteamAPI_ISteamUGC_GetNumSubscribedItems, (SgISteamUGC *self, bool include_disabled)) \
    X(uint32_t, SteamAPI_ISteamUGC_GetSubscribedItems, (SgISteamUGC *self, uint64_t *items, uint32_t max_items, bool include_disabled)) \
    X(uint32_t, SteamAPI_ISteamUGC_GetItemState, (SgISteamUGC *self, uint64_t item)) \
    X(bool, SteamAPI_ISteamUGC_GetItemInstallInfo, (SgISteamUGC *self, uint64_t item, uint64_t *bytes, char *folder, uint32_t folder_size, uint32_t *stamp)) \
    X(bool, SteamAPI_ISteamUGC_GetItemDownloadInfo, (SgISteamUGC *self, uint64_t item, uint64_t *downloaded, uint64_t *total)) \
    X(bool, SteamAPI_ISteamUGC_DownloadItem, (SgISteamUGC *self, uint64_t item, bool high_priority))
