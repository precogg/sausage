/*
 * Compares packages/steam/csrc/steam_flat.h with the Steamworks SDK's own headers, at compile time only (ADR 0068). Nothing
 * is linked or run, and no Steam is started. The owner, who has the SDK, runs it:
 *
 *     bun tools/steam_sdk_check.ts <steamworks_sdk folder>
 *
 * or by hand, on each platform that ships:
 *
 *     c++ -std=c++17 -fsyntax-only -Wno-invalid-offsetof -I<sdk>/public -Ipackages/steam/csrc packages/steam/check/sdk_check.cpp
 *     clang-cl /std:c++17 /Zs -I<sdk>\public -Ipackages\steam\csrc packages\steam\check\sdk_check.cpp
 *
 * It fails to compile, naming what differs, when a declaration, a struct's size or a field's place, an enum value, a callback
 * id, a limit or an interface version is not the SDK's.
 */
#include <steam/steam_api.h>
#include <steam/steam_api_flat.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

// Our declarations, in a namespace of their own beside the SDK's. Their includes are already in.
namespace sg {
#include "steam_flat.h"
}

namespace abi {

// What a value is to the C ABI: void, a pointer or reference, a float, an integer or enum, or a struct by value.
template <class T> constexpr int kind() {
    return std::is_void<T>::value ? 0
        : (std::is_pointer<T>::value || std::is_reference<T>::value) ? 1
        : std::is_floating_point<T>::value ? 2
        : (std::is_integral<T>::value || std::is_enum<T>::value) ? 3
        : 4;
}
template <class T> constexpr std::size_t size() {
    if constexpr (std::is_void<T>::value) return 0;
    else if constexpr (std::is_reference<T>::value) return sizeof(void *);
    else return sizeof(T);
}
template <class A, class B> constexpr bool same() { return kind<A>() == kind<B>() && size<A>() == size<B>(); }

template <class... T> struct list {};
template <class A, class B> struct zip : std::false_type {};
template <> struct zip<list<>, list<>> : std::true_type {};
template <class A, class... As, class B, class... Bs>
struct zip<list<A, As...>, list<B, Bs...>> : std::integral_constant<bool, same<A, B>() && zip<list<As...>, list<Bs...>>::value> {};

template <class F, class G> struct same_fn : std::false_type {};
template <class R1, class... A1, class R2, class... A2>
struct same_fn<R1 (*)(A1...), R2 (*)(A2...)> : std::integral_constant<bool, same<R1, R2>() && zip<list<A1...>, list<A2...>>::value> {};

constexpr bool equal(const char *a, const char *b) { return *a == *b && (*a == '\0' || equal(a + 1, b + 1)); }

} // namespace abi

// Each function: declared by the SDK (a missing one does not compile), with the same shape to the C ABI.
namespace sg {
#define SG_CHECK_FN(ret, name, args) static_assert(abi::same_fn<decltype(&::name), ret(*) args>::value, "signature of " #name);
SG_STEAM_FUNCTIONS(SG_CHECK_FN)
// Valve's pages alone say how these look (ADR 0089, slice 5), so this is the first time that anything checks them.
SG_STEAM_APPS_FUNCTIONS(SG_CHECK_FN)
SG_STEAM_LANGUAGE_FUNCTIONS(SG_CHECK_FN)
SG_STEAM_UGC_FUNCTIONS(SG_CHECK_FN)
#undef SG_CHECK_FN
}

// The interface versions the accessors' names carry.
static_assert(abi::equal(STEAMUSER_INTERFACE_VERSION, "SteamUser023"), "ISteamUser version");
static_assert(abi::equal(STEAMFRIENDS_INTERFACE_VERSION, "SteamFriends018"), "ISteamFriends version");
static_assert(abi::equal(STEAMUTILS_INTERFACE_VERSION, "SteamUtils011"), "ISteamUtils version");
static_assert(abi::equal(STEAMMATCHMAKING_INTERFACE_VERSION, "SteamMatchMaking009"), "ISteamMatchmaking version");
static_assert(abi::equal(STEAMNETWORKINGSOCKETS_INTERFACE_VERSION, "SteamNetworkingSockets013"), "ISteamNetworkingSockets version");
static_assert(abi::equal(STEAMNETWORKINGUTILS_INTERFACE_VERSION, "SteamNetworkingUtils004"), "ISteamNetworkingUtils version");
static_assert(abi::equal(STEAMUSERSTATS_INTERFACE_VERSION, "STEAMUSERSTATS_INTERFACE_VERSION013"), "ISteamUserStats version");
static_assert(abi::equal(STEAMREMOTESTORAGE_INTERFACE_VERSION, "STEAMREMOTESTORAGE_INTERFACE_VERSION016"), "ISteamRemoteStorage version");

