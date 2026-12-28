# ADR 0068: Steamworks Behind `platform.Online`, and Steam's Relay Behind `platform.Net` (`packages/steam`)

- **Date:** 2026-12-24
- **Status:** Accepted

## Context
A game sold on Steam needs lobbies, invitations, join requests from friends, rich presence, and a way to reach other players through Steam Datagram Relay without opening ports. The first consumer used a Steamworks integration for these features. The engine had nothing for it: `platform.Net` had only ENet (`net.Live`) and the test network (`netlab.Chaos`).

Three things make this harder than the other native backends:
- The Steamworks SDK may not be redistributed, and it is behind the owner's partner login. It is not in this repository and it is not on the machine that wrote this code. The declarations here were written without Valve's header.
- `libsteam_api` acts on the player's Steam account. Tests may not load it or talk to a real Steam client.
- Everything other players send (lobby data, names, chat, connect strings, packets) is hostile input.

## Decision
1. **A service contract in Ring 1, `platform.Online`** ([`online.blood`](../../packages/platform/src/online.blood)). It is not specific to Steam:
   - `status`, and `poll` (one `OnlineEvent` per call: `LobbyCreated`, `LobbyEntered`, `LobbiesFound`, `LobbyData`, `MemberJoined`, `MemberLeft`, `JoinRequested`, `ServersChanged`; `None` when there are no more).
   - `create_lobby`, `join_lobby` and `find_lobbies` return a request id. The answer comes later from `poll` with that id. Bad input fails with a `core.Diagnostic` (`online.bad_key`, `online.bad_value`, `online.bad_limit`, `online.off`), with the filter's `path` in a search.
   - `leave_lobby`, `lobby_data`, `set_lobby_data`, `member_data`, `set_member_data`, `members`, `lobby_owner`, `set_lobby_open`, `set_lobby_kind`, `invite` (the overlay's invitation dialog), `set_presence`, `clear_presence`, `name_of`.
   - `NullOnline` refuses every request with `online.off`. A game without Steam, and a game whose Steam did not start, plays with it. `OnlineProbe(box)` is a scripted fake for tests: the test adds lobbies, events and names, and reads what the game asked for.
   - Helpers for hostile text and shorthand: `clean_text` (bad UTF-8 becomes U+FFFD, control characters go, and it is cut at a byte limit on a character boundary), `read_account_id`, `connect_string`/`lobby_in_connect`/`lobby_in_args` (`+connect_lobby <id>`), `check_data_key`/`check_data_value`/`check_presence`/`check_lobby_size`/`check_query`, and `invite_code`/`read_invite_code` for short codes kept in lobby data. The code alphabet has no `I`, `O`, `0` or `1`. `read_invite_code` accepts lower case, spaces and dashes, and refuses anything else with `online.bad_code`; for `O`, `I`, `0` or `1` its `did_you_mean` names the letters meant.
   - Limits are Steam's, kept one byte under where Steam counts the NUL: lobby key 255, lobby value 8191, presence key 63, presence value 255, name 128, 250 members, 256 lobbies found.
2. **The native part is Ring 2, `packages/steam`.** It is the only package with Steam FFI. Its C shim (`csrc/steam_shim.c`) has one batched `@repr(C)` ABI with `sausage_steam_*` symbols. Blood never gets a callback: `pump` runs `SteamAPI_RunCallbacks`' manual-dispatch loop on the calling thread and puts what it hears in a ring of 256 events, and `next` hands them over one at a time.
3. **`libsteam_api` is loaded at run time, never linked.** `dlopen`/`LoadLibrary`, then `dlsym` of each of 58 flat-API functions (54 here, and 4 with [ADR 0073](0073-host-environment-and-platform-facts.md)). A missing function is named in the diagnostic. The library is searched in this order:
   1. the path in `steam.Options.library`;
   2. `SAUSAGE_STEAM_API` in the environment;
   3. beside the program (`/proc/self/exe`, `GetModuleFileName`, `_NSGetExecutablePath`);
   4. where the system looks.

   **Where the owner puts it:** copy the SDK's `redistributable_bin/linux64/libsteam_api.so`, `win64/steam_api64.dll` or `osx/libsteam_api.dylib` beside the shipped program. For `sausage build` that is `build/` next to `build/<name>`. `sausage build` says when a game that ships `steam` has no library there yet. For a run that Steam did not start (from a terminal), set `steam.Options.app_id` or put `steam_appid.txt` beside the program. The shim sets `SteamAppId`/`SteamGameId` only when they are not set already.
4. **`steam.Session.open(Options)` fails with a clear diagnostic and the game plays on offline:** `steam.no_library`, `steam.old_library` (a library without the pinned interfaces), `steam.no_client` (Steam not running or not signed in), `steam.version_mismatch`, `steam.init_failed` (with Steam's own words), `steam.bad_path`, and `steam.already_open`. Steam's state is one per process: a second session on a library that already has one is refused, since closing either would shut Steam down under the other. (Each test player loads its own copy of the fake, which is a different library, so the tests can still run several players in one process.) A game that does not depend on `steam` builds, links and runs with nothing new.
5. **Two layers over one session.** `steam.Live(session.handle)` is `platform.Online`. `steam.Relay(session.handle)` is `platform.Net` over `ISteamNetworkingSockets` P2P (Steam Datagram Relay). A session has one relay.
   - `session.listen(port, ListenOptions { channels, max_peers, lobby, member_wait_ms })`: with `lobby` not 0, a connection is let in only when its account is a member of that lobby. Membership can reach this machine later than the connection, so it may wait up to `member_wait_ms`.
   - `session.dial(account, port)`: a guest dials the host's account; the host is peer 1.
   - `session.kick(account)` closes that account's connection and adds it to the relay's refused list, which grows as needed; `refused(account)`, `account_of(peer)`, `stats()`, `peers()` (with ping), `hang_up()`, `view()` (JSON: status, relay counts, peers, dropped Online events).
   - `account_of(peer)` still answers after the connection ended, while that peer's `Connected`, messages or `Disconnected` wait in the queue or are the event the game was handed last.
   - Diagnostics: `steam.bad_limit`, `steam.bad_account`, `steam.listen_failed`, `steam.dial_failed`.
6. **Hostile input.** Names, lobby data, member data and connect strings pass through `platform.clean_text` with Steam's limits. A connect string is read only as `+connect_lobby <digits>`, and an id that is 0 or does not fit is dropped. Each received relay message is checked: its size, its channel, its header, and that its reliable flag matches what Steam says it is. A bad one is counted in `malformed` and dropped.
7. **Who gets a place.** A host has `max_peers` places and twice as many slots for connections that wait to be let in.
   - The places are counted when a connection is accepted, not when it begins: when many dial at once, `max_peers` are let in and the rest are refused (`refused`).
   - One slot per account. Steam vouches for the account, so a second connection from it is the same player, perhaps after their game crashed. The new connection replaces the old one at once: the game hears the old peer's `Disconnected` first, then the new peer's `Connected` with a new peer id. That player does not wait for the old connection to time out.
   - A connection waiting for lobby membership is let in as soon as its account is a member. When every waiting slot is taken, a newcomer who is already a member takes the slot of a waiting non-member, which is refused. So strangers cannot keep members out.
   - A connected peer who leaves the lobby stays connected. The game hears `MemberLeft` through `platform.Online` and decides; `session.kick(account)` ends the connection. A game over `netcode` calls `netcode.Host.kick` instead, which keeps the account out of the session too and tells it why (ADR 0079, section 7).
8. **Nothing is lost without a count.**
   - *What a peer sent before it went arrives before its `Disconnected`.* Steam keeps a closed connection's received messages readable until it is closed locally ([G], `ClosedByPeer`, `ProblemDetectedLocally`), and a sender that lingers (`hang_up` and `close` do) flushes its reliable messages first. The relay reads all of them, then queues `Disconnected`. ENet does not do this: `net.Live`'s hang-up uses `enet_peer_disconnect_now`, and the receiver's `enet_protocol_handle_disconnect` drops what it received but had not handed out (`enet_peer_reset_queues`). `netlab.Chaos` does the same. So `netlab.check_transport` does not require it, and a Steam-only test does.
   - *The queue the game polls* holds at most 8192 events and messages, and at most 16 MiB of messages. It is filled a batch from each peer in turn, so one that sends without end leaves the others their share. A message is read from Steam only when it fits, so the rest waits in Steam's own buffer, which pushes back on the sender. 16 MiB can be passed by one batch of 32 messages, so the most held is 32 MiB. Room is always kept for the `Disconnected` of every peer whose `Connected` was queued. When there is no room to tell the game a new peer came, the connection is refused. `stats()` shows `queued` and `queued_bytes`. This matters when a game keeps polling Online but not Net: Online's poll runs Steam's callbacks, and that reads relay messages too.
   - What can still be lost is counted in `dropped`: a copy that could not be made for want of memory, or an unreliable message with no room to wait for its reliable one. If a reliable message is lost that way, the connection ends rather than goes on with a hole.
   - *Online events.* The queue of 256 Online events joins a `LobbyData` event into an equal one that is already waiting (same lobby, same account). When the queue is full, the oldest of the least needed goes: lobby data first, then members coming and going and Steam's servers, and answers to requests and join requests last. `view()` shows how many were dropped (`dropped_events`).
9. **Steam's promises differ from ENet's, and the relay makes up the difference:**
   - *Unreliable order.* Steam may drop, duplicate or reorder unreliable messages, also relative to reliable ones. ENet sequences them (ADR 0062). The relay puts a header on each message: reliable `[channel, 1]` (2 bytes), unreliable `[channel, 0, after u32 LE, seq u32 LE]` (10 bytes), where `after` is the count of reliable messages sent before it on the channel. The receiver drops an unreliable message that is late or a copy, and holds one whose reliable message has not arrived (32 per connection, and 1 MiB; past that it is dropped and counted in `dropped`. They do not count for the 16 MiB, or a peer whose reliable message never comes could take the room of all for good). So the game sees what ENet gives: never a copy, never out of order, sometimes fewer. `netlab.check_transport` passes over the fake with its `shuffle` knob on, and fails when the drop of late messages is taken out.
   - *Unordered* ([ADR 0079](0079-netcode.md)). Its header is `[channel, 2]` (2 bytes), and the relay hands it over as Steam delivers it, perhaps twice.
   - *Channels.* ENet has channels. Steam has lanes, which this shim does not use: all channels go on lane 0. A reliable message that Steam has to send again holds up reliable messages on the other channels too. ENet does not do that.
   - *Size.* Steam takes messages up to 512 KiB (`k_cbMaxSteamNetworkingSocketsMessageSizeSend`); the relay takes 512 KiB less its header. A larger send is counted in `failed_sends`. ENet takes larger packets.
   - *Peer 0 and the handshake* behave as for ENet (`Connected` on both sides, peer 0 means everyone).
10. **Pinned to Steamworks SDK 1.65.** Interfaces `SteamUser023`, `SteamFriends018`, `SteamUtils011`, `SteamMatchMaking009`, `SteamNetworkingSockets013`, `SteamNetworkingUtils004`, through their flat accessors (`SteamAPI_SteamUser_v023`, `SteamAPI_SteamNetworkingSockets_SteamAPI_v013`, …), and `SteamAPI_InitFlat`. A library without these accessors is `steam.old_library`.
11. **Declarations from public sources, cited one by one in [`steam_flat.h`](../../packages/steam/csrc/steam_flat.h):**
   - [D] the Steamworks documentation, partner.steamgames.com/doc (API overview, ISteamMatchmaking, ISteamFriends, ISteamNetworkingSockets, steam_api, callbacks);
   - [G] ValveSoftware/GameNetworkingSockets (BSD-3), for the networking structs, enums and flags;
   - [R] steamworks-rs at commit `eca4e34` (MIT/Apache-2.0), whose bindings were generated from SDK 1.65 headers, for sizes and offsets.

   No Valve file is in the repository. Struct packing follows Valve: callback structs are packed to 4 on Linux and macOS and to 8 on Windows; `SteamNetworkingIdentity` and two join-request callbacks are packed to 1. Each size and offset has a static assert for each platform.
12. **Tests never load a real `libsteam_api`.** `packages/steam/fake/fake_steam_api.c` exports the same 58 symbols. The tests compile it with the system C compiler into a temporary directory and copy it per player. The copies share lobbies, presence and relay messages through one world file, so several players run in one process. Configuration knobs: account, name (also raw bytes), how init ends, signed out, overlay off, app id, a launch connect string, hostile lobby data, a malformed message every N, and shuffling of unreliable messages. Built with `FAKE_OLD_SDK`, it lacks one accessor, for the `old_library` test.
13. **A check the owner runs with the real SDK:**

    ```sh
    bun tools/steam_sdk_check.ts /path/to/steamworks_sdk/sdk
    ```

    It compiles [`check/sdk_check.cpp`](../../packages/steam/check/sdk_check.cpp) against `public/steam/steam_api.h` and `steam_api_flat.h`, with our header in its own namespace. It static-asserts that each of the 58 declarations has the ABI of Valve's (return and parameter sizes and kinds, and count), and checks interface version strings, struct sizes and offsets, callback ids, enum values and limits. It then lists the exports of the redistributable libraries with `nm` and checks that all 58 symbols are there. It never loads a library. Run it on each platform the game ships for.
14. **Dev and ship.** As for `net.Live`, `sausage dev`'s runner and guest do not provide `platform.Online` or `platform.Net`. ([ADR 0074](0074-core-and-optional-modules.md) has since given `sausage dev` a way to mount such a module, and `net` uses it; `steam` does not yet.) A game provides `steam.Live` and `steam.Relay` in its ship `app/`, and uses `OnlineProbe` or `NullOnline` in tests and in dev.

## Left out
*(Since [ADR 0094](0094-awards-stats-and-saves-in-the-cloud.md): achievements, stats and Steam Cloud are in, with 19 more functions. Since [ADR 0089, slice 5](0089-content-packs-vfs-and-streaming.md#as-built-slice-5): DLC, ownership checks and what a player has from the Workshop are in, with 10 more. They are optional: a library without them still opens.)*

Achievements, stats, leaderboards, Steam Cloud, Workshop, DLC and ownership checks, `SteamAPI_RestartAppIfNecessary`, `ISteamApps::GetLaunchCommandLine` (only `+connect_lobby` in the arguments is read), lobby chat messages, game servers, voice, networking lanes, and authentication tickets. Each can be added behind `platform.Online` or a new service when a game needs it.

## Not verified until compiled against the real header
- Every declaration in `steam_flat.h`: function signatures, struct sizes and offsets, enum values, callback ids. The fake uses the same header as the shim, so the tests cannot catch a wrong declaration. Only `bun tools/steam_sdk_check.ts` can, and it has not been run.
- That the 1.65 library exports `SteamAPI_InitFlat` and the `_v023`-style accessors the shim expects.
- Manual dispatch as the shim uses it: `SteamAPI_ManualDispatch_Init` after init, `GetNextCallback`/`FreeLastCallback`, and call results through `SteamAPICallCompleted_t` and `GetAPICallResult`. In particular whether `LobbyEnter_t` and `LobbyCreated_t` come only as call results or also as callbacks; the shim takes both and drops the second.
- How the real relay behaves with lobby membership timing, and real pings. That messages stay readable after `ClosedByPeer` comes from GameNetworkingSockets' documentation, and is tested only against the fake.
- macOS and Windows. The shim and fake were compiled and tested on Linux only (gcc and clang, `-Wall -Wextra`).

## Consequences
- A game can offer Steam lobbies, invitations and relay play by depending on `steam` in `app/`, and keeps its game code on `platform.Online` and `platform.Net`. The same code plays over ENet, over `netlab.Chaos` in tests, and offline.
- Until the owner runs the SDK check, a mistake in a declaration shows only on a real Steam run.
- `Relay.poll` allocates for each message, as `net.Live` does ([ADR 0079](0079-netcode.md) has since added `receive`, for which only the C library allocates), so there is no zero-allocation budget test for it.
