# ADR 0095: Sealed Play over ENet: a Join Code Proves Both Ends, and Every Datagram Is Encrypted

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user, with the recommendation of every open question
- **Amended:** 2026-12-25, with the user's agreement, before the seal was built: [what changed](#amended-on-2026-12-25)
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md) (rings), [ADR 0068](0068-steamworks-shim.md) (the relay, which encrypts already), [ADR 0074](0074-core-and-optional-modules.md) (`net` as a module), [ADR 0086](0086-online-play-under-sausage-dev.md) (links outlive a reload)
- **Needs first:** `integrate/wave-5` in `main`. It has ENet 1.3.18, and a receive loop that strangers cannot stop (`fix/net-audit`)
- **Amends:** [ADR 0079](0079-netcode.md) question 5, section 12 and "Encryption: the transport's"; the limits in [ARCHITECTURE.md §6.7](../ARCHITECTURE.md)

## Open questions (all answered as recommended)

1. **How do two machines prove who they are?** A code short enough to say aloud needs a special exchange (CPace), or whoever records one join can guess the code at home. The other way is a long secret that has to be pasted, with a simpler and better known exchange (Noise). *(Recommended: CPace, so that "KQ7M-2XVP" is enough. Its text is finished and waits at the RFC Editor.)*
2. **May `packages/net` get a native library, libsodium?** About 240 KB in the program, ISC licence. Blood has all the algorithms but the group for CPace, and its makers say not to use them in production. *(Recommended: yes.)*
3. **May a host open without a code?** Then nobody outside can read along, but anybody can join, and a machine in the middle can pose as the host. *(Recommended: yes, for public games on a home network and for tests. The game has to write `LinkDoor.Open`; an empty text box never does it, and `LinkInfo` then says `Sealed` and not `Proven`. An open host cannot keep anybody out for good. The safer answer is no; then tests and home games need a code too.)*
4. **Is there a way to play unsealed, for older builds or for debugging?** *(Recommended: no. A switch that turns it off is one that an attacker or a mistake can use, and ADR 0079 already asks for the same build on both sides.)*
5. **When?** ADR 0079 accepted open play among friends. *(Recommended: before a game ships direct play, as slice 6 changes two calls that every online game makes. Nothing else waits for it.)*
6. **Which person checks this, and when?** Reviews by models are not an audit. *(Recommended: somebody who does this for a living, twice: [appendix A](#appendix-a-the-protocol) before slice 3 builds it, as a mistake is cheap to mend then, and the C code after slice 5. The way back with a ticket (section 5) had no second pair of eyes, so it is the first thing to show them. Until then the guide says "for friends".)* **The user decided on 2026-12-25:** the second reading comes after slice 8, as only that has the whole way back, and "for friends" stays in the guide until it is done.

## Context

### What is there

Checked on the original baseline and on an updated build with the network audit fixes.

- **All of ENet is in the clear.** `packages/net` opens a plain `enet_host_create` ([`enet_shim.c`](../../packages/net/csrc/enet_shim.c)). The hello has the join code and the ticket in plain bytes ([`hello.blood`](../../packages/netcode/src/hello.blood), `write_hello`), and the welcome has the next ticket. Who reads the wire can take the seat. ADR 0079 says so, and the owner accepted it for friends.
- **Over Steam** the relay encrypts and Steam vouches for the account (ADR 0068). Nothing here changes that.
- **Blood 0.0.19** has X25519, ChaCha20-Poly1305, AES-GCM, HKDF, BLAKE2, Argon2 and more in `std.crypto`, with calls that allocate nothing. Its README says: "The cryptography and TLS are unaudited. **Do not use them in production.**" It has no PAKE and no Ristretto group.

**What a stranger can do on the original baseline,** tried on the loopback with throwaway programs, the first three also against the branch's ENet 1.3.18:

| Attack | Result | After `fix/net-audit` |
|---|---|---|
| One forged `DISCONNECT` of 10 bytes, with the address of a guest | The connection ends. ENet does not ask for the connect id; the forger has to hit the peer number and one of 4 session numbers | The same |
| 8 `CONNECT`s of 52 bytes from nobody, to a host with 8 places | All 8 places were still taken after 31 s, when an honest guest gave up | ENet does the same; the shim lets the oldest unfinished one make room |
| The same as an amplifier | 416 bytes in, 2304 out: 5.5 times, over 15 s, to an address that the attacker chooses | ENet does the same |
| Empty datagrams, 500 a second (14 KB/s) | The host hears 14 % of an honest guest's packets, as a reviewer measured: ENet stops reading at an empty one | It reads on |

None of the four needs a look at the wire. Encryption of the payload alone would mend none.

**What `fix/net-audit` gives, and this design uses.** Its `serve()` calls `enet_host_service` again while the socket has something, up to 1024 rounds or 4096 datagrams in one call. Its `look_at()`, in ENet's `intercept`, sees each datagram first. ENet 1.3.18 skips a datagram that is too long, and takes the smaller of the two ends' largest datagram, where 1.3.9 took whatever the guest asked for. So ENet's receive call needs no hook of ours.

### What others do

| | How the ends prove themselves | What we take or leave |
|---|---|---|
| [GameNetworkingSockets](https://github.com/ValveSoftware/GameNetworkingSockets) | X25519, AES-GCM-256 for each packet, certificates from Steam. Without them [`IP_AllowWithoutAuth`](https://github.com/ValveSoftware/GameNetworkingSockets/blob/master/include/steam/steamnetworkingtypes.h), "a dev configuration value" | Encryption is on by default there, also for us. The certificates need an authority that we do not have |
| [netcode](https://github.com/mas-bandwidth/netcode/blob/main/STANDARD.md) (netcode.io) | A web backend signs a token of 1024 bytes for each client | We take the padded request, a counter as nonce, and a replay window of its kind. A host in a living room has no backend |
| [Unity Transport](https://docs.unity3d.com/Packages/com.unity.transport@2.5/manual/client-server-secure.html) | DTLS with certificates that the developer makes with OpenSSL. Unity's own example has them in the source, with a warning | Left: a player who hosts has no certificate and no name to put in it |
| [Godot over ENet](https://godotengine.org/article/enet-dtls-encryption/) | DTLS as ENet's socket, off by default | We take the place: under ENet, so that all of ENet is covered |
| [Unreal](https://dev.epicgames.com/documentation/unreal-engine/API/PluginIndex/AESGCMHandlerComponent) | A packet handler, off until the game gives it a key | Left: the hard part, the key, is the game's |
| [Mirror](https://mirror-networking.gitbook.io/docs/manual/transports/encryption-transport) | ECDH. Checking the host's key is "Off" by default: "especially player hosted games may be difficult" | The same gap, said openly |
| [WireGuard](https://www.wireguard.com/protocol/) | Known public keys, the Noise pattern IK | We take the packet's form, the cookie, the window, and one fixed set of algorithms. Not its roaming, for now |
| [QUIC datagrams](https://www.rfc-editor.org/rfc/rfc9221) | TLS 1.3 | Left: a second transport, with [congestion control](https://www.rfc-editor.org/rfc/rfc9221#section-5.4) and certificates, to replace ENet |

**What developers use.** Where the engine cannot say whom to trust, they skip that part. [Renet's](https://github.com/lucaspoffo/renet) README starts both sides as `Unsecure`. Godot's [certificate for a server without a name](https://github.com/godotengine/godot-proposals/issues/1993) was asked for by somebody whose clients accepted any certificate. So the proof has to come from something that players have anyway: here, the code that the host reads out. How many games ship with encryption is not known to me; this is from documents and issues, not from a count.

**What goes wrong,** and where the answer is below:

| Trouble | Answer |
|---|---|
| A nonce used twice opens AES-GCM and ChaCha20-Poly1305 | A counter that only goes up, under keys that are new for each connection and direction |
| Replays | A window over the counter |
| A short code as a key: "to deter users from mistakenly using low-entropy passwords as pre-shared keys", [Noise](https://noiseprotocol.org/noise.html) fixes them at 32 bytes. A code of 8 characters has 40 bits, about 2 minutes at 10¹⁰ tries a second | CPace: one try for each talk with the host |
| Certificates between players | None |
| The handshake as an amplifier, or as work for the host | A padded request, a cookie, and a limit |
| Processor time for small packets | [Measured](#costs), small |

## Decision

`packages/net` seals every datagram that ENet sends and opens every one that it receives. ENet never sees a byte that a stranger wrote.

- **Ring 2,** in `packages/net/csrc`. `platform` (Ring 1) gets a code and a few words, no cryptography.
- **Module tier:** part of the optional module `net`. There is no `net` without it, and no package more.
- **Reload tier:** none of the ladder. It is native code of the program around the game, so an edit to it needs `sausage dev` to start again. Keys live there with the sockets, and a reload of the game does not touch them.

### 1. Why under ENet

| Where | What it leaves open |
|---|---|
| **In `netcode`** | All that ENet does: the attacks above. Voice and messages of a game without `netcode` stay in the clear. Steam's play would be sealed twice. `netlab` and takes would need fixed keys |
| **Around `platform.Net`,** on the payload | The same attacks. ENet still reads what strangers send |
| **Under ENet** (chosen) | Nothing of ENet. `netcode`, `netlab`, `voice` and takes do not know of it |

**How, without a change to ENet's text:**

- **Receiving:** `look_at()` gives each datagram to the seal before anything else. The seal opens it in place and hands on what is inside, or swallows it. All that `look_at()` does today comes after that.
- **Sending:** `protocol.c` has one call of `enet_socket_send`. `tools/build_deps.ts` compiles that one file with `-Denet_socket_send=sausage_net_socket_send`. Our function finds its endpoint by the socket, in a list of the open ones, so several hosts in one process do not mix. It compares the whole index of the connection, not only its place, and drops what is not up. It gives ENet the full length back also when it dropped the datagram or the system refused it, because ENet stops sending to everybody after an error.
- **An archive without the hook must not link,** or a stale one would send in the clear. So the same file is compiled with `-Denet_host_service=sausage_net_enet_service`, and the shim calls that name. Both flags go into the stamp of `step()` as well, so that no worktree keeps or copies an older build. *Tried:* the old archive fails with `undefined reference to 'sausage_net_enet_service'`.
- **ENet knows each peer by a made-up address,** one for each connection. The real one is ours to keep.
- ENet's checksum and compression stay off, as today.

*Tried:* the whole of it as one piece, on Linux, under a copy of the branch's shim, with the attacks that both reviews named. [Appendix B](#appendix-b-what-was-tried) has the results.

### 2. Who proves what to whom

Each endpoint establishes that its peer knows the session code. This identifies a member of the invitation group. It establishes neither an account identity nor the identity of a particular host. The session ticket remains responsible for membership continuity.

- Everybody with the code is equal: one of them who also sits on the way between two others can pose as either.
- **Who comes back with a ticket** proves that ticket, and the host proves that it gave it. So another member cannot pose as either of them, as long as the guest insists on its ticket. When it gives that up and joins with the code, the line above holds again (section 5).
- **There are no names in CPace,** though its draft asks for them where an application relies on knowing who the other one is (section 10.1). The two have no name that both know before they talk: players have no accounts here, the guest knows an address that somebody typed, and behind a router neither end sees the address that the other one uses. What both know is the code, and it names the session, as the engine draws a new one for each. The roles are bound: `ADa` and `ADb` begin with different bytes, and CPace runs with a fixed first speaker. So nobody can lead a guest to another guest, or to itself. What is left: two hosts with the same code, as from a save that was copied, are one to a guest. The specialist is asked whether that is enough.
- The ticket and the hello now travel sealed.
- **The code goes to the link,** in `Sockets.host` and `Sockets.connect`. `HostOptions.code` and `GuestOptions.code` of `netcode` stay, for transports without a code of their own such as Steam's relay. There the host's code is a `JoinCode` too. Over ENet a game leaves them empty, and does not call `Host.new_code`, as on an open link a code in the hello would go to whoever answers. A host that has one there does not begin: `netcode.code_on_link`, in section 7. `Host.new_code` over a link of ENet fails with the same.

### 3. Algorithms and library

| Job | What |
|---|---|
| Agreeing on a key from a code | CPace, suite `CPACE-RISTR255-SHA512`, [draft-irtf-cfrg-cpace-21](https://www.ietf.org/archive/id/draft-irtf-cfrg-cpace-21.html), in its initiator-responder mode (`transcript_ir`) with the guest as initiator, and the key confirmation of its section 10.4 with HMAC-SHA-512. It came through the IRTF's crypto group. The RFC Editor's page says "In Final Review" |
| Keys for the two directions | HKDF-SHA-512 of CPace's result |
| Each datagram | ChaCha20-Poly1305, [RFC 8439](https://www.rfc-editor.org/rfc/rfc8439) |
| The cookie, and the two keys that come from a ticket | Keyed BLAKE2b |
| The name of a ticket, new in each try | SipHash-2-4 with 16 bytes |

All from [libsodium](https://doc.libsodium.org/), the full library, as its minimal build leaves out the Ristretto group and the long SipHash. No other mix of algorithms is offered or negotiated.

| | Audit | Licence | Size | What speaks for or against it |
|---|---|---|---|---|
| **libsodium** (chosen) | [2017](https://www.privateinternetaccess.com/blog/libsodium-audit-results/), versions 1.0.12 and 1.0.13, no critical flaws. **Not covered:** the Ristretto group (since 1.0.18), HKDF (since 1.0.19) and all changes since | ISC | 279 KB more in one stripped Linux program, once it is called | Has the Ristretto group, which makes CPace short. Vector code for the processor at hand. Has projects for Visual Studio, ARM64 with them |
| [Monocypher](https://monocypher.org/quality-assurance/audit) 4.0.2 | 2020 | BSD-2 or CC0 | One file of 2956 lines | No Ristretto: CPace would need the X25519 suite, whose map takes 255 bits where Monocypher's takes 254. No vector code |
| Blood's `std.crypto` | None | with Blood | 0 | "Do not use them in production" |
| mbedTLS or OpenSSL, for DTLS | Many | Apache-2.0 | Not measured, larger | Certificates, or a shared key that has to be long |

- **Version: 1.0.23,** commit `b31e16007ab367999aa20228e6e47bb069dd0693`, read on 2026-12-25. [Its notes](https://github.com/jedisct1/libsodium/releases/tag/1.0.23-RELEASE) name new guards against jumps that depend on a secret, one of them in the map that CPace uses, for "untested compilers and custom compilation flags". Ours are custom. Against it: it is four days old, and it has new code for inverting numbers of the curve. The draft's vectors come out the same with 1.0.22 and 1.0.23. Slice 2 reads the notes again on its day.
- **CPace itself is not in libsodium.** We write it from the draft, about 60 lines over libsodium's group and hash.
- **Platforms:** Linux was built, without its `configure`: 149 files, and `version.h` from `builds/msvc` staged beside the other headers. libsodium's papers promise Windows and macOS on both processors. Slice 2 was built and run on Linux only. Its flags for the others compile there too, macOS's with Zig and Windows' with clang and MinGW's headers, but nothing was linked with `clang-cl` or run on either: `net-library` in `compat/checks.toml` is still due there.
- **Licences:** ISC asks that its notice goes with the program, and ENet's MIT licence asks the same. `sausage build` writes both to `licenses/` beside a game that has `net` ([ADR 0074](0074-core-and-optional-modules.md)). `sodium.txt` also has the notices of others inside libsodium: its SHA-512, SHA-256 and scrypt are BSD.

### 4. The handshake, in short

Five kinds of message before ENet says a word. [Appendix A](#appendix-a-the-protocol) has every byte, timer, limit and rule.

| | Who | What it does |
|---|---|---|
| HELLO | guest | "I am here", 1200 bytes |
| COOKIE | host | A receipt for that address, 44 bytes. The host keeps nothing. Or a no: other version, full, busy, old ticket |
| START | guest | The cookie, the guest's half of CPace, and which ticket it is, if any. 1200 bytes |
| ANSWER | host | The host's half, and the proof that it knows the code, 119 bytes |
| FINISH | guest | The guest's proof, 84 bytes. ENet's own `CONNECT` goes out right behind it, sealed |

- **Two round trips more** than today, so a join takes about 200 ms longer at a round trip of 100 ms.
- **The host answers less than it was sent,** and works only for an address that has shown it can receive.
- **The host proves itself first.** A guest whose check fails stops with `net.wrong_code`, and still sends a FINISH with a random proof. So the host counts it and has the place back at once.
- **One guess for each join.** The host works out at most 32 STARTs a second, 2.8 million a day, of 2⁴⁰ codes. One address gets 8 at once and then 1 a second. The last 8 of all are kept for addresses that did not try in the last minute, so strangers need some 1,900 real addresses before they keep newcomers out.
- **A dial ends after 8 s,** 2 s before `netcode` gives up with `netcode.host_silent`, so that the better reason is there first.

### 5. The code, and the way back

**The code**

- **The engine draws every code.** `platform.new_link_code()` makes one of 8 random letters, 40 bits, and draws the random bytes itself. A host takes no other: a word that a person thinks up, such as `SUMMER`, is on a list that is tried in minutes.
- **A type makes sure of it.** `new_link_code` gives a `JoinCode`, whose letters are private, and `Sockets.host` and `new_code` take a `JoinCode` and no text. The game shows it with `text()`. So a text box cannot become a host's code: that does not compile. By looks nobody could tell, as `SUMMER22` could have been drawn.
- **It lives in the game's state,** goes into saves and takes with it, and comes back whole. This is also the only way around the type: a game that writes a state by hand and reads it back. Nobody does that by accident. A game draws a new code whenever it begins to host, also when a save that it loaded has one: else two sessions can have the same. The link still refuses what has not 8 letters of the alphabet.
- **Players will notice:** no code of their own, and another one for each session.
- **What a guest types is read kindly.** Spaces, tabs, line ends and dashes go, small letters become capitals. The rest has to be 8 letters of `platform.INVITE_ALPHABET`, which has no I, O, 0 and 1. Who types one of those hears which letter it may be. `connect` does this itself, so no game can forget to, and an empty text box fails with `net.bad_code`. It never joins an open game.
- `invite_code(random, length)` stays for lobbies.
- **A host may change its code during a session,** with `Sockets.new_code(link, code)`. The owner has agreed to that. Who is connected stays, and tickets stay good. Whoever is on the way in with the old code is stopped, so from then on it opens nothing. The same code again changes nothing. So a game says its code to the link in every tick, and after a jump back in time the link follows the state.
- **No diagnostic says the code,** and `read_invite_code`, whose words do repeat what was typed, is not used for it.
- **Odds:** somebody who guesses all the time finds a code once in 2.4 million sessions of 4 hours.

**The ticket**

- **A ticket opens the link without the code.** `netcode` gives each guest a new one in its welcome, 16 random bytes. `netcode` gives the tickets that are good now to the link by itself, with `Net.let_back(tickets)`: at most 128, so two for each of the 64 members that `netcode` allows. Beside each stands the number of its member, and the peer over which that member is connected, or 0. A new list replaces the old one, so the tickets of a member who was kicked are no good at once, also when one is on its way in. A guest comes back with `LinkCode.Ticket(ticket)`.
- **The first hello over a connection by ticket shows the same ticket,** or `netcode` turns the connection away. Else a member could hand its ticket to somebody whom the new code is meant to keep out, and that one could join as a new member. `Net.came_by(peer, ticket)` tells `netcode` how a connection was made, and whether by this very ticket.
- **A hello on a connection that was made by code never carries a ticket.** `netcode` leaves it out by itself, and a host refuses it when the first one has it. In a later one the host looks at no ticket at all (section 7). So whoever poses as the host with the code gets no ticket. It also means that who joins with the code is a new member: its old seat stays with its old self, until that is away for `hold_s`. Until then a full session has no room for it (`netcode.full`).
- **A ticket can be talked down.** Somebody on the way can forge "old ticket", or drop packets. If the player then joins with the code, and that somebody has the code too, it is the host for that guest. *Meanwhile:* the engine never goes from a ticket to the code by itself. After the first "old ticket", or an ANSWER that does not show that the host knows the ticket, the link tries the same ticket once more, 1 s later. This is the link's own doing (`net/csrc/shake.c`), inside the same `connect` and its 8 s. So it is also over before the 10 s after which `netcode` takes a host for silent. So a refusal that somebody forged once, or that came while the host was being loaded anew, does not reach the player. Then the dial is over, and the next one is the game's. The guide says: after `net.no_answer` try the ticket again. After `net.old_ticket`, which now means two refusals, tell the player that the host did not know their seat, that somebody in the way can cause this too, and ask whether to join anew with the code. Whether that is enough is a question for the specialist of question 6.
- **What a stolen ticket opens:** the link, and that member's seat. Whoever uses it gets the next ticket and keeps the seat. The member's own ticket is no good from then on, so it has to join anew with the code, until the host kicks the other one. When the member was connected, it hears that it came back on another connection. A rule that would keep the thief out while the member speaks was tried ([appendix B](#appendix-b-what-was-tried)) and is not in here: the two reviewers of the whole did not agree on it, so it is a question for the specialist.
- **How long a ticket is good:** as long as the session has its member. A member's ticket changes only when it comes in or comes back over a new connection, so one ticket can last the whole session. The session gives a member up `hold_s` after it began to count it as away: when the transport said that the connection ended, or after `silence_s` without a word from it, which is 5 s when the game sets no other, also when the connection still stands. `hold_s` is 60 s, and a game can set 0 to a day. Under `sausage dev` a host keeps a member that has a connection, however long it is silent.
- **A ticket belongs to one session.** A session does not change between open and code, nor between ENet and Steam. The engine writes no ticket to a disk. A game that wants a player back after the program ended has to keep the ticket itself, and to treat it as a secret.
- **An open link takes no tickets** and has no code to change. `netcode` still gives them out there, and a hello on an open link carries one: it brings the member back to its seat, and whoever answers can read it, as everything else on an open link.
- **This part is the youngest.** Two models have read it since, and both found serious faults, which are mended here. It stays the first thing for the specialist of question 6.

### 6. A sealed datagram, and its size

```text
16 u8 · receiver's index u24 · counter u32 · ENet's datagram, encrypted · tag 16          24 bytes more than today
```

- **The first 8 bytes are authenticated too.** The nonce is the counter, which starts at 1. Each direction of each connection has its own key. What ENet sends again is sealed anew, so no nonce comes twice.
- **Replay window: 1024 packets.** At the 90 to 150 packets a second of a busy guest that is 11 to 7 s. It is moved only when the tag was right.
- **No new keys within a connection.** Each connection has fresh ones, which are wiped at its end, so what was recorded cannot be read later with the code. The counter lasts 331 days at 150 packets a second. Shortly before it is spent, or after 2³⁶ forged packets ([RFC 9001](https://www.rfc-editor.org/rfc/rfc9001#section-6.6) sets that number), the connection ends with `net.keys_spent`, and the ticket brings the guest back.
- **A connection stays with its address.** A packet from another address is dropped unopened and counted (`moved`). A guest whose router gives it a new port is lost after ENet's timeout and comes back with its ticket, as today. Following it, as WireGuard does, would let somebody who can copy a packet send the host's stream to a third address, and needs the checks of [RFC 9000 §8.2 and §9.3](https://www.rfc-editor.org/rfc/rfc9000#section-9.3). It can be added later without a change on the wire.

| | Bytes |
|---|---|
| The largest state packet of `netcode` | 1180 |
| ENet's headers, with an acknowledgement in the same datagram or without | 10 to 18 |
| Sealed | 24 |
| UDP and IPv4 | 28 |
| On the wire | **1242 to 1250.** Under 1280, which every IPv6 path carries, and far under 1500 |

- **Our datagrams stay at 1400 bytes at most.** So ENet's own limit goes down to 1376, for the host and for each of its peers, and `platform.MAX_UNORDERED` from **1372 to 1348**. Steam's shim and `netlab` have the same limit and change with it. The send hook drops anything over 1376 and counts it as `too_long`.
- **A guest of ADR 0079's budget** gets 90 packets a second, so 2.2 KB/s more on 75.6. **A host with 7 guests** sends 544 KB/s and not 529, which is 3 %. **A guest sends** 6.3 KB/s and not 4.9.
- `netlab.DATAGRAM_OVERHEAD` goes from 40 to 64, so that its count of bytes stays true.

### 7. The contract

These compile with Blood 0.0.19, in a scratch package beside copies of `core` and `platform`, with everything in full and 6 tests. That another package can neither make a `JoinCode` from a text nor write into one was tried too: the compiler refuses both. One of them fills `LinkInfo` from C.

```blood
/// The code of a session. Only `new_link_code` makes one, so no game can host with a word that somebody thought up.
@derive(Eq, std.Json)
pub struct JoinCode { priv letters: str = "" }
pub fn JoinCode.text(c: JoinCode) -> str                 // for the screen
pub fn new_link_code() -> JoinCode needs { std.sys.Random, platform.Keeper } fails { core.Diagnostic }

/// Who may come in to a host.
pub enum LinkDoor {
    /// Anybody. Nobody outside can read along, but a machine in the middle can pose as the host.
    Open
    /// Whoever knows this.
    Code(JoinCode)
}

/// What a guest shows at the door. An empty box is none of them.
pub enum LinkCode {
    /// Nothing, for a host that is open.
    Open
    /// What the player typed, as it was typed: `connect` reads it.
    Code(str)
    /// What `netcode.Guest.ticket()` gave, to come back, also after the host has changed its code.
    Ticket(Vec<u8>)
}

/// How a connection was made. `Relay`: over a transport without codes of its own, Steam's or `netlab`.
/// `Ticket` is the one that was asked about, `OtherTicket` another one. `Unknown`: there is no such peer.
@repr(C, u32)
@derive(Copy, Eq, std.Json)
pub enum CameBy { Unknown, Relay, Open, Code, Ticket, OtherTicket }

/// A ticket that is good now, whose it is, and over which peer that member is connected. `member` is any number but 0, the same
/// beside all tickets of one member and in every list. `peer` 0: the member is away.
@repr(C)
@derive(Copy)
pub struct BackTicket { pub ticket: [u8; 16], pub member: u32, pub peer: u32 = 0u32 }

/// What is known of who is at the other end.
@repr(C, u32)
@derive(Copy, Eq, std.Json)
pub enum LinkGuard { Unknown, Sealed, Proven }

/// Why a link that was dialed did not come to be, or ended.
@repr(C, u32)
@derive(Copy, Eq, std.Json)
pub enum LinkTrouble { Fine, NoAnswer, WrongCode, OtherVersion, Full, Busy, KeysSpent, OldTicket }
pub fn LinkTrouble.problem(t: LinkTrouble) -> Option<core.Diagnostic>

pub fn read_link_code(text: str) -> str fails { core.Diagnostic }

pub service Sockets {
    fn host(port: u16, max_peers: u32, channels: u32, door: LinkDoor) -> platform.LinkId fails { core.Diagnostic }
    fn connect(address: str, port: u16, channels: u32, code: LinkCode) -> platform.LinkId fails { core.Diagnostic }
    fn info(link: platform.LinkId) -> LinkInfo      // as now, with `guard` and `trouble`, 28 bytes
    /// The code from now on. The same one again changes nothing.
    fn new_code(link: platform.LinkId, code: JoinCode) fails { core.Diagnostic }
    /// The tickets that open the link from now on, in place of those before. When it fails, those before stay. A link that is
    /// open takes none, and does nothing. In `Net` too, where `netcode` calls it: a game with `netcode` never does.
    fn let_back(link: platform.LinkId, tickets: [BackTicket]) fails { core.Diagnostic }
    /// How this peer came, and whether by this ticket: any other one, or none, gives `OtherTicket`. Peer 0 at a host: how
    /// somebody would come in now, so `Open`, `Code` or `Relay`. In `Net` too, without the link.
    fn came_by(link: platform.LinkId, peer_id: u32, ticket: [u8]) -> CameBy
    // the rest as now
}

pub fn join(address: str, typed: str) -> platform.LinkId needs { Sockets } fails { core.Diagnostic } {
    Sockets.connect(address, 7777u16, 4u32, .Code(typed.clone()))?
}
```

| `info` of | `guard` | `trouble` |
|---|---|---|
| a link that hosts | What each peer has to do to get in: `Proven` with a code, `Sealed` when open. Known from the start | Always `Fine`. Who was turned away is in the counters |
| a link that dialed | `Unknown` until the host's proof was good. Then `Proven`, or `Sealed` for `Open`, also after it ended | `Fine` until it fails, then why. Stays `Fine` when a peer leaves in the ordinary way |
| a closed link, or none | `Unknown` | `Fine` |

- **In every live tick** a host with a code calls `new_code` with the code of its state. That is all that the game has to do for the way back.
- **`netcode` gives the list to the link itself,** in every live `Host.hear`, and again in `kick`, `refuse` and `close`: both tickets of each member, its number and its peer, without the heap. No game can forget it. The call is `Net.let_back(tickets)`, which `NetOver(link)` passes on to its link. So it does not need `HostOptions.link`. Over Steam and `netlab` it does nothing.
- **One table, and one way out.** What the host owes a member stands in that member's row and in no queue: its tickets, its peer, its seats, and whether a welcome is owed. `Host.post` reads it there each time, in this order:
  1. **Goodbyes:** each refusal, and the drop behind it.
  2. **The note** for the next build, when a welcome is owed.
  3. **The list,** from the rows as they are now.
  4. **Welcomes,** each with the seats of its member right behind it. Then nothing is owed.
  5. **The note,** as today.

  So a ticket is good at the link before its guest has it. A kick goes out at once. A member who was replaced, reloads twice or is kicked cannot get an old welcome. All of it is over before the game's own rules run, which is where traps come from.
- **When the list cannot be given,** the welcomes stay owed, and the next `hear` tries again. `Host.problem()` has the link's own diagnostic meanwhile, and it is logged once. A member who is owed a welcome is not here yet for the game: `say` to it is false, what goes to all goes past it, `Host.send` tells it no seats, and the news `Back` comes in the tick in which its welcome goes out. So nothing can overtake a welcome.
- **After a trap** (`sausage dev`) the next build finds in the note who is owed a welcome, and sends it with the same ticket and the seats. A new build on trial gives no list, and neither does a host that has not read its note yet. Else an empty list would end what the last build had let in.
- **Every welcome begins anew.** A guest takes each one that comes, whole, and the last one counts. Today a second one is `Broken`. Two reloads before the first reply bring two welcomes with the same ticket and different numbers for the commands: a guest that left out the second would send commands that the host takes for old ones, for some four and a half minutes. The number moves on by 16,384 with each such hello, also when no command has come yet.
- **Who is right when they differ:** the session. The list is a copy for the link. A ticket that is still in the list but no longer in the session gets a connection and no seat.
- **A host with `HostOptions.code` over a link of ENet does not begin.** The first live `Host.hear` that has a link asks `Net.came_by(0, [])`. `Unknown` means that there is no link yet, and it asks again in the next one. When the answer is `Open` or `Code` and the options have a code, nobody is let in, neither by code nor by ticket. Each newcomer is told that the host's game is set up wrongly. `Host.problem()` has the diagnostic from then on, and it is logged once as an error:

```text
netcode.code_on_link
path          HostOptions.code
expected      no code, as a link of ENet has its own
actual        a code, and a link that is open        (or: that has a code. Never the code itself)
did_you_mean  LinkDoor.Code(code) in Sockets.host
fix           give the code to Sockets.host, and leave HostOptions.code out
```

  Under `sausage dev`, members who are there already stay, so that the next build can go on with them.
- **`new_code`** fails with `net.no_code` on a link that is open or was dialed, and with `net.bad_code` for what is none. **`let_back`** fails with `net.no_code` on one that was dialed, and with `net.bad_ticket` for what is none. A list is `net.bad_ticket` as a whole when it has more than 128 tickets or 64 members, the same ticket twice, a member 0, or two peers for one member.
- **`came_by` and the hello,** in `netcode`. The third column is for the first hello of a connection:

| `came_by`, asked with the guest's ticket, says | A guest's hello has that ticket | A host takes the first hello |
|---|---|---|
| `Ticket` | yes | with that ticket |
| `Code` | **no** | without one, as a new member |
| `Open`, `Relay` | yes, if it has one | with one or without |
| `OtherTicket`, `Unknown` | no | no |

- **`came_by` is asked in live ticks only,** as `account_of` is.
- **A member that says hello again over the connection it has** (`Members.greet_again`, after a reload of its game) is known by the connection. The host does not look at a ticket or a code in that hello. It draws no new ticket: the welcome has the one that the member has now, and the one before stays good or not, as it was. So neither a late packet nor a lost welcome can leave the two with different tickets. **No hello is a sign that the welcome came,** as one can be on its way while the welcome is. Only another packet of the member is, and it ends the ticket before. The guest follows the table as always. It came by ticket A and has B since: `came_by(B)` says `OtherTicket`, so its hello shows none. Its last build never read the welcome: `came_by(A)` says `Ticket`, and it shows A, as this may be the first hello that the host reads. Today `greet_again` draws a ticket each time, and forgets the last one when the hello shows none.
- **A guest writes its note before it says anything after a welcome,** as today: `hear` ends with the note, and `send` comes later.
- **The limit on strangers** in `Members.connected` (32, or `max_members` when that is more) does not hold for a connection that came by ticket (`came_by(peer, [])` says `OtherTicket`). Else silent connections could keep a member out whom the link had let in. For those there is a limit of their own, `max_members`, and the link keeps to one for each member. So the note has up to 127 strangers and not 64: it gets another version, and `MAX_NOTE_BYTES` goes from 16 to 20 KiB. With 127 strangers the largest one has room for the commands of 32 players in 16 KiB, too few for its test, and of 151 in 20.
- **`netcode` looks at the ticket or the connection before the code,** in `Members.greet` and `Members.greet_again` ([`members.blood`](../../packages/netcode/src/members.blood)), and gets `Host.new_code`. This is for Steam, where the code is still `netcode`'s: today a member who comes back after a change would be refused. There a ticket counts only for the account that it was given to. `HostOptions.code` becomes an `Option<JoinCode>`, so the rule of section 5 holds on Steam too, where `netcode` lets somebody guess twice a second.
- **`code` has no default,** also not in `net.Endpoint.host` and `connect`. Tests write `.Open`, or draw a code and hand its `text()` to the guest.
- **`platform.Net` gets two calls,** `came_by` and `let_back`. A guest that is not let in hears one `Disconnected` with peer 0, as today when nobody answers, and asks `info(link).trouble` for the reason.
- **`packages/net` keeps its C calls as they are,** with a kind (0 open, 1 code, 2 ticket), the bytes and a length at the end. So a length of 0 never means open. A code that is not 8 letters of the alphabet is refused there too.

### 8. What the player and the developer see

| Code | When | What to do |
|---|---|---|
| `net.bad_code` | empty, not 8 letters, or a letter that codes do not have, before anything is sent | type it again |
| `net.wrong_code` | the host did not show that it has the same code. Most often a slip in typing; it can also be a host that is open, or somebody in the middle | ask the host, and type it again |
| `net.no_answer` | nothing came for 8 s, or nothing more after the host's proof | check address, port, router, and that both have the same build |
| `net.other_version` | the host said so. Ends the dial at once | same build |
| `net.full`, `net.busy` | the host said so, and it was still so after 8 s of asking | wait |
| `net.old_ticket` | twice in one dial, 1 s or more apart, the host said that it does not have that ticket in its list, or did not show that it knows it. Somebody on the way can cause it too | keep it, and ask the player whether to join anew with the code |
| `net.bad_ticket`, `net.no_code` | a ticket that has not 16 bytes, a list that is not in order (section 7); a code or a list for a link that takes none | a mistake in the game |
| `netcode.code_on_link` | `HostOptions.code`, or `Host.new_code`, over a link of ENet, open or not (section 7) | give the code to `Sockets.host`, and a new one to `Sockets.new_code` |
| `net.keys_spent` | see section 6 | connect again |
| `net.no_random` | only from `new_link_code`. Inside the seal, libsodium ends the program when the system has no random numbers, and that is right: there is nothing safe to go on with | try again |

The guide tells a game to ask `info(link).trouble` first and `netcode`'s own problem after it.

**Counters** in `Endpoint.stats()`, its JSON and `net_dev`'s view: `sealed`, `opened`, `forged`, `replayed`, `strange` (not ours), `plain` (ENet without a seal, so an older build), `wrong_codes`, `unfinished`, `turned_away`, `unsaid`, `moved` and `too_long`. **`unfinished` is the one that shows somebody who guesses:** places that ended without a FINISH. A guesser has its answer before that, and need not send one. Appendix A says what counts where. The shim counts the bytes that go to the socket, both ways, with the seal and the handshake. The host logs the first of each sort, and then at most one line in 10 s. There is nothing spatial, so no overlay.

**Older builds.** An old host drops a HELLO without a word, and the guest gets `net.no_answer`. An old guest that dials a new host gives up as today, and the host counts and logs `plain`. HELLO stays 1200 bytes and a COOKIE with a reason 44, and their first 24 bytes never change in any version, so later versions can name each other. The seal's version is its own, and does not change `netcode`'s wire version, which is 3 since [ADR 0089](0089-content-packs-vfs-and-streaming.md), slice 3b.

### 9. Memory

Everything has its size when the endpoint opens: `max_peers + 80` connections of about 600 bytes, and one buffer of 1400 bytes for sending. For a host also 2048 addresses, the last 1024 cookies and 128 tickets, about 90 KB. The seal adds zero steady-state heap allocations, measured independently of existing ENet allocations: 10,000 datagrams sealed and opened, and a handshake, made none.

### 10. Tests, `netlab` and `sausage dev`

- **`netlab` has no cryptography,** so the same seed gives the same report to the byte, as now.
- **The handshake is a machine without a clock, a socket or a random source:** it is given the time, the bytes and the random numbers. So its tests lose, copy and swap packets from a seed.
- **Under `sausage dev`** keys, windows and counters stay in the runner. A reload, a trap or a scrub does not touch them, and `net_dev`'s keep-alive goes through the seal.
- **A build on trial** has its `new_code` and `let_back` kept by the runner, for every link, also one that stays as it is: the newest code and the newest list of each. They count from the moment the build takes over, before anything more is read from a socket, and are forgotten when it does not. For a link that waits for its port (`g_moving` in [`host.c`](../../packages/net_dev/csrc/host.c)) they go to the new host. The runner wipes its copies on all three ways out: taken over, could not host, rolled back.
- **`guard` and `trouble` go on the tape,** as a game may choose its way by them. A live tick that asks `info` writes the pair (link, `3 | guard << 8 | trouble << 16 | ask << 24`) beside today's `SG_SEEN_CLOSED`, when it differs from the link's last one in this tick. `ask` counts the calls for that link in the tick; the 256th and all later ones share the number 255. A tick that runs again takes the newest pair that is not later than its own ask, so asking before and after `poll` gives both answers again. An older take has no such pair and gives `Unknown` and `Fine`. Neither is a secret. The counters are of now, as `peers` is.
- **`SG_MOST_SEEN` goes from 64 to 256,** with the buffers in `net_dev.blood`. A tick that has more says so once, with `net.tape_full`; today it stops without a word.
- **`new_code` and `let_back` do nothing in a tick that runs again.** `netcode` calls `let_back` in live ticks only, so not in a trial.
- **`new_link_code()` keeps its 8 bytes on the tape** under a key of the engine's own, or a tick that runs again would show a code that the link does not have. A key has one piece in each tick, and a new one replaces it. So the piece has all codes that were drawn in that tick, in order, and the third call of a tick that runs again gets the third.
- **`again()` of `net_dev`** gives a tick that runs again the links that it opened. Today it takes every record but `CLOSED` for an opened link, so it has to pass over the new ones too.
- `SAUSAGE_NET_ABI` goes from 3 to 4 in slice 6, and to 5 in slice 8. The game library's core API does not change. The buffer of the state file's view grows from 24,576 to 49,152 bytes, as 64 links with the counters no longer fit.
- **The code is less secret than a password.** The runner wipes it with the link and never logs it. But it is in the state of a game that shows it, and on takes: [ADR 0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md) has what was typed there. So the guide says: another code after a kick. Tickets stay out of all of that, as in ADR 0086: the list goes to the link and nowhere else.

## Threats

| Who | Today | With a code | Open |
|---|---|---|---|
| Listens on the way (open Wi-Fi) | Reads all, takes the seat | Sees addresses, times, sizes. One who can also send can spoil a join before it is proven | The same |
| Sits in the middle and changes packets | Can do anything | Can only drop and delay. One guess at the code for each join | **Can pose as the host, read and change all** |
| Forges an address | Ends connections, uses the host as an amplifier | Costs the host about 5 µs for a HELLO, most of it to send the COOKIE | The same |
| Records now, and learns the code later | Has all | Has nothing | Has nothing |
| Guesses codes | As fast as the host answers | 32 a second in all | – |
| Has stolen a member's ticket | Needs the code too | Takes that member's seat and keeps it. The member has to join anew, with the code | Takes the seat |
| Watches a guest come back | Reads the ticket | Sees that it comes with a ticket, not which: the name is another one in each try. One who can also send can make the ticket look refused | – |

**What this does not protect from:**

- **A host or a guest that cheats.** Both have the keys to what they send and hear. A guest still reads all that it is sent.
- **Somebody who has the code,** and one who has it and sits in the middle. With the code, or at an open host, one can also take every place: with a code one address may have them all, at an open host 8. The places are gone long before the tries are, so the limits on tries do not help against that.
- **Being found.** Whoever joins learns the host's address, and the host learns theirs. Only a relay hides that.
- **Traffic as such.** When, how much and with whom. The size of voice packets can say something about speech.
- **Floods.** Somebody can fill the line. With real addresses strangers can also use up the 32 STARTs a second. Simulated, with senders that keep no step: beside up to 1,500 addresses all new guests got in, beside 2,000 nearly all, beside 2,500 a third, beside 4,000 one in ten. A flood is stronger while it begins, as all its addresses are new then: 1,000 kept out one guest in eleven in the first half minute. Members with a ticket have tries of their own and always got in. Who plays goes on playing.
- **Work without a cookie of its own.** One START that is refused can be sent again and again for 10 s. Each costs the host 2.5 µs with 16 tickets in the list, and 5 with 128, no more than a HELLO that gets its COOKIE. The answers to such STARTs have a limit of their own, so they take nothing from those who say HELLO.
- **A neighbour behind the same router** who uses up that address's tries keeps others there from joining while it goes on, but for those with a ticket.
- **ENet's own timeouts** follow the time of day on Linux and macOS, as they do today. A clock that is set forward can end connections. Nothing of the seal follows it.
- **A machine that is broken into,** memory dumps, or a take that was given away.
- **Quantum computers** that read what is recorded today.

## Costs

Measured on one desktop processor (Ryzen 9 7950X), beside other work, best of many runs. On a slower one expect several times that.

| | |
|---|---|
| Sealing or opening 1192 bytes; 230; 60 | about 1 µs; 0.5; 0.25 |
| A host with 7 guests, by the packets of ADR 0079 | 630 sealed and 420 opened a second: under 1 ms of each second |
| One side of a handshake | 82 µs, so at most 3.9 ms of each second: 32 with a code or open, and 16 with a ticket. In the first second of a flood 6.6 ms, as what was saved up comes on top |
| A HELLO that gets a COOKIE | about 5 µs, most of it to send |
| 8000 made-up HELLOs a second (9.6 MB/s) | 0.7 ms in each poll of a 60 Hz host |
| Finding a ticket among 128 | 2.4 µs |
| A new list in each tick: 16 tickets; 128 | 6 µs; 57 |

## Rollout

Each slice is one task, in this order. Until slice 5 nothing on the wire changes; from slice 5 to 6 every link is `Open`. The specialist's second reading comes after slice 8: only then is the way of a ticket whole, from the session to the link.

| Slice | Scope / files | Needs | Acceptance proof | State |
|---|---|---|---|---|
| **1. One limit** | `MAX_UNORDERED` 1348: `platform/src/types.blood:519`, `net/csrc/enet_shim.h:45`, `enet_shim.c` (`MTU` 1376), `net/src/hostile_tests.blood:324`, `steam/csrc/steam_shim.h:181`, `netlab/src/contract.blood:71`, `:103`, `:123`, `netlab/src/network.blood`, `network_tests.blood:394`, `cli/src/guide.blood:38` | Wave 5 | The transport contract passes in all three: ENet, Steam's fake, `netlab`. Its sizes and piece counts are worked out from the limit (50,000 bytes: 38 pieces, 37 more acknowledgements), not written down | built |
| **2. The library** | `tools/build_deps.ts` (libsodium by commit, headers, `stage`), `tools/lib/licenses.ts` (its text, for `licenses/` as in ADR 0074), `net/package.blood:21` (`libs`), `compat/checks.toml` | Questions 1, 2 | A native check runs RFC 8439's vector and CPace's map on Linux, Windows and macOS. A clean clone, a second run and a copied install all have it. A built game has both notices | built |
| **3. The seal** | `net/csrc/seal.c`, `seal.h`, no socket, no state of a join: CPace, confirmation, keys, tickets' names and keys, sealing, window; `c_sources` | 2, and question 6's first reading | The draft's vectors B.3 with its bad points; all of [appendix C](#appendix-c-the-worked-example). Window: a million counters in any order against a simple model, with its edges and copies. No allocation | planned |
| **4. The handshake** | `net/csrc/shake.c`, `shake.h`: appendix A's tables, given time, bytes and random numbers | 3 | 1000 seeds each with 0, 20 and 40 % loss, copies and swaps: equal keys, or a reason. The same with a place, a host or a code that goes as FINISH comes: in after a second try, or told why. Each byte of each kind changed: no join. No answer longer than its question. The floods of appendix B in simulated time, with senders that keep no step: all in from 1,000 addresses, and all in beside 104,000 made-up HELLOs a second. A code and a list that change while places wait. "Old ticket" once: in at the second try. Twice: over, with two STARTs and no third, and one `Disconnected`. A member comes back to a full host whose place of its own is still up; all members of a full host come back at once; one whose last try is still up dials from another port. The rule of who counts in 20,000 random worlds, with the truth kept beside it: at most `max_peers` count, no member has three places, and "full" is said when it is so and never else. One member with one ticket holds two places at most, whatever it does. Those with the code join and are dropped, more than there are places: members still come back. One refused START, 26,000 times a second: honest HELLOs lose nothing. The clock beyond 2³² ms. A ninth connection from one address at an open host is refused at FINISH. A million pieces of junk, also with good cookies, under the address sanitizer | planned |
| **5. Under ENet** | `tools/build_deps.ts` (two flags, in the stamp), `enet_shim.c`, `links.c`, the C calls' kind, bytes and length (`net_dev` passes open), counters in `ffi.blood` and `endpoint.blood`. Out of the shim go `take_over()` and both places that count against `max_peers`: the seal decides that alone. `netlab.DATAGRAM_OVERHEAD`, `net/src/hostile_tests.blood`, whose client gets the guest's side of the seal | 1, 4 | The contract and the session test over sealed ENet. Each limit of `fix/net-audit` is still reached by a peer that is up, not only `plain` counted. The attacks of appendix B, as tests. A place that is taken from somebody who is leaving, and one that ends for a newer one at the same address: one `Disconnected` each, before the newer one's `Connected`. Both ends captured: every datagram is one of our six kinds, of the right length, 1400 at most. An archive without the flags does not link; clean, warm and copied installs do | planned |
| **6. The contract** | `platform/src/sockets.blood` (with `NullSockets`), `net/src` (`Sockets`, `Endpoint`, `Raw`), `net_dev` (ABI 4, wiping `g_moving`), both guides, all callers: the tests of `net` and `net_dev`, `dev_proof` (`net.blood:41`, `session.blood:332`), `sandbox_netcode/src/wire.blood`, `native_backends`, and the guides' own code (`guide_online.blood:91`, `guide_voice.blood:48`). A code that is written into a program is gone: `CROWN` in `sandbox_netcode` and `ABCD` in `net/src/session_tests.blood` become `new_link_code()`, and the guest gets its `text()`. Marks on ADR 0079 and ARCHITECTURE.md | 5, question 3 | Each code of section 8 but `net.old_ticket` and `net.bad_ticket` comes out of a test that causes it. A fixture shows that a host with a text does not compile. `""` and `" - "` open nothing. A session with a code reads `Proven` at both ends, an open one `Sealed` | planned |
| **7. The tape** | `net_dev/csrc/host.c`, `net_dev.h`, `net_dev.blood`, `new_link_code` | 6 | A refused join, a loop over it, a replay, a reload, a takeover that goes on and one that is rolled back: the same `guard`, `trouble` and code each time. An older take still runs. 64 links fit the view | planned |
| **8. A new code** | `new_code`, `let_back`, `came_by` and `LinkCode.Ticket`, with `net.old_ticket` and `net.bad_ticket`, the last two calls also in `Net`, in `platform`, `net`, `net_dev` (ABI 5) and `voice/src/post.blood`; `Host.new_code`, `HostOptions.code` as a `JoinCode`, `Host.problem` with `netcode.code_on_link`, the order of ticket and code, the rules for the hello, the list before the letters in `Host.hear`, and the limit on strangers, in `netcode/src/members.blood`, `host.blood`, `guest.blood` and `hello.blood`; some 50 places in `netcode`'s tests with `ABCD`, which take a code that one helper draws from fixed random bytes; Steam's sessions; both guides | 7 | After a change a member who is connected stays, one who was away comes back with its ticket, the old code hears `net.wrong_code`, a kicked member `net.old_ticket`. A connection that came by ticket and shows none or another one in its hello is turned away. A hello over a connection by code has no ticket in it, looked for in the bytes, and one that has is refused. A member whose old connection still stands comes back to a full host. The same over Steam's fake. A guest that came by ticket reloads once, twice, and before it read its welcome, then loses the connection and is back each time; a late packet from before the reload changes nothing. A trap after the first note, after the list, after the letters and in the game's own rules, with a guest coming back in between. A host with a code in its options, over an open link and over one with a code: `netcode.code_on_link`, nobody in, and the code is not in its words; over Steam's fake and `netlab` it begins. Two members back at once at a full host. Two reloads before the first welcome: the next command counts. A list that fails, for one tick and for ten: no welcome, no `Back` and `say` false meanwhile, then welcome, seats, `Back`. A kick in the tick in which the welcome is owed. The largest note with 127 strangers. A build on trial leaves the list alone. A loop over the tick of the change changes nothing | planned |
| **9. The proof** | `examples/dev_proof -- --session`, `examples/sandbox_netcode -- --enet`, over a small relay that writes down every byte | 8, and question 6's second reading | A session that says `Proven`, through a reload, a trap, a new code and a return with the ticket. The code, the ticket, its two keys and the player's name in the hello are nowhere in the recorded bytes. Every byte is accounted for: handshake, control, acknowledgements, sent again, the game's own, and 24 for each datagram | planned |

## Alternatives considered

- **DTLS, as in Godot and Unity.** Vetted code for all of it, and the largest library. But it proves names by certificates, and players have neither. With a shared key instead, a short code can be guessed at home from one recorded join.
- **Noise with a long secret (`NNpsk0`).** The simplest and best known, and it would do if nobody ever had to say the code aloud. A secret of 26 characters can only be pasted. It is the way back if CPace turns out to be a mistake: only the handshake would change.
- **CPace first, then Noise with its result.** Two handshakes where one gives keys, both proofs and fresh keys each time.
- **The host's key in the invitation,** as a short hash. 40 bits of a hash can be hit by trying keys, so it has to be long too.
- **Trust on first use,** as in SSH. A host changes for each match, so nearly every use would be the first.
- **Steam's relay or GameNetworkingSockets in place of ENet.** The relay stays the better way to play with strangers. The open library has no accounts without Steam, so it has the same open question, in more code.
- **Blood's `std.crypto`.** No native library, and the same bytes on the wire, so it can take libsodium's place later: slice 3's vectors would test it.
- **Our own `enet_socket_receive`,** in place of `intercept`. It would do the same, with one more name to replace. The loop of `fix/net-audit` is there already and is tested.
- **Codes that players make up,** of 6 letters or more, as this ADR had them first. Players like them. But the most likely words are tried in minutes, and the alphabet stops only those with I and O.
- **Letters that check a code,** so that a made-up one is seen as such. Two more letters for everybody to say, and a program could still work them out.
- **The link draws the code and the game only reads it.** Then nobody could host with a word either. But the code would live outside the state, and a jump back in time or a session over Steam would need a way of its own.
- **A name for each ticket that stays the same.** Simpler by one hash. But who listens would see that two tries are of one guest, and could use the name itself to ask whether that member is back.
- **At most 256 COOKIEs in each 10 ms,** instead of a bucket that fills all the time. Simulated: 50,000 made-up HELLOs a second, in step with the 10 ms, then keep out everybody, and need no real address.
- **Trying a second ANSWER after a bad one,** so that somebody on the same Wi-Fi cannot spoil a join. It would give that somebody more guesses for each join, and CPace is made for one.

## Limits & risks

- **Pre-mortem — the hole is in our C.** The algorithms are vetted, and the lines that join them are not. *Mitigation:* a fixture that two libraries agree on, fuzzing, a handshake that can be tested from a seed, few states, no options, and question 6.
- **Pre-mortem — everybody plays open.** A game ships with `LinkDoor.Open` because it was easier, and players think they are safe. *Mitigation:* no default, `Sealed` is not `Proven`, and the guide begins with a code.
- **Pre-mortem — "it does not connect".** Every fault in a sealed handshake looks like silence. *Mitigation:* a reason for each end, and the counters at the host. A lost port forward still looks like a host that is not there.
- **Pre-mortem — a new ENet.** Its socket call moves or changes, and packets go out in the clear. *Mitigation:* ENet is pinned by commit, an archive without the hook does not link, and slice 5 reads every captured datagram.
- **CPace is not an RFC yet,** and few programs use it. Before slice 3 is merged, compare with the text of that day.
- **IPv4 only,** as `net` is today.
- **Not tried:** Windows and macOS, a real router, a slow processor, and the package's own Blood tests over the sealed shim. The rules as they are now ran in a model without ENet. `netcode`'s part ran as a model of its rules, not as its code.
- **ENet has 4095 peers at most.** Above a `max_peers` of 4031 it has fewer than 64 to spare, and at 4095 none. Then a member may have to wait until its old connection is gone.

## Amended on 2026-12-25

Several times on that day, before the seal was built. The text above and below has all of it already. **No message and no key changed.** Only the cookie, which nobody but its host reads, is worked out over a longer time now.

**When the protocol was written out for the [specialist's brief](../reviews/0095-handshake-brief.md):**

- **Codes:** ~~6 to 32 letters, drawn or typed by the host's player~~. Only drawn ones, of 8 letters, by a type of their own. ~~The alphabet keeps out codes that people think up~~: it kept out only those with I and O.
- **The hello:** ~~it carries the ticket on every connection~~. Not on one that was made by code, and on one that was made by ticket it has to be the same one. `came_by` takes the place of ~~`came_by_ticket`~~.
- **From a ticket to the code** a guest goes only when the player says so. ~~No other member can pose as the host for somebody with a ticket~~: that holds only while the guest insists on it.
- **A stolen ticket:** ~~the thief has the seat until the member is back, or gone for 60 s~~. The thief keeps it. And the ticket is good for as long as its member is connected.
- **A full host** looks at the ticket first, and does not count the member's own old place. ~~It says "full" to a HELLO already~~.
- **At an open host** the 8 places of an address are counted again at FINISH.
- **A START that was refused** can be sent again while its cookie is fresh. ~~It is always a used cookie~~.
- **Scalars** are drawn as CPace's draft recommends, ~~64 random bytes, reduced~~.
- **What is wiped** has `K`, the random bytes and the guest's copies now.
- **Names in CPace:** there are still none, and section 2 says why.
- **Costs:** handshakes take up to 3.9 ms of each second, ~~2.6~~, as those with a ticket were left out.
- **Floods:** the numbers are for strangers. Appendix B now has those who can finish.

**After two models had reviewed the whole:**

- **A guest that came by ticket and loads its game anew** ~~shows no ticket, and the host gives it a new one~~. As it was written, the host turned it away. The rule for the hello is for the first one of a connection, and a later one changes no ticket.
- **The welcome** ~~goes out after the list, as the game calls `let_back`~~: it went out before, in `Host.hear`.
- **Who counts at a full host:** a member counts once. ~~Only the place that stands beside its ticket was left out~~, so when all members of a full host came back at once, some heard "full", and one could shut itself out with its own last try. The shim's own two counts go.
- **The 80 spare places** ~~never run out~~. They did, by connections that the game had dropped. Those make room now.
- **Finishing** has a second try after 2 s. ~~A guest whose place was gone heard nothing more, and ended with `NoAnswer`~~.
- **COOKIEs for refused STARTs** have a limit of their own.
- **Clocks** count in 64 bits. ~~They may go round~~. ~~A `sid` could come twice after 49 days~~: the cookie covers the whole time now.
- **The host remembers 1024 used cookies,** ~~512~~, which was exactly as many as it can need.
- **A ticket's end** counts from when the session takes the member for away, ~~from the end of the connection~~.
- **The specialist's second reading** comes after slice 8, ~~after slice 5~~: the tickets' way was not there yet.
- **13 places** where two builders would have done two things have one sentence each now, most of them in appendix A.

**The user's decisions of 2026-12-25 on what that left open:**

1. **The second paid reading** comes after slice 8. "For friends" stays in the guide until then.
2. **`netcode` gives the list to the link itself.** ~~The game calls `let_back` in every tick~~, which the user had agreed to before: a game could forget it. The order is note, list, welcome, all in `Host.hear`.
3. **A session fails loudly** when a game sets `HostOptions.code` over ENet: `netcode.code_on_link`, in slice 8. ~~Only the guide says so~~.
4. **After "old ticket" a guest tries once more by itself,** before the player is asked about the code. ~~The dial is over at the first one~~.

**When the two models had looked again,** each found new ways around the rule for a full host. Most of the rest came from what the host owed its guests lying in a queue:

- **Who counts at a full host** is one rule now, and the list has the member's number. ~~A place is left out when it came by the newcomer's ticket, or stands beside it, or when its member is back~~. With that a member with two tickets counted twice or heard "full" because of itself, a place that was about to end hid another one, and one member could take all places of a host in 4 s with one ticket.
- **Tries** belong to the member, ~~to the ticket~~.
- **Welcomes** are owed in the member's row and go out in one order, with the seats. ~~A guest leaves out a second welcome with the ticket that it has~~: the last one counts.
- **A list that fails** holds the welcome back. ~~The welcome goes out all the same~~.
- **The note** has room for strangers who came by ticket.

## Appendix A: the protocol

Version 1. All numbers are little-endian. `‖` is one after the other. Offsets are in bytes from 0. Names in `code` are ASCII, without a zero at the end. A length that is not exactly the one given is not that message.

### Messages

| Kind | Length | Bytes |
|---|---|---|
| **HELLO**, guest | 1200 | 0: `1` · 1–4: `SNTS` · 5–6: version · 7: 0 · 8–23: nonce · 24–1199: 0 |
| **COOKIE**, host | 44 | 0: `2` · 1–4: `SNTS` · 5–6: the host's version · 7: reason · 8–23: the guest's nonce · 24–27: time · 28–43: cookie. With a reason other than 0, bytes 24–43 are 0 |
| **START**, guest | 1200 | 0: `3` · 1–4: `SNTS` · 5–6: version · 7: 0 · 8–43: bytes 8–43 of the COOKIE · 44–46: guest index · 47–62: the ticket's name, or 0 · 63–94: `Ya` · 95–1199: 0 |
| **ANSWER**, host | 119 | 0: `4` · 1–3: guest index · 4–19: nonce · 20–22: host index · 23–54: `Yb` · 55–118: `Tb` |
| **FINISH**, guest | 84 | 0: `5` · 1–3: host index · 4–19: nonce · 20–83: `Ta` |
| **DATA**, both | 26 to 1400 | 0: `16` · 1–3: the receiver's index · 4–7: counter · then ENet's datagram, encrypted · last 16: tag |

- **Reasons:** 0 none, 3 other version, 4 full, 5 busy, 7 old ticket: the numbers of `LinkTrouble`. With reason 3 the version is another one than the guest's, with every other reason it is the same. They are hints, as nothing authenticates them; only somebody who saw the nonce can forge one.
- **Nonce:** 16 random bytes, new for each HELLO that begins anew.
- **Time:** the low 32 bits of the host's clock when it made the cookie. The clock counts milliseconds in 64 bits and never goes back: `CLOCK_MONOTONIC`, on Windows `GetTickCount64`. The same clock is for every timer here. Not `enet_time_get`, which is the time of day on Linux and macOS.
- **When a time is over:** as soon as that many milliseconds have passed. So a cookie is good at an age of 9,999 ms and not at 10,000. Timers run before the next datagram is read.
- **Host index:** the low 13 bits are the place in the table, the high 11 a count that starts at random and goes up by one for each START that was worked out.
- **Guest index:** 24 random bits. The host only repeats it.

### Cryptography

| | |
|---|---|
| Cookie | BLAKE2b, 16 bytes, key: 32 random bytes made when the endpoint opens, over `sausage net cookie` ‖ version u16 ‖ the guest's IPv4 address, 4 bytes as on the wire ‖ its port u16, little-endian as all numbers here ‖ nonce ‖ time as u64. The host works out the whole time from its clock and the 32 bits in START. So a cookie is good for its 10 s and never again, and no `sid` comes twice |
| A ticket's two keys | BLAKE2b, key: the 16 bytes of the ticket. The name key: 16 bytes, over `sausage net 1 ticket name`. The secret: 32 bytes, over `sausage net 1 ticket key`. The host works both out when it is given the list, and does not keep the ticket. A place that came by ticket keeps the name key, and `came_by` compares it with that of the ticket that it is asked about. A guest's link does the same |
| A ticket's name in START | SipHash-2-4 with 16 bytes of result (`crypto_shorthash_siphashx24`), key: the name key, over `sid`. So it is another one in each try |
| `PRS` | The code after reading, 8 bytes of ASCII. For `Open`, no bytes. With a ticket, its secret |
| `CI` | `sausage net 1`, and with a ticket `sausage net 1 ticket` |
| `sid` | Bytes 8–43 of START: nonce ‖ time ‖ cookie, 36 bytes |
| `ADa`, `ADb` | Bytes 0–62 of START, and bytes 0–22 of ANSWER |
| Generator, `Ya`, `Yb`, `ISK` | The draft's sections 8.1 and 8.3 and `transcript_ir`. Each secret scalar as section 8.3 recommends: 32 random bytes, with the top 4 bits of the last one cleared. A bad encoding or the neutral element ends it: the return of `crypto_scalarmult_ristretto255` says so, and is looked at for `Ya` and `Yb` too. Not `is_valid_point`, which takes the neutral element |
| `mac_key` | SHA-512(`CPaceMac` ‖ sid ‖ ISK), all 64 bytes of it. libsodium's one-shot HMAC takes only 32, so its `init` call is the one to use |
| `Ta`, `Tb` | HMAC-SHA-512(mac_key, lv_cat(`Ya`, `ADa`)) and (mac_key, lv_cat(`Yb`, `ADb`)), 64 bytes each |
| Keys | HKDF-SHA-512 of `ISK`, empty salt, 32 bytes each, info `sausage net 1 guest to host` and `sausage net 1 host to guest` |
| DATA | ChaCha20-Poly1305 (IETF). Nonce: 4 zero bytes ‖ counter as u64. Additional data: bytes 0–7. The function that seals refuses the counter `0xFFFFFFFF` by itself |

- `Ta`, `Tb`, cookies and names are compared with `sodium_memcmp`, and a name with all of the list, so that the time does not say which ticket it was.
- **A ticket is 16 random bytes** of the system, as `netcode` draws them. The link cannot see whether they are good, so a game that makes its own has to do the same.
- **What reason 7 tells:** that a ticket is not in the list, to somebody who has the ticket. Nobody else can make a name to ask with, but one time in 2¹²⁸. A START that was listened to can be sent again. Was it worked out, then its cookie is used, and it does nothing. Was it refused, then its cookie stays good for the rest of its 10 s, and it may be worked out once: that costs one try, and the ANSWER goes to the guest, who drops it. Who can do that is on the way, and could as well forge a START of its own. To remember refused ones would mean to keep something for strangers.
- All random bytes come from `randombytes_buf`, never from a tape.
- **Wiped** with `sodium_memzero`, by whoever holds it:

| Who holds it | What | Until |
|---|---|---|
| Either end, inside one call | The random bytes of the scalar, the generator, `K`, `ISK`, `mac_key`, HKDF's middle value, and the states and buffers of SHA-512, HMAC and BLAKE2b that had any of them or a ticket. The draft's section 10.3 says that `K` must not get out. The host's scalar too | the call ends, also when it fails |
| A guest that is Starting | Its scalar | ANSWER is worked out, or this try is over, for whatever reason |
| A guest that is Finishing | Both keys | this try is over, for whatever reason. Once it is up: the link is closed |
| A guest's link | The code, the ticket's secret, and the ticket as it came | it is up or over |
| A guest's link | The ticket's name key, for `came_by` | the link is closed |
| A place that waits | `Ta` as expected | FINISH is checked |
| A place | Both keys, and the name key of its ticket | the place is free, so for one that the game dropped after its last 5 s |
| A host's link | The code, both keys of each ticket, the cookie's key | they are replaced, or the link is closed |
| The runner | The codes and lists of a build on trial | the build took over, could not host, or was rolled back |
| `netcode` | Its tickets, in the list for the link and in its note | they are replaced, the member is gone, or the session is closed |

- **What is not wiped:** the game's own copies of the code and the ticket, texts and lists that Blood has given back to the heap, and the welcome in ENet's queue. `free` alone is no wiping, and we do not say that it is.
- Nothing is kept across a start of the program: every endpoint makes a new cookie key, every connection new keys and a counter from 1. A reload of the game touches none of it.

### The host

It has `max_peers + 80` places in its table. Each is free, *waiting* (for FINISH), *up*, or *leaving*: the game dropped its peer, and the last reliable packets go out for 5 s more (`LEAVE_MS`).

| It hears | It does |
|---|---|
| HELLO or START, 1200 bytes, `SNTS`, but another version | COOKIE with reason 3 |
| HELLO, and byte 7 and bytes 24–1199 are 0 | COOKIE with a cookie, also when the host is full, as this may be a member who comes back. Keeps nothing |
| START, and byte 7 and bytes 95–1199 are 0 | The eight steps below |
| FINISH for a waiting place, with its index, nonce and address | `Ta` wrong: count `wrong_codes`, free the place. Right, but step 4 or 5 would refuse it by now: free the place, COOKIE with that reason. Else: up |
| The same FINISH for a place that is up | Nothing, and it is not counted: the guest sent it again before it heard the host |
| DATA for a place that is up or leaving, from its address | Counter 0, seen, or 1024 or more behind the newest: `replayed`. Bad tag: `forged`. Else mark it, and ENet reads it |
| Anything else | Drop. `plain` counts what has `0x8F` in the first byte `& 0x8F` and `0xFF` in the second, as ENet's `CONNECT` begins. `moved` counts DATA for a place that is up or leaving from another address, and `strange` all others |

**START, in this order:**

1. A cookie that is 10 s old: drop, `turned_away`. A wrong one: drop, `forged`.
2. A cookie among the last 1024 used: when a waiting place has the same bytes 0–94, send its ANSWER again; else drop, `replayed`.
3. A name that is not 0: find its ticket. None, or the link is open: reason 7.
4. More than `max_peers` would count: reason 4.
5. The link is open, and 8 or more of the others who would count are at this address, whatever their port: reason 5.
6. No try left: reason 5. Both limits that hold for this START are looked at before anything is taken from either.
7. Take a free place. There is none: that of whoever has waited or been leaving for longest, if that is 1 s or more. ENet's peer of one that was leaving ends with `enet_peer_disconnect_now`. Else reason 5.
8. Only now it costs something. Take the tries, note the cookie as used, write the address and the time into the table, count the index up. Then work out CPace, send ANSWER, and wait for FINISH. A bad `Ya` frees the place again, counts as `forged`, and what it cost stays spent.

Each START that hears a reason counts as `turned_away`, and so does a FINISH that hears one.

**Who counts.** One rule, and the rest follows from it:

> Each place that is up is a member's or a stranger's. A member counts once, however many places it has. A stranger counts once for each. At no moment do more than `max_peers` count.

- **Whose a place is:** one that came by ticket is its member's, by the number beside that ticket in the list. So is one whose peer the list names. It stays that member's as long as the list has the member, also when its ticket is no longer in there. Every other place is a stranger's.
- **When a newcomer hears "full":** when more than `max_peers` would count once it is up and what ends for it has ended. This is worked out at START, and again at FINISH with the newest list. So a member never hears "full" because of itself or of its own connections. A place that is waiting or leaving does not count.
- **What ends when a place comes up,** at once, before the next datagram is read: every place at the same address and port whose START was worked out earlier, in whatever state, as it is the same socket; and every other place of the same member that is up, but not the one whose peer the list names. So a member has two at most: the one that the session speaks over, and one on which it is coming back.
- **What a new list does:** a place that waits and came by a ticket that is not in it is freed. When a member is not in it any more, its places that are up end. The one that the list before named does not: it is a stranger's from then on, until the game drops it.

What ends here takes the place of `take_over()` in the shim, which would compare made-up addresses. If the game knew the peer of a place that ends, it hears one `Disconnected` for it, before the `Connected` of the newer one. For one that it had dropped it hears nothing more.

**Limits**

- **Tries for those with the code, or at an open host:** an address has 8, and gets 1 back each second. All together have 16, and get 32 back each second. The last 8 are for *new* addresses: nothing was worked out for them in the last 60 s, or nothing since one of their places came up, by code or at an open host. 2048 addresses are remembered, without their ports; a new one takes the place of the one whose last try is the oldest. At most 1,936 STARTs are worked out in a minute, so none is forgotten early.
- **Tries for those with a ticket:** each member has 4, whichever of its tickets it uses, and gets 1 back each second. All members together have 16, and get 16 back each second. They cost the address nothing, and a flood of others does not touch them. A new list leaves the tries of a member that was in the old one, so a new ticket brings no new tries.
- **COOKIEs, two limits:** those that answer a HELLO, and all with reason 3: at most 256 at once, and 26 back each millisecond. Those that refuse a START or a FINISH: at most 64 at once, and 4 back each millisecond. When none is left nothing is sent, and `unsaid` counts it; the HELLO is then not read any further.
- **All of these are counted in thousandths, in whole numbers,** and fill with the clock's milliseconds.
- **The numbers fit.** At most 512 STARTs are worked out in 10 s, and 1024 used cookies are remembered. At most 80 are worked out in the first second of a flood and 48 in each one after.
- **A new code** frees the places that wait and came with the old one. Who is up is dropped by the game and not by the link, but for members that a new list no longer has (above).
- **`unfinished`** counts a waiting place that ended without a FINISH: after its 10 s, for another START in step 7, or by a new code or list. One that ends for a newer place of the same socket does not count.

### ENet

- **Made-up addresses:** at a host a connection has `host = index of its place + 1` and `port = 1`. A guest has one connection and dials `host = 1`, `port = 1` with `enet_host_connect`. The send hook finds the endpoint by its socket. A guest's sends everything to the address that was dialed; a host's looks up the place.
- **The seal alone decides who comes in.** `may_knock()` and `next_event()` no longer count against `max_peers`. `may_knock()` still finds a peer of ENet for a `CONNECT`, and when there is none it ends the oldest unfinished one, or else the oldest that is leaving, as today.
- **One peer for each connection.** Once ENet has a peer for a connection, a further `CONNECT` in it is dropped before `may_knock()`, and `duplicatePeers` is 1.
- **When a place is freed:** waiting for 10 s; up for 5 s without a `CONNECT`; leaving for 5 s; its ENet peer is gone, however that came about, as ENet can reset one without an event. This is looked at in every `serve()`.
- **Room:** ENet has 64 peers more than `max_peers`, up to its own limit of 4095.
- **Closing an endpoint:** ENet's goodbyes go out sealed, then its host is destroyed, then everything is wiped.
- **Keys spent:** at 4096 packets before the end of the counter, or 2³⁶ bad tags, which each connection counts in 64 bits, it ends as one that the shim cuts off, so the goodbye still goes out. The last number is never used. A guest says `KeysSpent` also when the newest counter that it heard is within 4096 of the end.
- Timers run in every `serve()`, so in `sausage_net_poll` and in `sausage_net_service`, before ENet and after it. One call reads at most 4096 datagrams, which is no limit for a whole tick.

### The guest

It hears only the address that it dialed. The name is looked up in `connect`, as today.

| State | Sends | Goes on when |
|---|---|---|
| **Asking** | HELLO, every 250 to 300 ms | COOKIE with reason 0: works out `Ya`, to **Starting**. Reason 3: over. Any other is dropped |
| **Starting** | The same START, every 250 to 300 ms | ANSWER with its index and nonce. `Tb` right: to **Finishing**, and a reason that it remembers is forgotten. Wrong: one FINISH with 64 random bytes as `Ta`, then over, `WrongCode`, or *old ticket* (below) when it came with one. A COOKIE with reason 7, if it came with a ticket: *old ticket*. With reason 3: over. With reason 4 or 5: remembers it, waits 1 s, and is **Asking** with a new nonce. 2 s without an ANSWER: **Asking** at once, with a new nonce |
| **Finishing** | The same FINISH, every 250 to 300 ms. After the first, `enet_host_connect` once, in the same `serve()` | The first good DATA: **Up**. A COOKIE with reason 4 or 5: remembers it, ENet's peer is reset, the keys are wiped, and it is **Asking** again after 1 s, with a new nonce. 2 s without good DATA: ENet's peer is reset, the keys are wiped, and it is **Asking** at once, with a new nonce |
| **Up** | What ENet sends | ENet's own timeouts count from here |

- **A COOKIE counts** only with the nonce of this try. With reason 0 its version is 1. With another reason its bytes 24–43 are 0; with reason 3 its version is not 1, with 4, 5 and 7 it is. Everything else is dropped.
- **The 50 ms** are drawn anew each time, so that nobody can send in step with a guest.
- **Whatever a state does not name is dropped and changes nothing:** a second COOKIE with reason 0, a second ANSWER, a reason that is not in the list, or anything while it waits its 1 s. The new nonce counts from the start of that wait.
- **DATA** is taken in **Finishing** and **Up**, by the host's rules for index, counter and tag.
- **Old ticket:** the first time in a dial, the guest wipes this try, waits 1 s, and is **Asking** with a new nonce and the same ticket. It waits for that second and for nothing else: no message can call it back sooner. The second time in the same dial it is over, `OldTicket`. So it is one more try and not a loop, whatever other reasons come in between.
- **The second try has what is left of the 8 s,** and no time of its own. When they end first, the trouble is not `OldTicket`: the first refusal is not remembered. Until it is over the game hears nothing of either.
- **A `Yb` that is refused** counts as a wrong `Tb`.
- **8 s after `connect`** a guest that is not up is over, whatever it waits for. Its trouble is the reason that it remembers, or `NoAnswer`. So one that heard "busy" and then got as far as Finishing ends with `NoAnswer`.
- **Over** means: ENet's peer is reset, keys and scalar are wiped, and the game gets exactly one `Disconnected`, with peer 0.
- **Lost or swapped:** a `CONNECT` that comes before its FINISH is dropped, and ENet sends it again after 500 ms.
- **A place that is gone** when its FINISH comes, as it was given to another, or as the host was started anew: the guest hears nothing, tries again after 2 s, and is in or is told why. One whose code or ticket was changed in that moment hears `WrongCode` or `OldTicket`. A new try is a new START, so it costs a try.
- **A late refusal** from an earlier copy of the same START can reach a guest that is Finishing already. It costs that guest 1 s and a new try. The place that it leaves behind ends when the new one comes up.

## Appendix B: what was tried

Throwaway programs, not committed, on one Linux machine: three in C with libsodium 1.0.23, and two small ones without cryptography.

- **The first** had some 200 dense lines for the seal and the handshake, under a copy of `enet_shim.c` from the updated baseline with ENet 1.3.18, on real sockets. It had the rules from before both [amendments](#amended-on-2026-12-25). Its results are in the first table. They are about the seal, ENet and the hook, which did not change.
- **The second,** of the first amendment, had the rules for START and FINISH alone. The third takes its place.
- **The third** has all rules as they are now, with the cryptography, in virtual time and without ENet: only its `CONNECT` and the answer are there, each sent again after 0.5, 1.5 and 3.5 s as ENet does. All other tables are from it. The same program can switch single rules back, so "before" and "now" differ in nothing else. The changed bytes and the junk ran clean under the address and undefined-behaviour sanitizers, the rest in shorter runs.

**With ENet, on real sockets, by the first rules:**

| Tried | Result |
|---|---|
| A connection; 50,000 bytes reliably; 1348 bytes unordered each way | Whole. Largest datagram 1400. Neither the code nor the text in the captured bytes |
| A copy, a copy from another port, a changed byte, 4 forged goodbyes, 2000 made-up FINISHes | All dropped, each under its counter. Both ends stay up |
| 8 more `CONNECT`s inside one connection | One place taken |
| Wrong code; code against open, both ways | `WrongCode` at once, one `Disconnected`, the host counted it, holds nothing, and its game heard nothing |
| A guest that asks for datagrams of 4096 bytes | Both ends use 1376. Largest datagram 1400 |
| 100 HELLOs from anybody | 120,000 bytes in, 4,400 out |
| START with another address's cookie; twice with its own; another START with a used cookie; padding not 0 or cut | No answer and no work; the same ANSWER, worked out once; no answer; no answer |
| 60 packets in a second from an honest guest, beside 500 to 8000 a second of junk, empty ones, or HELLOs | All heard in their own tick, but for 3 of 60 beside 8000 empty ones a second |
| The same beside 8000 a second of 4097 bytes | 1 of 60. That is 262 Mbit/s: the socket's buffer is full before anybody reads |
| 3 hosts in one process, 7 guests each, all dialing at once from one address | All 21 in after 10 to 16 ms, nothing mixed up |
| An eighth guest | `Full`; in 0.5 s after somebody was dropped |
| A guest whose port changes | Its packets are dropped as `moved`; both ends say `Disconnected` after 5.6 s; a new dial is in |
| The same socket dials again, one place | With a wrong code the old connection stays. With the right one it ends, and the new one is in after 0.5 s: the model ended the old one only after the call, so the first `CONNECT` was lost. Appendix A's rule is stricter |
| The counter near its end, the guest's or the host's | Both ends told, the guest with `KeysSpent` |
| Two guests at one moment for the last place | One is in; the other never hears `Connected`, and ends with `Full`. 3 of 3 |
| A new code while a member plays and another guest waits with the old one | The member stays and is heard. The other one is not let in. The old code hears `WrongCode`, the new one is in |
| A ticket after that change; one that was never given; one at an open host | In, and the host knows that it came by ticket; `OldTicket`; `OldTicket` |
| A ticket taken from the list while its place waits, and afterwards | Not in; `OldTicket` |

**One join, by the rules as they are now.** 1000 seeds each, in the first three rows half by code and half by ticket, one-way 20 to 80 ms, up when the guest has ENet's answer:

| Lost, and as many sent twice | Up, average | Without the second try of Finishing |
|---|---|---|
| 0 % | 1000, 0.6 s | 1000, 0.6 s |
| 20 % | 999, 1.2 s | 993, 1.2 s |
| 40 % | 929, 2.8 s | 900, 2.5 s |
| Its place is given away as FINISH comes, 0 and 20 % | 1000, 2.7 s; 996, 3.7 s | 0 |
| The host is started anew in that moment, 0 and 20 % | 1000, 2.7 s; 998, 3.7 s | 0 |
| The code changes in that moment | 0, all hear `WrongCode` | 0, all hear `NoAnswer` |

Those that are not up say `NoAnswer`, and all that are up have the same keys. A second try after 3 or 4 s was no better.

| Tried | Result |
|---|---|
| Each byte of each of the six kinds changed, every time it passes, with a code and with a ticket | No connection in 7,996 runs |
| A million pieces of junk at a host and a guest, a quarter of them STARTs behind a good cookie with something changed | None let through, no answer longer than its question |

**"Old ticket" and the second try.** 1000 seeds each, by ticket:

| | 0 % lost | 20 % | 40 % | Without the second try, 0 % |
|---|---|---|---|---|
| The ticket is good, one refusal is forged | 1000 in, 1.7 s | 998, 2.6 s | 893, 4.1 s | 0 in |
| One ANSWER is forged | 1000 in, 1.7 s | 996, 2.6 s | 874, 4.1 s | 0 in |
| The ticket comes into the list 0.5 s late | 1000 in, 1.7 s | 1000, 2.3 s | 905, 3.3 s | 0 in |
| A new host as FINISH comes, which has the list | 1000 in, 2.7 s | 998, 3.7 s | 820, 5.0 s | 1000 in, 2.7 s |
| The ticket is no good | `OldTicket` after 1.4 s | after 1.9 s | after 2.9 s, 2 `NoAnswer` | after 0.2 s |
| Every START gets a forged refusal | `OldTicket` after 1.3 s, two STARTs | 1.7 s, two | 2.4 s, two | 0.2 s, one |

**Members who come back to a full host** of 8, all from new ports, 25 ms away, 200 runs each. "Before" is the count that left out only the place beside the ticket. "Now" is the rule with one owner for each place:

| | Before | Now |
|---|---|---|
| Two at once | 400 of 400, 1.4 s at most | 400 of 400, 0.2 s |
| All eight at once | 1,400 of 1,600 | 1,600 of 1,600, 0.2 s |
| The same with 20 % lost | 1,211 of 1,600 | 1,600 of 1,600 |
| The same beside 40 addresses that have the code | 1,400 of 1,600 | 1,600 of 1,600, and none of the 40 took a place |
| One whose last try is up at the host, and who dials from another port, three times | 0 of 200 | 200 of 200 |

At most 16 places were up at once, and 16 peers of ENet in use. Of the 6,078 welcomes in the runs of "now", none went out before the link had its ticket.

**Who counts, in every order of events.** A program goes through all worlds of a small host that can be reached: START by code or by any ticket in the list, FINISH, `CONNECT`, hello, a member who speaks, is lost or is removed, the list, the drops. There are two members with two tickets each, and strangers. It has no time and no limits on tries, so whatever could happen next does. Beside the rule it keeps who really holds each place, and the rule does not see that. It looks for four faults: more than `max_peers` count; one member has three places; "full" is said though there is room, or not said though there is none; the session forgot a connection.

| Places, addresses with port, STARTs that wait | The rule | Worlds | Faults |
|---|---|---|---|
| 1, 3, 1 | before | 97,424, all | more than one counts; a member hears "full" because of itself; drops lost in a trap |
| 2, 3, 1 | before | the first 6,000,000 | these, a member with three places, and strangers who hear "full" though there is room |
| 1, 3, 2 | now | 1,929,062, all | none |
| 1, 2, 3 | now | 4,015,264, all | none |
| 2, 3, 1 | now | 7,065,342, all | none |
| 3, 3, 1 | now | 26,340,558, all | none |

So the program finds the faults in the old rule that the two reviewers had found. Without any one of its parts the rule of now fails too: one owner for each place, the count after the replacement, one place besides the named one, and what a new list ends.

**The same with the real handshake,** in 20,000 random worlds of 1 to 3 places, with 931,059 STARTs, 78,514 returns by ticket, and 173,193 times "full": no fault. The rule before said "full" 235 times in 2,000 worlds though there was room, and had more than `max_peers` count, and members with three places, in there too.

**One member with one ticket and no code against a host of 40 places,** for 60 s. It comes back, opens another connection by the ticket that it came with, says nothing there, speaks on the first one so that this ticket goes, and begins again:

| | Before | Now |
|---|---|---|
| Places that it had | All 40 after 3.9 s | 2 |
| New guests by code beside it; another member by ticket | 0 of 54; 0 of 54 | 54 of 54; 54 of 54 |

**What the session owes its guests.** A small model of `netcode`'s rules, without ENet or cryptography: one member, and in any order reloads of either end, lists that fail, lost connections, late packets, and traps after the note, after the list, after the welcomes and in the game's rules. At the end the guest has to have a welcome, the host's ticket, its seat and the roster that the game says on `Back`, and its next command has to count.

| Rules | Worlds in which all went well |
|---|---|
| Now | 60,000 of 60,000, with 293,623 returns and 420,644 reloads of the guest |
| Now, but the welcome goes out before the list | 19,767 of 20,000: the others were told `OldTicket` |
| Now, but it goes out though the list failed | 19,855: the same |
| Now, but the note does not say who is owed a welcome | 16,813 |
| Now, but after a trap the welcome goes out without the seats | 18,419 |
| Now, but the game may speak to a member who is owed a welcome | 16,674: the roster came first |
| Now, but a guest leaves out a second welcome with the same ticket | 14,256: its commands count as old |
| Now, but a hello is a sign that the welcome came | 15,029: most were told `OldTicket` |

A trap in `netcode` itself, before its first note of a tick, is not in there. It loses the hello that was read in that tick, as today.

**Floods.** Honest guests from new addresses dial one after another, 25 ms away. "Addresses" are real ones that start and never finish, once a second each where nothing else is said. Each varies its time by 10 %, so that they keep no step: in step they leave gaps, and an earlier draft took those for safety. The flood has run for 65 s before the first guest dials, but where it "begins", there it is 1 s.

| Beside | In |
|---|---|
| 64, 1,000 or 1,500 addresses; 40 with 50 STARTs a second each; 300 with 4 | 500 of 500, in 0.15 s |
| 2,000 | 194 of 200, 2.1 s on average |
| 2,500; 3,000; 4,000 | 36 of 100; 26 of 100; 10 of 100 |
| 2,000 or 4,000, for members with a ticket | 200 of 200, in 0.15 s |
| A flood that begins, in the first half minute: 100; 300; 1,000 | 100 of 100; 100 of 100, after 6.8 s at most; 91 of 100 |
| 1,000 that begin, for members with a ticket | 100 of 100, in 0.15 s |
| 1,000 that send for 40 s and rest for 61 s, again and again | 400 of 400 |
| 50,000 or 104,000 HELLOs a second from made-up addresses (up to 1 Gbit/s), spread or in step | 400 of 400, 0.2 to 0.9 s on average |
| One START that is refused, sent again 26,000 times a second behind one cookie | 160 of 160, new guests and members, in 0.15 s |
| The same, 104,000 times a second | 60 of 60, in 0.15 s. When both sorts of COOKIE had one limit: 0.8 s on average, 3.1 at most |

A minute has 32 × 60 = 1,920 tries, and that is where the limit is. The numbers beyond it are a little better than an earlier draft had: its programs always let the honest guest come last in each millisecond. The simulated host hears every datagram. A real one loses some before it reads them, when its socket's buffer is full.

At a full host, beside those 104,000 a second, 5 of 15 guests end with `NoAnswer` and not with `Full`. With one limit for both it was 1 of 15. We take that: to get in matters more than to hear why not.

**Those who can finish,** as they have the code, or as the host is open. Each address starts once a second, from a new port each time, and finishes. It lets go of its place after 5 s, as it never sends a `CONNECT`. One that does send it can stay, and then the places are gone for good.

| Places | Beside | In |
|---|---|---|
| 8 | 4 addresses with the code; 8; 16 | 185 of 200; 144 of 200; 111 of 200 |
| 40, as `netcode.places` gives for 8 members | 32 addresses with the code; 48; 64 | 180 of 200; 163 of 200; 140 of 200 |
| 40, open | 4 addresses; 8; 16; 32 | 200 of 200; 200 of 200; 198 of 200; 180 of 200 |

All that were turned away heard `Full` and not `Busy`. So it is the places that run out, and not the tries. (An earlier draft had far fewer in: its program gave up when a guest was refused at FINISH, where the real one asks again.)

**Those who finish, connect, and are dropped by the game,** as their hello is no good. Each is leaving for 5 s. 40 places, 8 of them members':

| Beside | Before: such places make no room | Now |
|---|---|---|
| 32 addresses, for members with a ticket | 200 of 200, 0.8 s on average | 200 of 200, 0.15 s |
| 100, for members with a ticket | 179 of 200, 2.2 s | 200 of 200, 0.15 s |
| 100, for new guests | 167 of 200, 2.5 s | 194 of 200, 1.9 s |
| 300, for members; for new guests | 53 of 100; 42 of 100 | 100 of 100; 56 of 100 |

**A rule against stolen tickets, tried and not taken:** a START by ticket hears "busy" while the member's present connection still speaks, which is when a good datagram came over it in the last 2 s.

| | Without the rule | With it |
|---|---|---|
| Somebody with the ticket of a member who is connected and speaks | In, 200 of 200 | Not in, 0 of 200, `Busy` |
| The member itself, whose program died 0.1 s before | In after 0.2 s | In after 2.4 s, and with 20 % lost 4.0 s on average and 7.9 at most |

## Appendix C: the worked example

Made by two authors: ours in C with libsodium 1.0.23, and a reviewer's in plain Python, written from this text and the draft alone. The same to the byte, for the code, the ticket and an open link. The reviewer's had no SipHash; we added that from its paper, and its authors' first test vector comes out. After the second amendment both were run again for every line below: only the cookie at the end is another one, and the open link has its `ISK`, "ping" and "pong" too.

Given: nonce `00` to `0f`; time 1000; cookie `10` to `1f` (set by hand, for this example); guest index `0x0a0b0c`; host index `0x002000`; the two scalars of the draft's appendix B.3. "ping" goes from guest to host and "pong" back, each with counter 1.

**With the code** `KQ7M2XVP`:

```text
START 0-94  03534e5453010000000102030405060708090a0b0c0d0e0fe8030000101112131415161718191a1b1c1d1e1f0c0b0a00
            0000000000000000000000000000000af1d063139624f8f1d9bf79bff8d6d3c061072ebedb8fac068eefe8bb94ab1d
ANSWER      040c0b0a000102030405060708090a0b0c0d0e0f002000f8588fb351cd9ceeac6217f8438fc3bcbdc72ad0c88ccc6a14
            b82b385e2eb0019e213c6f624f16fc1c4b30efdb9f65a5d4ed65683f5bb23bb2b96fef12f5ba4625cc60d4e8e8dfbd5b
            762b689135f71ac8e1a2b785ae6b0f57fcfa7150ffdd54
ISK         54ebaa3651827c3d5eb2293bef742f4c4f4c67b081249e6f74619af01c38774a29b13bfe42a254048b0a6bb0f51ef1fc
            99a5f5adb9f79d2c3a7810a84ea9d055
Ta          aea701cddc3365fb133c721bcc600187ae65cd2859ecaac91e276b7810379774ddb888ff4d3778b56dfb8aa9e13852b3
            edd47efbededb8b721c74cc70561552f
guest→host  09756e0aa85a160b14af0da1cb4ae0eb30cdf13da35596adcf666569a5965eae
host→guest  f03c5b7ef66dc235e42e84a96b370b95d83d8ec21bc696980acf92d721b5a7e0
"ping"      1000200001000000f9c2325657a5c7a1e73997fbe92952eabbe4d1c9
"pong"      100c0b0a0100000047b8af5eb57e599e80d933c5fe51670d48d5c7af
```

**With the ticket** `40` to `4f`:

```text
name key    ad7c313295cb4eef8f7dd85e2bed29a2
secret      b51b18150e29230f9cb4c64b748c9df287e892c23a79de227764eac672619287
START 0-94  03534e5453010000000102030405060708090a0b0c0d0e0fe8030000101112131415161718191a1b1c1d1e1f0c0b0a4a
            f6544b277dbc1c527ee148cc20ea39dc774ecfde9b5dffff5a5a08615b36620cee386376c713e5c746b0f54164e827
ANSWER      040c0b0a000102030405060708090a0b0c0d0e0f002000f8aecc8e145f3326522b2d4995172d860a44848e4b5ea2ca3b
            b06f97eab67c388f4fb055dc5b2863fd364c46faca0a88c47e637bf5a71e8dea85b5a9fd401a92fd5c407e162d88aafd
            584f36967fbd1f5d90bb12d5463a1482bd0695c95e71cd
ISK         9acf0cc2b9bbf3204598dc42734807bd92c66d77f96df3c07b4642fcbd9852e31efe2806d3e1b9470692799d58e501dc
            b3e5df92b28c2046987f6dbdd0c1c5f1
Ta          93fa2e212753e85b8090e4a6c018dad0c7c4234fa6a9e4a124a34111a7411e19da254f63f485ecbe24d560a675245423
            741d8f168d6e4bbc28fd581096cfae67
guest→host  75b6a5ddd602bd89d2efeedbd1d710f66d5b515689860d0eeca51d145cc73988
host→guest  647ef8e5f710adff7cf6d8a95fbc42561a4bd7035276bfe38ea3af0f50046655
"ping"      10002000010000007f08511077342a7c83c6aab187ad5be763c06010
"pong"      100c0b0a01000000089885e1f00fc7597a14dc941a284110658f14ce
```

**Open:**

```text
START 0-94  03534e5453010000000102030405060708090a0b0c0d0e0fe8030000101112131415161718191a1b1c1d1e1f0c0b0a00
            000000000000000000000000000000f85e59b63b40225d8c5ce29eaa48b5b6ba492daf38e4d480b499b66d2f53c322
ANSWER      040c0b0a000102030405060708090a0b0c0d0e0f0020007416d23379abe0f50e1e20e9a696aa983724ed8eed9aa32e9c
            d24fc97ad4ae2e6fb85ebf0d17ff42bc3d49165e979fd28e74790001d81c6021ade531ea1a4adfad33edfd7228c58d9b
            fd2e3da61bdee603914750ca32921fb6da9cef7b27df9d
ISK         fc4bfc45cc09a67187bdc6ad97aafde05d66ccc4c8ba8a413a2674171343a0fcf996fdf337e1ddea2c5024786f7cf0c8
            12cdf5aa104d40b391909ae402a9a3bd
Ta          f9e2444e500d5c5ecc1afc6fcc78a337e011a4de22bdea0d79c8b10a8e2c72d4a92fc8c172531f43116694fe0d5d6726
            dc44125bff5edd474e4051bd23beb1c2
guest→host  6b574bafbecaacc14a3d6096d07b606cbdfdcee3d686de8dfbfe2539c6e0764d
host→guest  3cb707361c9580f974e230e7d440a2820d7317b4838abd52e24e98d9551055ea
"ping"      100020000100000008bf60d78df75f2e5b4cd6bf10255bf4552cc2d8
"pong"      100c0b0a01000000f53e586d66c269f8477f382099c4e4897bc1798c
```

And a cookie: key `00` to `1f`, address 127.0.0.1, port 7777, the same nonce, and the time 1000 as u64: `8037a88308eaa3d14e5b5772e9aa6020`.