// The shim takes the version that the library has, from a range: the one of this SDK has to be in it.
namespace abi {
constexpr bool begins(const char *text, const char *with) { return *with == '\0' || (*text == *with && begins(text + 1, with + 1)); }
constexpr int number(const char *text, int so_far = 0) {
    return *text == '\0' ? so_far : number(text + 1, *text >= '0' && *text <= '9' ? so_far * 10 + (*text - '0') : 0);
}
}
static_assert(abi::begins(STEAMAPPS_INTERFACE_VERSION, "STEAMAPPS_INTERFACE_VERSION") && abi::number(STEAMAPPS_INTERFACE_VERSION) >= sg::SG_APPS_VERSION_MIN
    && abi::number(STEAMAPPS_INTERFACE_VERSION) <= sg::SG_APPS_VERSION_MAX, "ISteamApps version");
static_assert(abi::begins(STEAMUGC_INTERFACE_VERSION, "STEAMUGC_INTERFACE_VERSION") && abi::number(STEAMUGC_INTERFACE_VERSION) >= sg::SG_UGC_VERSION_MIN
    && abi::number(STEAMUGC_INTERFACE_VERSION) <= sg::SG_UGC_VERSION_MAX, "ISteamUGC version");

// Structs: sizes, and the places of the fields read.
#define SG_SIZE(ours, theirs) static_assert(sizeof(sg::ours) == sizeof(theirs), "size of " #theirs);
#define SG_AT(ours, of, theirs, at) static_assert(offsetof(sg::ours, of) == offsetof(theirs, at), #theirs "::" #at);
SG_SIZE(SgCallbackMsg, CallbackMsg_t)
SG_AT(SgCallbackMsg, callback, CallbackMsg_t, m_iCallback)
SG_AT(SgCallbackMsg, param, CallbackMsg_t, m_pubParam)
SG_AT(SgCallbackMsg, param_size, CallbackMsg_t, m_cubParam)
SG_SIZE(SgGameOverlayActivated, GameOverlayActivated_t)
SG_AT(SgGameOverlayActivated, active, GameOverlayActivated_t, m_bActive)
SG_AT(SgGameOverlayActivated, app, GameOverlayActivated_t, m_nAppID)
SG_SIZE(SgAPICallCompleted, SteamAPICallCompleted_t)
SG_AT(SgAPICallCompleted, callback, SteamAPICallCompleted_t, m_iCallback)
SG_AT(SgAPICallCompleted, param_size, SteamAPICallCompleted_t, m_cubParam)
SG_SIZE(SgLobbyCreated, LobbyCreated_t)
SG_AT(SgLobbyCreated, lobby, LobbyCreated_t, m_ulSteamIDLobby)
SG_SIZE(SgLobbyEnter, LobbyEnter_t)
SG_AT(SgLobbyEnter, locked, LobbyEnter_t, m_bLocked)
SG_AT(SgLobbyEnter, response, LobbyEnter_t, m_EChatRoomEnterResponse)
SG_SIZE(SgLobbyDataUpdate, LobbyDataUpdate_t)
SG_AT(SgLobbyDataUpdate, member, LobbyDataUpdate_t, m_ulSteamIDMember)
SG_AT(SgLobbyDataUpdate, success, LobbyDataUpdate_t, m_bSuccess)
SG_SIZE(SgLobbyChatUpdate, LobbyChatUpdate_t)
SG_AT(SgLobbyChatUpdate, changed, LobbyChatUpdate_t, m_ulSteamIDUserChanged)
SG_AT(SgLobbyChatUpdate, state_change, LobbyChatUpdate_t, m_rgfChatMemberStateChange)
SG_SIZE(SgLobbyMatchList, LobbyMatchList_t)
SG_SIZE(SgUserStatsStored, UserStatsStored_t)
SG_AT(SgUserStatsStored, game, UserStatsStored_t, m_nGameID)
SG_AT(SgUserStatsStored, result, UserStatsStored_t, m_eResult)
SG_SIZE(SgCloudWriteDone, RemoteStorageFileWriteAsyncComplete_t)
SG_AT(SgCloudWriteDone, result, RemoteStorageFileWriteAsyncComplete_t, m_eResult)
SG_SIZE(SgDlcInstalled, DlcInstalled_t)
SG_AT(SgDlcInstalled, app, DlcInstalled_t, m_nAppID)
// Not its size: it may have more fields than the two that are read.
static_assert(sizeof(ItemInstalled_t) >= offsetof(sg::SgItemInstalled, item) + 8, "size of ItemInstalled_t");
SG_AT(SgItemInstalled, app, ItemInstalled_t, m_unAppID)
SG_AT(SgItemInstalled, item, ItemInstalled_t, m_nPublishedFileId)
SG_SIZE(SgItemDownloaded, DownloadItemResult_t)
SG_AT(SgItemDownloaded, app, DownloadItemResult_t, m_unAppID)
SG_AT(SgItemDownloaded, item, DownloadItemResult_t, m_nPublishedFileId)
SG_AT(SgItemDownloaded, result, DownloadItemResult_t, m_eResult)
SG_SIZE(SgSubscriptionsChanged, UserSubscribedItemsListChanged_t)
SG_AT(SgSubscriptionsChanged, app, UserSubscribedItemsListChanged_t, m_nAppID)
SG_SIZE(SgLobbyJoinRequested, GameLobbyJoinRequested_t)
SG_AT(SgLobbyJoinRequested, friend_id, GameLobbyJoinRequested_t, m_steamIDFriend)
SG_SIZE(SgRichPresenceJoinRequested, GameRichPresenceJoinRequested_t)
SG_AT(SgRichPresenceJoinRequested, connect, GameRichPresenceJoinRequested_t, m_rgchConnect)
SG_SIZE(SgNetworkingIdentity, SteamNetworkingIdentity)
SG_AT(SgNetworkingIdentity, size, SteamNetworkingIdentity, m_cbSize)
SG_SIZE(SgConnectionInfo, SteamNetConnectionInfo_t)
SG_AT(SgConnectionInfo, listen_socket, SteamNetConnectionInfo_t, m_hListenSocket)
SG_AT(SgConnectionInfo, state, SteamNetConnectionInfo_t, m_eState)
SG_SIZE(SgConnectionStatusChanged, SteamNetConnectionStatusChangedCallback_t)
SG_AT(SgConnectionStatusChanged, info, SteamNetConnectionStatusChangedCallback_t, m_info)
SG_AT(SgConnectionStatusChanged, old_state, SteamNetConnectionStatusChangedCallback_t, m_eOldState)
SG_SIZE(SgRealTimeStatus, SteamNetConnectionRealTimeStatus_t)
SG_AT(SgRealTimeStatus, ping_ms, SteamNetConnectionRealTimeStatus_t, m_nPing)
SG_AT(SgRealTimeStatus, quality_local, SteamNetConnectionRealTimeStatus_t, m_flConnectionQualityLocal)
SG_AT(SgRealTimeStatus, pending_reliable, SteamNetConnectionRealTimeStatus_t, m_cbPendingReliable)
SG_SIZE(SgNetworkingMessage, SteamNetworkingMessage_t)
SG_AT(SgNetworkingMessage, size, SteamNetworkingMessage_t, m_cbSize)
SG_AT(SgNetworkingMessage, flags, SteamNetworkingMessage_t, m_nFlags)
SG_AT(SgNetworkingMessage, release, SteamNetworkingMessage_t, m_pfnRelease)
static_assert(sizeof(SteamErrMsg) == SG_STEAM_ERR_MSG, "SteamErrMsg");

