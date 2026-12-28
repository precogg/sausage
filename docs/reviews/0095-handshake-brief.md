# Brief for a Cryptographic Review: Joining a Game with a Short Code

- **Date:** 2026-12-25, changed twice on the same day: section 4 says how
- **State:** designed, simulated with throwaway programs, not built. The review comes before the code.
- **What we ask first:** may we build this as it is written here? Yes, no, or yes with changes. The questions are in [section 3](#3-what-we-want-answered), and what we know to be open is in [section 6](#6-what-is-open).

This file is meant to be enough on its own. It takes the protocol from our design record, "ADR 0095", appendix A. Beside it you need only the CPace draft that is named in section 2.

## 1. What it is for

**Sausage** is a game engine. One player's machine is the *host* of a session, and the others, the *guests*, connect to it directly over UDP and IPv4. There is no company server, no account and no certificate. All packets of play go through **ENet**, a small C library for reliable and unreliable messages over UDP. ENet has no cryptography, and a forged packet of 10 bytes ends a connection.

The players have one thing in common: a **code** such as `KQ7M-2XVP`. The host's program draws it at random, and the host's player reads it out over the phone or in a chat. This design makes three things of it:

1. Both ends prove to each other that they know the code, and get fresh keys.
2. Every datagram of ENet is sealed with those keys, so ENet sees nothing that a stranger wrote.
3. A player who lost the connection comes back with a **ticket** from the host, without the code. The host may have changed its code since.

**The attacker** can read, drop, delay, copy, change and forge any datagram, and has many real addresses and many machines. We tell apart one who is *on the path* (can read and send) from one who is not. The attacker does not have the code, unless we say so.

**What we want to protect:**

- the content of play, voice and chat, also when the code gets known later;
- that nobody gets in without the code or a ticket;
- that nobody without the code poses as the host;
- running connections from forged packets;
- the host from being used as an amplifier, and from being kept busy cheaply.

**What we do not try to protect:**

- players from each other: a host or a guest that cheats, or gives the code away;
- somebody who has the code, or an *open* host. A host may open its game without a code. Then datagrams are sealed all the same, but anybody may join, and a machine in the middle can pose as the host;
- who talks to whom, when, and how much;
- against somebody who fills the line, or an attacker on the path who spoils a join. Such a join fails with a message and is tried again;
- a machine that is broken into, and recordings from quantum computers.

**Words:** *up* means that a connection is proven and in use. *Leaving* means that the game has dropped it, and its last reliable packets still go out for 5 s. A *place* is one entry in the host's table of connections. The *link* is the layer described here. The *session layer* is the one above ENet, which knows members and their seats in the game.

## 2. The protocol

Version 1. One fixed suite, nothing is negotiated. All primitives come from libsodium 1.0.23, full build. We write CPace itself over libsodium's Ristretto group and hash, as libsodium has no CPace.

**CPace** is [draft-irtf-cfrg-cpace-21](https://www.ietf.org/archive/id/draft-irtf-cfrg-cpace-21.html), suite `CPACE-RISTR255-SHA512`, initiator-responder, with the guest as initiator and the key confirmation of its section 10.4.

All numbers are little-endian. `‖` is one after the other. Offsets are in bytes from 0. Names in `code` are ASCII, without a zero at the end. A length that is not exactly the one given is not that message.

### 2.1 The flow

```text
guest                                                            host
  HELLO   nonce                                    ─────────▶    keeps nothing
          ◀─────────    COOKIE  nonce, time, cookie               (cookie = MAC over address, nonce, time)
  START   the same, guest index, ticket's name, Ya ─────────▶    checks the cookie, spends a try, works out CPace
          ◀─────────    ANSWER  host index, Yb, Tb                the place is now "waiting"
  FINISH  host index, Ta                           ─────────▶    checks Ta, the place is now "up"
  DATA    sealed                                   ◀────────▶    DATA    sealed
```

The guest sends its first DATA right behind FINISH. The host proves itself first, with `Tb`.

### 2.2 Messages

| Kind | Length | Bytes |
|---|---|---|
| **HELLO**, guest | 1200 | 0: `1` · 1–4: `SNTS` · 5–6: version · 7: 0 · 8–23: nonce · 24–1199: 0 |
| **COOKIE**, host | 44 | 0: `2` · 1–4: `SNTS` · 5–6: the host's version · 7: reason · 8–23: the guest's nonce · 24–27: time · 28–43: cookie. With a reason other than 0, bytes 24–43 are 0 |
| **START**, guest | 1200 | 0: `3` · 1–4: `SNTS` · 5–6: version · 7: 0 · 8–43: bytes 8–43 of the COOKIE · 44–46: guest index · 47–62: the ticket's name, or 0 · 63–94: `Ya` · 95–1199: 0 |
| **ANSWER**, host | 119 | 0: `4` · 1–3: guest index · 4–19: nonce · 20–22: host index · 23–54: `Yb` · 55–118: `Tb` |
| **FINISH**, guest | 84 | 0: `5` · 1–3: host index · 4–19: nonce · 20–83: `Ta` |
| **DATA**, both | 26 to 1400 | 0: `16` · 1–3: the receiver's index · 4–7: counter · then ENet's datagram, encrypted · last 16: tag |

- **Reasons:** 0 none, 3 other version, 4 full, 5 busy, 7 old ticket. With reason 3 the version is another one than the guest's, with every other reason it is the same. Nothing authenticates them. They are hints, and only somebody who saw the nonce can forge one.
- **Nonce:** 16 random bytes of the guest, new for each HELLO that begins anew. A HELLO that is sent again has the same.
- **Time:** the low 32 bits of the host's clock when it made the cookie. The clock counts milliseconds in 64 bits and never goes back.
- **When a time is over:** as soon as that many milliseconds have passed. So a cookie is good at an age of 9,999 ms and not at 10,000. Timers run before the next datagram is read.
- **Host index:** 24 bits. The low 13 are the place in the table. The high 11 are a count that starts at random and goes up by one for each START that was worked out.
- **Guest index:** 24 random bits. The host only repeats it.

### 2.3 Codes

- 8 letters of `ABCDEFGHJKLMNPQRSTUVWXYZ23456789`, each drawn at random: 40 bits. The engine draws it from the operating system's random source.
- A game cannot host with a code that a person made up. A drawn code is a type of its own in the program, which only the engine's function makes.
- What a guest types is read kindly: spaces, tabs, line ends and dashes are dropped, and small letters made capitals. Then it has to be 8 of these letters.
- A game draws a new code whenever it begins to host. The host may also change it during a session. Who is up stays up. Places that wait for FINISH and came with the old code are freed.

### 2.4 Tickets

A ticket is 16 random bytes from the operating system. This is its life:

1. The session layer gives each guest a new ticket in its welcome, over the sealed connection, each time it joins or comes back over a new connection. A guest whose program loads anew over the same connection hears the one that it has once more.
2. The host keeps that ticket, and the one with which the guest came, until the guest's first packet after the welcome. That is for a welcome that gets lost. After the packet only the new one is good, so until then two are. A hello is not such a packet: one can be on its way while the welcome is.
3. A ticket is good as long as the session has its member, which can be the whole session. The session gives a member up a time after it began to count it as away: when the transport said that the connection ended, or after 5 s without a word from it, which a game can change, also when the connection still stands. That time is 60 s, unless the game sets another, from 0 to a day. When a member is kicked, its tickets are no longer good.
4. In every tick of the game the host gives the link the list of all tickets that are good now, at most 128. Beside each stand the number of its member and which connection that member has now, if any. The new list replaces the old one, and places that wait and came with a ticket that is not in it are freed. The list goes to the link before the welcome goes out, so a ticket is good before its guest has it. When the two differ, the session is right: a ticket that only the list still has gets a connection and no seat.
5. A guest that comes back dials with the ticket instead of the code. The first message of the session layer, the *hello*, then has the same ticket once more, sealed. The link tells the session layer how a connection was made, and whether by this very ticket. When the first hello of a connection has none, or another one, the connection is turned away. A later hello over the same connection changes no ticket, whatever it shows.
6. **A hello on a connection that was made by code never has a ticket,** and a host refuses the first hello that does. (Later ones change no ticket, see 5.) Who joins by code is a new member.
7. The program never goes from the ticket to the code by itself. After the first "old ticket" the guest tries the same ticket once more in the same dial, after 1 s (2.8). When that fails too, the dial is over. The game is told to try the ticket again after silence. After "old ticket", which means two refusals, it tells the player that the host did not know their seat, and that somebody in the way can cause this too. It joins with the code, as a new member, only when the player says so. The guest keeps the ticket until it is in. The engine writes no ticket to a disk; a game that does has to treat it as a secret.

An open host takes no tickets at the link. There the hello carries the ticket, if the guest has one, and it brings the member back to its seat. Whoever answers can read it, as everything else on an open link.

### 2.5 Cryptography

**The cookie.** 16 bytes of BLAKE2b, key: 32 random bytes made when the host opens, over:

```text
"sausage net cookie" ‖ version u16 ‖ guest's IPv4 address, 4 bytes as on the wire ‖ its port u16 ‖ nonce ‖ time u64
```

The host works out the whole time from its clock and the 32 bits in START. So a cookie is good for its 10 s and never again. The host works out no two STARTs with the same `sid`, as it remembers the cookies that it used. Two HELLOs with the same nonce in the same millisecond do get the same cookie.

**From a ticket,** on both sides:

```text
name_key = BLAKE2b, 16 bytes, key: ticket, over "sausage net 1 ticket name"
secret   = BLAKE2b, 32 bytes, key: ticket, over "sausage net 1 ticket key"
name     = SipHash-2-4 with 16 bytes of result, key: name_key, over sid
```

The name in START tells the host which ticket it is. It is another one for each `sid`. The host works out the names of its whole list and compares them all with a constant-time function, never stopping early.

**CPace.** `lv_cat` puts before each of its arguments that argument's length, in LEB128. All lengths here are under 128, so that is always one byte.

| | With a code | With a ticket | Open |
|---|---|---|---|
| `PRS` | the code, 8 bytes of ASCII | `secret`, 32 bytes | no bytes |
| `CI` | `sausage net 1` | `sausage net 1 ticket` | `sausage net 1` |

```text
sid = bytes 8–43 of START = nonce ‖ time ‖ cookie                       36 bytes
ADa = bytes 0–62 of START                                               63 bytes: header, sid, guest index, ticket's name
ADb = bytes 0–22 of ANSWER                                              23 bytes: kind, guest index, nonce, host index
DSI = "CPaceRistretto255"
pad = zero bytes, max(0, 128 − 1 − len(lv_cat(PRS)) − len(lv_cat(DSI))) of them

g   = ristretto255 element derived from SHA-512(lv_cat(DSI, PRS, pad, CI, sid))
Ya  = ya · g,   Yb = yb · g                                             each scalar: 32 random bytes, the top 4 bits of the last one cleared
K   = ya · Yb = yb · Ya                                                 a bad encoding or the neutral element ends it
ISK = SHA-512(lv_cat("CPaceRistretto255_ISK", sid, K) ‖ lv_cat(Ya, ADa) ‖ lv_cat(Yb, ADb))

mac_key = SHA-512("CPaceMac" ‖ sid ‖ ISK)                               all 64 bytes
Ta      = HMAC-SHA-512(mac_key, lv_cat(Ya, ADa))                        64 bytes
Tb      = HMAC-SHA-512(mac_key, lv_cat(Yb, ADb))                        64 bytes

guest_to_host = HKDF-SHA-512(ISK, empty salt, info "sausage net 1 guest to host", 32 bytes)
host_to_guest = HKDF-SHA-512(ISK, empty salt, info "sausage net 1 host to guest", 32 bytes)
```

**DATA.** ChaCha20-Poly1305 (IETF). Nonce: 4 zero bytes ‖ counter as u64. Additional data: bytes 0–7 of the datagram, so its kind, the index and the counter.

- `Ta`, `Tb`, cookies and names are compared in constant time.
- All random bytes of the link are from libsodium's `randombytes_buf`.
- The return of `crypto_scalarmult_ristretto255` is looked at in all three places, for `Ya`, `Yb` and `K`.
- **Wiped** with `sodium_memzero`, by whoever holds it:

| Who holds it | What | Until |
|---|---|---|
| Either end, inside one call | The random bytes of the scalar, the generator, `K`, `ISK`, `mac_key`, HKDF's middle value, and the states and buffers of SHA-512, HMAC and BLAKE2b that had any of them or a ticket. The draft's section 10.3 says that `K` must not get out. The host's scalar too | the call ends, also when it fails |
| A guest that is Starting | Its scalar | ANSWER is worked out, or this try is over, for whatever reason |
| A guest that is Finishing | Both keys | this try is over, for whatever reason. Once it is up: the link is closed |
| A guest's link | The code, the ticket's secret, and the ticket as it came | it is up or over |
| A guest's link | The ticket's name key, as the session layer may ask by which ticket the connection was made | the link is closed |
| A place that waits | `Ta` as expected | FINISH is checked |
| A place | Both keys, and the name key of its ticket | the place is free, so for one that the game dropped after its last 5 s |
| A host's link | The code, both keys of each ticket, the cookie's key | they are replaced, or the link is closed |
| The tool that reloads a game while it is being made | The codes and lists of a new build that is still on trial | the build took over, could not host, or was rolled back |
| The session layer | Its tickets, in the list for the link and in its note | they are replaced, the member is gone, or the session is closed |

- **What is not wiped:** the game's own copies of the code and the ticket, texts and lists that the game's language has given back to the heap, and the welcome in ENet's queue. `free` alone is no wiping, and we do not say that it is.
- Nothing is kept across a start of the program. Each start of a host makes a new cookie key.

### 2.6 Counters and the window

- Each direction of each connection has its own key and its own counter, u32, which starts at 1. What ENet sends again is sealed anew with the next counter.
- **Window:** 1024 packets. Counter 0, one that was seen, or one that is 1024 or more behind the newest is dropped. The window moves only when the tag was right.
- **No new keys within a connection.** It ends 4096 packets before the counter's end, or after 2³⁶ bad tags, which are counted in 64 bits. The function that seals refuses the last number by itself. The guest then joins again with its ticket. At 150 packets a second the counter lasts 331 days.
- **A connection stays with its address.** DATA from another address and port is dropped unopened.

### 2.7 The host

It has `max_peers + 80` places in its table. Each is free, *waiting* (for FINISH), *up*, or *leaving*: the game dropped its peer, and the last reliable packets go out for 5 s more.

| It hears | It does |
|---|---|
| HELLO or START, 1200 bytes, `SNTS`, but another version | COOKIE with reason 3 |
| HELLO, and byte 7 and bytes 24–1199 are 0 | COOKIE with a cookie, also when the host is full, as this may be a member who comes back. Keeps nothing |
| START, and byte 7 and bytes 95–1199 are 0 | The eight steps below |
| FINISH for a waiting place, with its index, nonce and address | `Ta` wrong: count `wrong_codes`, free the place. Right, but step 4 or 5 would refuse it by now: free the place, COOKIE with that reason. Else: up |
| The same FINISH for a place that is up | Nothing, and it is not counted: the guest sent it again before it heard the host |
| DATA for a place that is up or leaving, from its address | Counter 0, seen, or 1024 or more behind the newest: `replayed`. Bad tag: `forged`. Else mark it, and ENet reads it |
| Anything else | Drop and count |

**START, in this order:**

1. A cookie that is 10 s old: drop, `turned_away`. A wrong one: drop, `forged`.
2. A cookie among the last 1024 used: when a waiting place has the same bytes 0–94, send its ANSWER again; else drop, `replayed`.
3. A name that is not 0: find its ticket. None, or the link is open: reason 7.
4. More than `max_peers` would count: reason 4.
5. The link is open, and 8 or more of the others who would count are at this address, whatever their port: reason 5.
6. No try left: reason 5. Both limits that hold for this START are looked at before anything is taken from either.
7. Take a free place. There is none: that of whoever has waited or been leaving for longest, if that is 1 s or more. Else reason 5.
8. Only now it costs something. Take the tries, note the cookie as used, write the address and the time into the table, count the index up. Then work out CPace, send ANSWER, and wait for FINISH. A bad `Ya` frees the place again, counts as `forged`, and what it cost stays spent.

Each START that hears a reason counts as `turned_away`, and so does a FINISH that hears one.

**Who counts.** One rule, and the rest follows from it:

> Each place that is up is a member's or a stranger's. A member counts once, however many places it has. A stranger counts once for each. At no moment do more than `max_peers` count.

- **Whose a place is:** one that came by ticket is its member's, by the number beside that ticket in the list. So is one whose peer the list names. It stays that member's as long as the list has the member, also when its ticket is no longer in there. Every other place is a stranger's.
- **When a newcomer hears "full":** when more than `max_peers` would count once it is up and what ends for it has ended. This is worked out at START, and again at FINISH with the newest list. So a member never hears "full" because of itself or of its own connections. A place that is waiting or leaving does not count.
- **What ends when a place comes up,** at once, before the next datagram is read: every place at the same address and port whose START was worked out earlier, in whatever state, as it is the same socket; and every other place of the same member that is up, but not the one whose peer the list names. So a member has two at most: the one that the session speaks over, and one on which it is coming back.
- **What a new list does:** a place that waits and came by a ticket that is not in it is freed. When a member is not in it any more, its places that are up end. The one that the list before named does not: it is a stranger's from then on, until the game drops it.

So the older place of a member who comes back stays until the session layer has read the hello on the new one. Then the session layer tells it why, and drops it.

**Limits**

- **Tries for those with the code, or at an open host:** an address has 8, and gets 1 back each second. All together have 16, and get 32 back each second. The last 8 are for *new* addresses: nothing was worked out for them in the last 60 s, or nothing since one of their places came up, by code or at an open host. 2048 addresses are remembered, without their ports; a new one takes the place of the one whose last try is the oldest. At most 1,936 STARTs are worked out in a minute, so none is forgotten early.
- **Tries for those with a ticket:** each member has 4, whichever of its tickets it uses, and gets 1 back each second. All members together have 16, and get 16 back each second. They cost the address nothing, and a flood of others does not touch them. A new list leaves the tries of a member that was in the old one, so a new ticket brings no new tries.
- **COOKIEs, two limits:** those that answer a HELLO, and all with reason 3: at most 256 at once, and 26 back each millisecond. Those that refuse a START or a FINISH: at most 64 at once, and 4 back each millisecond. When none is left nothing is sent, and `unsaid` counts it; the HELLO is then not read any further.
- **All of these are counted in thousandths, in whole numbers,** and fill with the clock's milliseconds.
- **The numbers fit.** At most 512 STARTs are worked out in 10 s, and 1024 used cookies are remembered. At most 80 are worked out in the first second of a flood and 48 in each one after.
- **A new code** frees the places that wait and came with the old one. Who is up is dropped by the game and not by the link, but for members that a new list no longer has (above).
- **`unfinished`** counts a waiting place that ended without a FINISH: after its 10 s, for another START in step 7, or by a new code or list. One that ends for a newer place of the same socket does not count.
- **A place is freed** when it has waited 10 s, was up for 5 s without a connection of ENet in it, was leaving for 5 s, or its connection of ENet is gone.

Names in `code` such as `turned_away` are counters that the host's owner can read.

### 2.8 The guest

It hears only the address that it dialed.

| State | Sends | Goes on when |
|---|---|---|
| **Asking** | HELLO, every 250 to 300 ms | COOKIE with reason 0: works out `Ya`, to **Starting**. Reason 3: over. Any other is dropped |
| **Starting** | The same START, every 250 to 300 ms | ANSWER with its index and nonce. `Tb` right: to **Finishing**, and a reason that it remembers is forgotten. Wrong: one FINISH with 64 random bytes as `Ta`, then over, `WrongCode`, or *old ticket* (below) when it came with one. A COOKIE with reason 7, if it came with a ticket: *old ticket*. With reason 3: over. With reason 4 or 5: remembers it, waits 1 s, and is **Asking** with a new nonce. 2 s without an ANSWER: **Asking** at once, with a new nonce |
| **Finishing** | The same FINISH, every 250 to 300 ms. After the first, ENet begins to connect, and its datagrams go out as DATA | The first good DATA: **Up**. A COOKIE with reason 4 or 5: remembers it, ENet's peer is reset, the keys are wiped, and it is **Asking** again after 1 s, with a new nonce. 2 s without good DATA: ENet's peer is reset, the keys are wiped, and it is **Asking** at once, with a new nonce |
| **Up** | What ENet sends | ENet's own timeouts count from here |

- **A COOKIE counts** only with the nonce of this try. With reason 0 its version is 1. With another reason its bytes 24–43 are 0; with reason 3 its version is not 1, with 4, 5 and 7 it is. Everything else is dropped.
- **The 50 ms** are drawn anew each time, so that nobody can send in step with a guest.
- **Whatever a state does not name is dropped and changes nothing:** a second COOKIE with reason 0, a second ANSWER, a reason that is not in the list, or anything while it waits its 1 s. The new nonce counts from the start of that wait.
- **DATA** is taken in **Finishing** and **Up**, by the host's rules for index, counter and tag.
- **Old ticket:** the first time in a dial, the guest wipes this try, waits 1 s, and is **Asking** with a new nonce and the same ticket. It waits for that second and for nothing else: no message can call it back sooner. The second time in the same dial it is over, `OldTicket`. So it is one more try and not a loop, whatever other reasons come in between.
- **The second try has what is left of the 8 s,** and no time of its own. When they end first, the trouble is not `OldTicket`: the first refusal is not remembered. Until it is over the game hears nothing of either.
- **A `Yb` that is refused** counts as a wrong `Tb`.
- **8 s after it began** a guest that is not up is over, whatever it waits for. Its trouble is the reason that it remembers, or `NoAnswer`. So one that heard "busy" and then got as far as Finishing ends with `NoAnswer`.
- **The random FINISH** after a wrong `Tb` is there so that the host counts a slip in typing, and has the place back at once.
- **Lost or swapped:** a `CONNECT` that comes before its FINISH is dropped, and ENet sends it again after 500 ms.
- **A place that is gone** when its FINISH comes, as it was given to another, or as the host was started anew: the guest hears nothing, tries again after 2 s, and is in or is told why. One whose code or ticket was changed in that moment hears `WrongCode` or `OldTicket`. A new try is a new START, so it costs a try.
- **A late refusal** from an earlier copy of the same START can reach a guest that is Finishing already. It costs that guest 1 s and a new try. The place that it leaves behind ends when the new one comes up.

### 2.9 Worked examples

Given: nonce `00` to `0f`; time 1000; cookie `10` to `1f` (set by hand, for this example); guest index `0x0a0b0c`; host index `0x002000`. The scalars are those of the draft's appendix B.3:

```text
ya          da3d23700a9e5699258aef94dc060dfda5ebb61f02a5ea77fad53f4ff0976d08
yb          d2316b454718c35362d83d69df6320f38578ed5984651435e2949762d900b80d
```

"ping" goes from guest to host and "pong" back, each with counter 1.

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

## 3. What we want answered

Most important first. Where we have an opinion, it is in brackets, so that you can disagree with it.

### A. The way back with a ticket (2.4, 2.5)

This is the youngest part of the design, and the one with the fewest readers.

1. Is it sound to use a ticket as `PRS`, by way of keyed BLAKE2b, and to tell it from a code by `CI` alone? [We think so. With 128 random bits CPace is more than it needs, but it saves a second handshake.]
2. **Can a ticket be talked down to a code?** Somebody on the path can forge reason 7, or drop packets. If the player then joins by code, and that somebody has the code too, it is the host for that guest. Point 1 of section 6 has what we do meanwhile. Is a clear question to the player enough, or should a guest with a ticket never fall back while the ticket could still be good?
3. **What should become of a stolen ticket?** Whoever uses it keeps the seat. Point 2 of section 6 has our proposal.
4. Does the name in START give anything away? We want a listener to learn that a guest comes with a ticket, but neither which one nor that two tries are of one guest. The guest computes the name over a `sid` that a false host may choose in part, as COOKIE is not authenticated.
5. What does it give an attacker that reason 7 and ANSWER can be told apart, for a START that was listened to, passed on, or changed in its `Ya`? The name does not cover `Ya`. A reviewer would hash it in, so that a changed START is refused before any work. [We left it: who can change a START can forge reason 7 as well, and the guest ends in the same way. For the host it is not the same: it works out CPace for a changed START, at the cost of one of that member's tries.]
6. Is it right that the host may change the code while tickets stay good, and that a kick needs both a new list and a new code?
7. Who counts at a full host (2.7) is a rule of ours, so that a member is never kept out by its own connections. Can somebody with one good ticket, or with the code, use it to hold more places than one, or to push others out?
8. What exactly may we tell a game about a connection that is open, one that was made by code, and one that was made by ticket? And what of that still holds after the game was loaded anew, went back in time, or came from a saved file?

### B. How CPace is used

1. **Entropy and guesses.** A host works out at most 32 STARTs a second that did not come with a ticket, and each tests one code of 2⁴⁰. Somebody who guesses all the time finds it once in 2.4 million sessions of 4 hours. With 10,000 hosts under attack at their limits, one of them falls after 40 days on average. Are 8 letters enough? One more is one constant.
2. **What a wrong code tells.** The host sends `Tb` before it has seen any proof. We take it that one START tests exactly one code, that nothing can be tested later from a recording, and that the same holds for a false host towards a guest: one code for each dial. Is that so, with our `sid`, our random FINISH, and the answers that are sent again?
3. An attacker need not send a FINISH. The host then sees a place that ran out, not a wrong code. We count those apart. Is there more to do?
4. Is an empty `PRS` for open hosts sound, as a plain key exchange without authentication? The same `CI` serves open and code. [A reviewer would give open hosts a `CI` of their own. We see no pair of inputs that could be taken for the other, as `lv_cat` writes the length of `PRS`.]
5. We take `mac_key` and HKDF's input both from `ISK`. Is that clean?
6. Do we get what we claim about the past: who records now and learns the code later has nothing?

### C. Binding of identities and transcript

1. There are no names of parties in CPace's inputs, and point 3 of section 6 says why. Is that right here? What follows, for two hosts with the same code, for one program that is host and guest at once, and for somebody who passes a join on from another address?
2. `sid` is the guest's nonce, the host's time, and a MAC under the host's key. The host puts no randomness of its own in it. Is that a good enough session id for the proof that the draft leans on? As the MAC covers the whole time and used cookies are remembered, a host works out no two STARTs with the same `sid` between its start and its end. A guest cannot check that.
3. HELLO and COOKIE are covered only by what of them is in `sid`, and by the version in START. Refusals are not covered at all. Is there an attack on the version, once there is a second one?
4. Is anything left out of `ADa` and `ADb` that should be in?
5. `Ta` proves the whole transcript only by way of `mac_key`. Is that enough?

### D. Datagrams, nonces, replay

1. Fresh keys for each connection and direction, the counter as nonce, the header as additional data, a window of 1024, an end after 2³⁶ bad tags. Is there a way to use a nonce twice, or to make either end take a packet that was not sent to it?
2. The host takes DATA only from the address that it knows, and the guest only from the one that it dialed. When does that help, and when does it hurt?
3. The guest sends DATA before it has heard from the host after FINISH. We see no harm in it, as `Tb` was good by then.
4. There are no new keys within a connection, which can last a day. Would you want them?

### E. Floods

1. Does the cookie do what it should: no state and little work for an address that has not shown that it can receive? The host never answers with more bytes than it was sent.
2. In our simulation new guests get in beside up to 1,500 real addresses that start and never finish, a third beside 2,500, and one in ten beside 4,000. Members with a ticket always got in. Is the rule for new addresses sound, or do you know a cheaper way around it? This is about strangers. Who has the code, or comes to an open host, can finish and take the places: at a host with 40 places, 180 of 200 new guests got in beside 32 such addresses that let go of each place after 5 s, and 140 beside 64. Who keeps its places leaves none. The tries were never what ran out. We see no remedy but to change the code.
3. Is it worth it to compare all 128 names in constant time, or is that a cost without a use? A START with a made-up name costs the host 5 µs with a full list, and can be sent again for as long as its cookie is good. Would you use one keyed hash for all, BLAKE2b, in place of SipHash for the names?

### F. The library

1. libsodium's audit of 2017 is older than its Ristretto group, its HKDF and the new code in 1.0.23 for inverting numbers. We compile it ourselves, with our own flags, for Linux, Windows and macOS. Do you know of anything there that we should look at?
2. How would you make sure that `sodium_memzero` and our wiping survive each of these compilers? What evidence would you accept?
3. Which of our examples and vectors should stay as tests for good, so that a later version or another library can be held against them?

## 4. What was reviewed already, and what that is worth

- **All of it was done by AI models.** Models wrote the design, reviewed its text in two rounds, and wrote the programs that tried it. The project's owner accepted the design. No cryptographer has seen it.
- **Two implementations agree** to the byte on the examples of 2.9: one in C with libsodium, and one in plain Python, which a reviewing model wrote from the text and the draft. (The hash for a ticket's name was added to it by the model that wrote the design.) The draft's own vectors for this suite come out right too. This shows that the text can be followed. It does not show that the design is secure: both could have made the same mistake with the draft, and models tend to make the same ones.
- **An older model ran** under a real ENet on one Linux machine, with the rules of before: copies, forged goodbyes, wrong codes, floods, spent keys. All of this finds slips in the states. It does not find an attack that nobody thought of.
- **The reviews did find real faults,** such as a limit against floods that held only when all attackers sent in step, and a limit on COOKIEs that let anybody lock the door. Every round so far brought serious ones, and so did writing this file. Do not take it that the well is dry.
- **The design changed twice after its first two reviews.** First, when this file was written: its writer, the same model, found 13 gaps. Most were mended on the same day with the owner's agreement: only drawn codes, no ticket in a hello by code, the same ticket in link and hello, how scalars are drawn, what is wiped, and several false claims.
- **Then two models that did not write it read the whole,** Astra 6.3 and Gemini Neon, each alone. Both said: build it, with changes. Neither found a fault in the cryptography, and both worked out the examples again. Both found the same four faults around it: a guest that came back by ticket was turned away when its program loaded anew; the welcome went out before the link knew the new ticket; members who came back together found a full host; and a second count of places below ours. One of them found that places which are leaving could fill the table, and that a guest had no second try after FINISH. Section 2 has all of that mended.
- **The owner decided two things after that** which change what is here: the second try after "old ticket", and that the session layer gives the list to the link itself, before each welcome, where the game had to do it.
- **Then both looked at what had changed.** Both said yes again, after further changes, and neither found a fault in the cryptography. Each broke the rule for a full host, and one of the ways let a member with one ticket take all places of a host in 4 s. It had been mended place by place before. Now it is one rule (2.7), and a program went through every order of events at hosts of 1 to 3 places, 26 million worlds in the largest. It finds the old faults in the old rule and none in this one.
- **What was run since:** the rules as they stand here, in a model with the cryptography and without ENet: 1,000 joins each with 0, 20 and 40 % loss, every byte of every message changed, with no connection in 7,996 runs, a million pieces of junk, the floods, members who come back together, and the tickets' way between session and link in 60,000 random worlds. The model has the same writer as the design.
- **Who has read this state:** its writer and one of the two, Gemini Neon. It read what was new, the rule in 2.7 among it, held the program that goes through the orders against the text, looked for events that the program leaves out, and found nothing to change here. Astra has not read this last state.
- **Nobody has made a proof** or a formal model of the whole.

## 5. The work

**First engagement: this document,** before we write the code. We ask for:

- a yes, a no, or a yes with named changes to building it;
- findings by severity (critical, high, medium, low, remark), each with what an attacker needs, what they get, and what you would change;
- an answer to each question of section 3, if only "no concern";
- what you did not look at.

Not in it: the rest of the engine, ENet's own code, and the choice to let players host. If you think that CPace is the wrong tool here, say so: the way back that we have in mind is a Noise pattern with a long secret that players paste.

**Second engagement: the C code,** when all of it is built, with the tickets' whole way from the session layer to the link, and before we tell anybody that it is safe. That is:

- the seal: CPace over libsodium, key schedule, sealing, window;
- the handshake: the two tables of states and all limits, written without a clock, socket or random source of its own;
- the places where both meet ENet, and the build that makes sure that ENet cannot send past them;
- the list of tickets, from the session layer to the link: who may come back, what a reload of the game does to it, and the order of note, list and welcome;
- what is wiped, and how we know;
- our tests, and whether they would notice the faults that matter.

We ask for findings by severity as above, a check that the first engagement's findings are mended, and a yes or no to shipping it. We would like it to be the same person, but it need not be.

Until both are done, our guide tells developers that this is for play among friends. That, and that the second engagement comes when all of it is built, was decided by the project's owner.

## 6. What is open

1. **A ticket can be talked down.** Somebody on the path can forge reason 7, or drop packets until the guest gives up. If the player then joins by code, and that somebody has the code too, it is the host for that guest. *What we do meanwhile:* the program tries the ticket once more by itself, 1 s after the first refusal. It never goes from ticket to code by itself; the player is asked, and a hello by code never has the ticket, so a false host does not get it. *What stays:* who can forge two refusals gets the question asked, and players say yes to questions. [We could refuse to join by code while a ticket could still be good. But then a member whose ticket is really no good is locked out for that time.]
2. **Who uses a stolen ticket keeps the seat.** The host gives the next ticket to whoever came. The member's own is no good from then on, and it has to join anew by code, until the host kicks the other one. A member who was connected is told that it came back on another connection. The ticket is good for as long as the session has its member (2.4).

   **A rule that could help, and that is not in section 2:** a START by ticket hears reason 5 while the member's present connection still speaks, which is when a good DATA came over it in the last 2 s. Never reason 7, so the guest asks again each second. The same is looked at once more at FINISH. A connection at the newcomer's own address and port is left out, as that one ends anyway.
   - *What it promises:* nobody finishes a handshake by ticket while that member's packets arrive. No more: a member who speaks again only after the FINISH, and before the hello behind it, loses the seat all the same. A member who is silent for 2 s, for example while a level loads, can lose the seat, and so can one whose packets somebody on the path holds back.
   - *What it costs:* no try, as the START is refused before any is taken. But a member whose program died and is back at once waits 2 s more. In our model it was in after 2.4 s and not 0.2, and with 20 % loss after 4 s on average. Somebody with a good ticket and 200 tries never got in while the member spoke.
   - *For it,* says one reviewer: it stops somebody who is not on the path and has a ticket that leaked, from a log or from memory, at nearly no cost. Only the answer has to be reason 5 and never 7, or an honest guest would be sent on to the code.
   - *Against it,* says the other: do not promise 2 s. Packets under way still count as speaking, it has to be clear which packets count, and a program that was started anew may have no ticket at all.
   - [We would take it, with no more than the promise that stands here. It changes no message, so it can come later. Is it worth one more rule?]
3. **There are no names in CPace.** The draft's section 10.1 asks for them where an application relies on knowing who the other one is. Our two ends have no name that both know before they talk: there are no accounts, the guest knows an address that somebody typed, and behind a router neither end sees the address that the other one uses. What both know is the code, which is drawn anew for each session, and so names it. The roles are bound: the first byte of `ADa` and `ADb` differs, and the first speaker is fixed. *What stays:* two hosts with the same code, for example from a saved game that was copied, are one to a guest, and somebody on the path can lead it from one to the other. [We would leave it so. A random name of the session, told to the guest with the code, would make the code longer, and then a longer code is the better use of those letters.]