// Callback ids.
static_assert(sg::SG_CB_SERVERS_CONNECTED == SteamServersConnected_t::k_iCallback, "SteamServersConnected_t");
static_assert(sg::SG_CB_SERVERS_DISCONNECTED == SteamServersDisconnected_t::k_iCallback, "SteamServersDisconnected_t");
static_assert(sg::SG_CB_GAME_OVERLAY_ACTIVATED == GameOverlayActivated_t::k_iCallback, "GameOverlayActivated_t");
static_assert(sg::SG_CB_FLOATING_KEYBOARD_DISMISSED == FloatingGamepadTextInputDismissed_t::k_iCallback, "FloatingGamepadTextInputDismissed_t");
static_assert(sg::SG_CB_GAME_LOBBY_JOIN_REQUESTED == GameLobbyJoinRequested_t::k_iCallback, "GameLobbyJoinRequested_t");
static_assert(sg::SG_CB_GAME_RICH_PRESENCE_JOIN_REQUESTED == GameRichPresenceJoinRequested_t::k_iCallback, "GameRichPresenceJoinRequested_t");
static_assert(sg::SG_CB_LOBBY_ENTER == LobbyEnter_t::k_iCallback, "LobbyEnter_t");
static_assert(sg::SG_CB_LOBBY_DATA_UPDATE == LobbyDataUpdate_t::k_iCallback, "LobbyDataUpdate_t");
static_assert(sg::SG_CB_LOBBY_CHAT_UPDATE == LobbyChatUpdate_t::k_iCallback, "LobbyChatUpdate_t");
static_assert(sg::SG_CB_LOBBY_MATCH_LIST == LobbyMatchList_t::k_iCallback, "LobbyMatchList_t");
static_assert(sg::SG_CB_LOBBY_KICKED == LobbyKicked_t::k_iCallback, "LobbyKicked_t");
static_assert(sg::SG_CB_LOBBY_CREATED == LobbyCreated_t::k_iCallback, "LobbyCreated_t");
static_assert(sg::SG_CB_API_CALL_COMPLETED == SteamAPICallCompleted_t::k_iCallback, "SteamAPICallCompleted_t");
static_assert(sg::SG_CB_CONNECTION_STATUS_CHANGED == SteamNetConnectionStatusChangedCallback_t::k_iCallback, "SteamNetConnectionStatusChangedCallback_t");
static_assert(sg::SG_CB_USER_STATS_STORED == UserStatsStored_t::k_iCallback, "UserStatsStored_t");
static_assert(sg::SG_CB_CLOUD_WRITE_DONE == RemoteStorageFileWriteAsyncComplete_t::k_iCallback, "RemoteStorageFileWriteAsyncComplete_t");
static_assert(sg::SG_CB_CLOUD_CHANGED == RemoteStorageLocalFileChange_t::k_iCallback, "RemoteStorageLocalFileChange_t");
static_assert(sg::SG_CB_DLC_INSTALLED == DlcInstalled_t::k_iCallback, "DlcInstalled_t");
static_assert(sg::SG_CB_ITEM_INSTALLED == ItemInstalled_t::k_iCallback, "ItemInstalled_t");
static_assert(sg::SG_CB_ITEM_DOWNLOADED == DownloadItemResult_t::k_iCallback, "DownloadItemResult_t");
static_assert(sg::SG_CB_SUBSCRIPTIONS_CHANGED == UserSubscribedItemsListChanged_t::k_iCallback, "UserSubscribedItemsListChanged_t");

// Enum values and limits.
static_assert(sg::SG_ITEM_SUBSCRIBED == k_EItemStateSubscribed && sg::SG_ITEM_LEGACY == k_EItemStateLegacyItem && sg::SG_ITEM_INSTALLED == k_EItemStateInstalled
    && sg::SG_ITEM_NEEDS_UPDATE == k_EItemStateNeedsUpdate && sg::SG_ITEM_DOWNLOADING == k_EItemStateDownloading
    && sg::SG_ITEM_DOWNLOAD_PENDING == k_EItemStateDownloadPending, "EItemState");
static_assert(sg::SG_INIT_OK == k_ESteamAPIInitResult_OK && sg::SG_INIT_NO_STEAM_CLIENT == k_ESteamAPIInitResult_NoSteamClient
    && sg::SG_INIT_VERSION_MISMATCH == k_ESteamAPIInitResult_VersionMismatch, "ESteamAPIInitResult");
static_assert(sg::SG_HARDWARE_NONE == k_ESteamHardwareTypeNone && sg::SG_HARDWARE_STEAM_DECK == k_ESteamHardwareTypeSteamDeck
    && sg::SG_HARDWARE_STEAM_MACHINE == k_ESteamHardwareTypeSteamMachine && sg::SG_HARDWARE_STEAM_FRAME == k_ESteamHardwareTypeSteamFrame, "ESteamHardwareType");
static_assert(sg::SG_KEYBOARD_SINGLE_LINE == k_EFloatingGamepadTextInputModeModeSingleLine, "EFloatingGamepadTextInputMode");
static_assert(sg::SG_RESULT_OK == k_EResultOK && sg::SG_RESULT_INVALID_PARAM == k_EResultInvalidParam, "EResult");
static_assert(sg::SG_LOBBY_PRIVATE == k_ELobbyTypePrivate && sg::SG_LOBBY_FRIENDS_ONLY == k_ELobbyTypeFriendsOnly
    && sg::SG_LOBBY_PUBLIC == k_ELobbyTypePublic && sg::SG_LOBBY_INVISIBLE == k_ELobbyTypeInvisible, "ELobbyType");
static_assert(sg::SG_CMP_LESS_OR_EQUAL == k_ELobbyComparisonEqualToOrLessThan && sg::SG_CMP_LESS == k_ELobbyComparisonLessThan
    && sg::SG_CMP_EQUAL == k_ELobbyComparisonEqual && sg::SG_CMP_GREATER == k_ELobbyComparisonGreaterThan
    && sg::SG_CMP_GREATER_OR_EQUAL == k_ELobbyComparisonEqualToOrGreaterThan && sg::SG_CMP_NOT_EQUAL == k_ELobbyComparisonNotEqual, "ELobbyComparison");
static_assert(sg::SG_DISTANCE_CLOSE == k_ELobbyDistanceFilterClose && sg::SG_DISTANCE_DEFAULT == k_ELobbyDistanceFilterDefault
    && sg::SG_DISTANCE_FAR == k_ELobbyDistanceFilterFar && sg::SG_DISTANCE_WORLDWIDE == k_ELobbyDistanceFilterWorldwide, "ELobbyDistanceFilter");
static_assert(sg::SG_ENTER_SUCCESS == k_EChatRoomEnterResponseSuccess, "EChatRoomEnterResponse");
static_assert(sg::SG_MEMBER_ENTERED == k_EChatMemberStateChangeEntered && sg::SG_MEMBER_LEFT == k_EChatMemberStateChangeLeft
    && sg::SG_MEMBER_DISCONNECTED == k_EChatMemberStateChangeDisconnected && sg::SG_MEMBER_KICKED == k_EChatMemberStateChangeKicked
    && sg::SG_MEMBER_BANNED == k_EChatMemberStateChangeBanned, "EChatMemberStateChange");
static_assert(sg::SG_CONN_CONNECTING == k_ESteamNetworkingConnectionState_Connecting
    && sg::SG_CONN_CONNECTED == k_ESteamNetworkingConnectionState_Connected
    && sg::SG_CONN_CLOSED_BY_PEER == k_ESteamNetworkingConnectionState_ClosedByPeer
    && sg::SG_CONN_PROBLEM_DETECTED_LOCALLY == k_ESteamNetworkingConnectionState_ProblemDetectedLocally, "ESteamNetworkingConnectionState");
static_assert(sg::SG_IDENTITY_STEAMID == k_ESteamNetworkingIdentityType_SteamID, "ESteamNetworkingIdentityType");
static_assert(sg::SG_SEND_UNRELIABLE == k_nSteamNetworkingSend_Unreliable && sg::SG_SEND_NO_NAGLE == k_nSteamNetworkingSend_NoNagle
    && sg::SG_SEND_RELIABLE == k_nSteamNetworkingSend_Reliable, "send flags");
static_assert(SG_MAX_MESSAGE_SEND == k_cbMaxSteamNetworkingSocketsMessageSizeSend, "k_cbMaxSteamNetworkingSocketsMessageSizeSend");
static_assert(sg::SG_END_APP_MIN == k_ESteamNetConnectionEnd_App_Min, "k_ESteamNetConnectionEnd_App_Min");
static_assert(SG_LOBBY_KEY_MAX == k_nMaxLobbyKeyLength, "k_nMaxLobbyKeyLength");
static_assert(SG_LOBBY_VALUE_MAX == k_cubChatMetadataMax, "k_cubChatMetadataMax");
static_assert(SG_PRESENCE_KEY_MAX == k_cchMaxRichPresenceKeyLength, "k_cchMaxRichPresenceKeyLength");
static_assert(SG_PRESENCE_VALUE_MAX == k_cchMaxRichPresenceValueLength, "k_cchMaxRichPresenceValueLength");
static_assert(SG_PERSONA_NAME_MAX == k_cchPersonaNameMax, "k_cchPersonaNameMax");
static_assert(SG_STAT_NAME_MAX == k_cchStatNameMax, "k_cchStatNameMax");
static_assert(SG_CLOUD_NAME_MAX == k_cchFilenameMax, "k_cchFilenameMax");
static_assert(SG_CLOUD_FILE_MAX == k_unMaxCloudFileChunkSize, "k_unMaxCloudFileChunkSize");

int main() { return 0; }
