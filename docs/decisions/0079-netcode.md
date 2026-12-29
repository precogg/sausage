# ADR 0079: Snapshots, Inputs and Seats Over a Network (`packages/netcode`)

- **Date:** 2026-12-25
- **Status:** Accepted. Built: slice 0 (the transport, see [section 15](#15-three-calls-that-platformnet-lacks)), slices 1 to 6: the parts, and the `Host` and `Guest` that join them, slice 7: `examples/sandbox_netcode`, a whole game that proves them, and slice 9 ([ADR 0086](0086-online-play-under-sausage-dev.md)). Open: slice 8
- **Builds on:** [ADR 0002](0002-hot-state-and-checkpoint-spine.md), [ADR 0009](0009-physics-snapshots.md), [ADR 0062](0062-netlab-chaos-and-multi-peer-harness.md), [ADR 0068](0068-steamworks-shim.md), [ADR 0072](0072-a-game-seats-its-own-pads.md), [ADR 0074](0074-core-and-optional-modules.md)
- **Settles:** Layer 2 of [ARCHITECTURE.md §6.7](../ARCHITECTURE.md)

## Questions for the owner

**Answered on 2026-12-25:** the recommendations are accepted, and slice 9 (`sausage dev`) comes before slice 8 (the first consumer).

1. **How much may a host upload?** This sets the budget for each guest and how many machines can join. *Recommended: 72 KB/s for each guest and at most 7 guest machines, so about 4 Mbit/s for a full session. When everything is close to a guest, what is far away then updates less often.*
2. **Does a figure send a place for each bone, or only rotations?** Places and rotations take 116 bytes a figure. Rotations alone take 63, but then the guest rebuilds the places from rigid joints, and the first consumer's joints stretch: bones end up 1.9 cm off on average and 5.5 cm at p95. *Recommended: send places. It is a choice in the game's schema, so it can change later without a change to the package.*
3. **Does the match end when the host leaves?** The other way is to move the match to a guest, and nothing here makes that possible (see [Authority](#1-authority)). *Recommended: yes, it ends, and guests are told why.*
4. **How long is a seat kept for a player whose connection dropped?** *Recommended: 60 seconds, while the game lets something else play the actor. The player gets the same seat back.*
5. **Is it acceptable that the host is trusted, and that direct (ENet) play is not encrypted?** A host can cheat. Someone who can read the traffic of a direct connection can take over a player's seat. *Recommended: yes for play among friends. Matches with strangers go over Steam's relay, which encrypts and vouches for accounts.*

## Context

`platform.Net` moves packets, and `netlab` tests what a game does with them on a bad link. Between them there is nothing: ADR 0062 says that `packages/netcode` is not built. Each game would write its own packing, snapshots, input buffer, seats and prediction.

### What the first network prototype established

The prototype used an authoritative host, absolute snapshots, per-guest update rates, and fixed-size input commands. Press counters kept a lost packet from losing an action. The snapshot and seat systems here add acknowledgements, a bandwidth limit, an allocation budget, and reconnects.

### What this repository promises about determinism

- **The same bytes on one machine and one build only.** ADR 0009 says so, and that Jolt's cross-platform mode is off. `JOLT_FLAGS` in [`tools/build_deps.ts`](../../tools/build_deps.ts) does not set `CROSS_PLATFORM_DETERMINISTIC`.
- ARCHITECTURE.md §8 still lists the tolerance between machines as open.

So two machines cannot be expected to reach the same physics from the same inputs.

### What was measured for this ADR

Throwaway scripts, not committed.

**On recorded matches.** The prototype recorded articulated bodies at 60 Hz across 38,618 ticks.

| Question | Answer |
|---|---|
| Bits for a figure, whole | 907 (the consumer's format) |
| The same as a delta, baseline 4 / 8 / 12 / 16 ticks old | 735 / 811 / 840 / 853 on average |
| Error of 9-bit rotations | mean 0.17°, largest 0.51° |
| Error of blending between samples 2 / 4 ticks apart, all bones | mean 0.8 / 1.8 cm, p95 2.8 / 5.6 cm |
| Hips 6 ticks past the newest sample, p95: moved on / held | **14** / 60 cm |
| Hips 12 ticks past, p95: moved on / held | 38 / 117 cm |
| A hand 6 ticks past, p95: moved on / held | 69 / 80 cm |
| Bones rebuilt from 9-bit rotations and fixed joints | mean 1.9 cm, p95 5.5 cm, p99 12 cm |

Two results shaped the design. **Deltas save only 11 % of a moving figure** at a 100 ms round trip, where the baseline is about 8 ticks old. And **moving on past the newest sample helps for the root and hardly for a limb.**

**On `netlab.Chaos`,** three 1100-byte packets every second tick, 100 ms round trip, 2 % loss, 60 s. The share that arrived:

| Jitter | One channel | Three channels |
|---|---|---|
| none | 98 % | 98 % |
| ± 2 ms | **61 %** | 98 % |
| ± 20 ms | 60 % | 97 % |

`platform.Net` drops an unreliable packet that arrives after a newer one on its channel, as ENet does. Packets of one snapshot leave together, so any jitter between them costs the earlier ones. Chaos gives each datagram its own jitter, and a real link seldom swaps neighbours this often. But the loss buys nothing: netcode does not need the order.

## Decision

`packages/netcode` is Ring 1 and optional: `caps: []`, no FFI, and it depends on `core` and `platform`. It keeps a host and its guests in step: one simulation, snapshots of it, inputs to it, and who sits where. It knows rows of numbers. What they mean is the game's.

### 1. Authority

**The host simulates. Guests send commands and draw what they are told.** Seats on the host's machine go through the same input buffer as everyone's, with no delay added.

**Not supported:**

| | Why |
|---|---|
| **Rollback** | Later, as a package of its own. It needs the same result from the same inputs on every machine, which Jolt does not give here. It is not the cost: 22 figures take 0.2 ms to save, 0.3 ms to restore and 0.5 ms for a median tick ([ADR 0012](0012-articulated-physics.md)). A game whose simulation is exact everywhere could build it on checkpoints (§6.12). Nothing here is in its way: commands already carry ticks, and are kept |
| **Lockstep** | The same reason |
| **Moving the match to a guest** | Guests have no physics. A snapshot of 22 figures is 201 kB and is only for the same build of Jolt, and ADR 0009 says not to restore one from a stranger |
| **Guests that decide anything** | A guest never reports a hit, a place or a score |
| **Rewinding the host to what a guest saw** | No use for it in the first consumer: contact is physical, between bodies that move on the host |
| **More than one host, or guest to guest** | A star, as `platform.Net` has it |

A server without players is a host with no local seats. Nothing more is promised for it.

### 2. Ticks and clocks

- **The host's tick is the only time.** It is a `u32`, at `Schema.hz` (60). State goes out on every `send_every`th tick (2, so 30 Hz).
- **On the wire a tick is its low 16 bits.** It is completed from the newest tick known. They come round after 18 minutes, and a link is over after 10 s of silence, so it is never in doubt. Under `sausage dev` it may be silent for an hour, but then the host stood still and its tick with it. The welcome has the whole number.
- **The guest estimates the host's tick** from the newest state packet and eases towards it by 5 % of the difference for each packet. If it is more than 30 ticks off, it jumps. From this come two times:
  - **what it draws:** `delay_ticks` (6) behind the estimate. It never goes backwards.
  - **what it commands:** ahead of the estimate, so that a command arrives just before the host runs its tick. It counts one for each tick of the guest, and the easing of the estimate does not move it: when the way gets longer the estimate falls, and the commands have to go the other way.
- **Without a state packet for 45 ticks** both stand still. When state comes again, its tick says where the host is, and the commands go back to being as far ahead of it as they were. After a host's pause of any length 16 or 17 ticks then repeat a command (37 to 39 in a whole session, where the host reads at most 8 of the piled-up packets of a guest in a tick), and after a dead link of 1 to 4 s 5 to 8 do (`clock_tests.blood`).
- **The session counts its own ticks.** `Host.hear` is given the game's tick, which goes back when a game loads or rewinds. Guests must never see that, so the session's tick is the game's, or one more than its last when that is greater. `TickInput` and its commands are in the game's count; packets, `view` and `Guest.newest` are in the session's. The two are the same until the game first goes back. When the game's tick is not the one after its last, and not its last again as in a menu, `Host` cuts all rows by itself and says the news again (section 7).
- **How far ahead** is steered by the host, which reports in each state packet the newest command that came and how many ticks early it was. That is below 0 for one that came too late, or a late guest would never learn it, and -128 for none yet. The guest knows at which of its own ticks that command left, so each report gives the way to the host as it is, whatever the guest has changed since: it corrects at once and does not swing.
  - It looks at the last 30 reports, one second. The earliest of them should be 2 ticks more than their spread, so that the latest is 2 early, and at most 8 in all.
  - It changes by at most one tick in ten. It gets ahead as soon as it must. It falls back only when the latest report was more than 3 early for half a second at least, so it does not go to and fro.
  - It jumps where easing would only lose more commands: at the first report, when more than 12 ticks late (a machine that stood still), and when more than 30 too early.
  - To get further ahead, one command goes out under two ticks, or under all that a jump leaves out. To fall back, two ticks share a number and the first command counts, for the host (section 6) and among the guest's own unapplied commands, so that both move the actor by the same one. The second is not sent. No press is lost, because presses are counters and the next command still shows them.
- **Measured on Chaos,** 5 % loss, seeds 1 to 3. At 100 ms ± 20 ms no tick of 3480 repeated a command after the first 2 s, and commands were 2 to 4 ticks early. From 40 to 160 ms the lead settled in 22 to 35 ticks, and 10 to 15 ticks repeated a command meanwhile. From 160 to 40 ms it took 74 to 87, as the guest first waits until the last slow report is a second old.

### 3. The schema

The game describes its rows once, in code: up to 16 kinds, each with up to 256 slots, and a list of fields.

```blood
let schema = netcode.Schema {
    kinds: [
        Kind { name: "figure", slots: 22u32, fields: figure_fields() },   // Place, Turn, then 14 of Near, Turn
        Kind { name: "clock", fields: [.Uint { bits: 14u32 }, .Flag], on_change: true },
    ],
    command: [.Int { bits: 8u32 }, .Int { bits: 8u32 }, .Angle { bits: 16u32 }, .Uint { bits: 8u32 }],
}
```

A row is turned into whole numbers when the game puts it in. From then on everything is exact: the host's baselines and the guest's are equal to the bit, so deltas cannot drift.

`Plan.open` checks a schema and works out how each kind is packed; `Host.open` and `Guest.open` do that first. `Schema.check` refuses a bad schema with a `core.Diagnostic`: `netcode.bad_field` (with `path` such as `kinds[0].fields[3]`), `netcode.two_places`, `netcode.near_without_place`, `netcode.too_many` (kinds, slots or commands), `netcode.bad_kind` (no name, a name used twice, no slots or no fields), `netcode.bad_rate` (`hz`, `send_every` or `commands`), and `netcode.row_too_big` when a whole row does not fit in a packet, or an input packet with four seats could get too long. The schema encodes to JSON and back, so a file can hold it. There is no TOML form until somebody wants to edit one.

### 4. Bits and precision

`BitWriter` and `BitReader` pack the lowest bit first, over buffers made once.

| Field | Wire | Largest error |
|---|---|---|
| `Place { reach: 128, step: 1/256 }` | 3 × 16 bits | 2 mm on an axis, 3.4 mm in all |
| `Near { reach: 1.5, step: 0.003 }`, from the row's place as the guest will read it | 3 × 10 bits | 1.5 mm on an axis, 2.6 mm in all. The error of the place does not add to it |
| `Turn { bits }`: smallest three | 2 + 3 × bits | see below |
| `Angle { bits: 16 }` | 16 | 0.003° |
| `Scalar { min, max, step }` | as few bits as hold the range | half a step |
| `Uint`, `Int`, `Flag` | as declared | none |

- **An f32 adds its own rounding,** at most a sixteenth of a step: `Schema.check` refuses a step that is finer than 1/1048576 of how far from 0 the value can be. For a `Near` that is the reach of the place and its own.
- **0 is always one of the numbers** of a `Place`, a `Near` and a `Turn`, so what stands at 0 or has no turn comes out exactly. 128 m each way at 1/256 m is 65,537 numbers, one more than 16 bits hold. So where only the last number would cost a bit, it is left out: that `Place` ends at 127.996, and what is beyond is clamped.
- **Limits:** `Uint` 1 to 32 bits, `Int` 2 to 32, `Angle` 2 to 20, `Turn` 5 to 16.

A `Turn` sends which of the four components is the largest, and the other three as one of 2^bits − 1 numbers from −0.7071 to 0.7071, with the sign that makes the largest positive. The bound is 2 × √12 × half a step; two million random rotations stayed under it:

| Bits for each component | Whole rotation | Mean | Bound | A point 0.4 m away moves at most |
|---|---|---|---|---|
| 9 | 29 bits | 0.17° | 0.55° | 3.8 mm |
| 10 | 32 | 0.08° | 0.27° | 1.9 mm |
| 11 | 35 | 0.04° | 0.14° | 1.0 mm |
| 16 | 50 | 0.001° | 0.004° | 0.03 mm |

For the first consumer: 10 bits for the root and 9 for the other bones, as it has now. That is finer than the 2.8 cm that blending at 30 Hz costs.

- **Whole numbers without a natural bound** (lengths, counts) are varints: groups of 7 bits and one that says more follow, five at most. A longer form than needed is refused, so each number has one form.
- **What does not fit is not hidden.** A value beyond its range is clamped, and counted in `clamped`, by kind, when it is then off by more than the field's error. `NaN`, infinity and a rotation of length 0 are refused, and so is a row with other values than its kind's: the row keeps its last value, `not_finite` counts it, and the log names the kind, slot and field.
- **Reading past the end** gives 0, and the reader stays bad for good. A packet is read whole into scratch space and checked before any of it counts. Unless the reader is fine, all numbers are in range and fewer than 8 bits are left over, nothing of the packet is used and it is not acknowledged.
- No length or count from the wire sizes an allocation or indexes without a check. A decoded number is always in the field's range, so a decoded float is always finite.

### 5. Snapshots

**State packet** (host to guest, unreliable, channel 1):

```text
tag 8 · sequence 16 · tick 16 · newest command tick that came 16 · how early it was 8 = 8 bytes
rows, until a 0 bit:
  1 · kind 4 · slot 8 · baseline age 5 · life 2 · gone 1                                = 21 bits
  the row, whole (age 0) or against the baseline; nothing when it is gone
```

- **Every packet stands alone.** A row is never cut in two. Each row in it can be used as soon as it arrives, whatever happened to the other packets of that tick. So there are no fragments to put together, and a lost packet costs a few rows one sample. A send without rows still has one packet, 9 bytes long, as the guest takes the tick from it.
- **Size.** A packet is at most **1180 bytes**. Steam's relay adds 10 (ADR 0068), which stays under the consumer's 1200 for the relay's unreliable payload. It also stays under 1372, above which ENet sends an "unreliable" packet reliably and in pieces (ADR 0062).
- **Acknowledgement.** Each input packet has the newest state sequence and a bit for each of the 32 before it. At three packets a send that covers 350 ms of state, and it is repeated 60 times a second. The host remembers which rows went into its last 64 packets to a guest.
- **Baselines are for each row and guest.** The host keeps each kind's rows for the last 32 sends, once for all guests. A row's baseline for a guest is its newest version in a packet that the guest acknowledged. The age is in sends. The wire holds 1 to 31, and the host uses 1 to 24: the guest keeps the same 32 sends and puts send n + 32 in the place of send n, so an older baseline could be gone when later packets overtake the one that needs it. With 24, seven later sends may. An older baseline, none, or one that is gone means a whole row.
- **Delta.** Each field, or the three parts of a `Place`, `Near` or `Turn` together, starts with 2 bits: unchanged; a small difference (⅖ of the field's bits, rounded up); a medium one (⅗); or whole. The fifths are of the bits of one part. A `Turn` whose largest component changed goes whole. Fields of up to 3 bits in all go as they are. `Uint`, `Int` and `Angle` come round, so a counter that goes from 255 to 0 is a small difference. The host writes whichever of whole and delta is shorter.
- **On loss, nothing is sent again.** The next send has the row anew, against the last baseline that arrived. A guest that lacks a baseline, which a correct host never causes, drops the packet, does not acknowledge it, and counts `no_baseline`. With nothing newer acknowledged, the host's baselines are too old after 24 sends, and it sends whole rows.
- **`on_change` kinds** (clock, score, a list of cues) are sent in every send until the guest has acknowledged the newest version, and then not at all. A short event is a row in a small ring: slot = number modulo slots, with the number in the row.
- **`life`** counts up when a slot gets a new owner or its thing jumps (`Host.cut`). A guest does not blend across a change, even if it lost the packet in which it happened. **`gone`** says the slot is empty, until that is acknowledged; a guest that never had the row is not told. The next `put` into the slot is a new life.
- **Big things that must arrive** (a roster, results) go through `say`: reliable, on channel 0.

Channels 0 and 1 are netcode's. Channel 1 never has a reliable packet, because ENet holds an unreliable packet back until every reliable one sent before it on that channel has come. Channels 2 and 3 stay free for voice ([ADR 0075](0075-voice-comms.md)).

**Priority under a limit.** Each guest has `budget_bytes` a second for state, with headers, saved up for at most two sends. The sends of any one second together stay within it too: what was saved does not come on top. A budget that could never pay for the largest row is refused (`netcode.low_budget`).
- The game says for each guest how often a row is due and how heavy it is: `want(member, kind, slot, every, weight)`. Distance is the game's business. Slots with the same `every` are spread over the sends. `every` counts sends, up to 256, and 0 keeps the row from that guest. A row that the guest never had is due at once.
- `on_change` kinds and rows that are gone go first. Of the others, a due row that did not fit keeps its place: its claim grows by its weight with each send it waits. The greatest claim goes first, and equal ones in slot order. When the greatest claim does not fit in what is left, nothing smaller goes past it, and what is left is saved for it. So no row starves while its weight is above 0, unless the rows that go first take the whole budget at every send.
- `starved` counts rows that waited more than 8 sends.
- **What the game wanted is kept while a member is away,** also over its new connection, and is forgotten when it has left. Whoever gets its place starts with `every` 1 and weight 1. `want` for a member that there is not does nothing, as it may just have left.
- **Measured** over Chaos, 60 s, 100 ms ± 20 ms, 2 % copies, seeds 1 to 3, at 5 % and at 20 % loss, with 22 figures, 14 of them due at 30 Hz with weight 2 and 8 at 15 Hz with weight 1: with a third of the bytes that all of it needs, the longest wait was 6 to 8 sends. Weights further apart make the light rows wait longer. A send of 22 rows of 15 bones to 7 guests takes about 0.1 ms (`blood bench`, a desktop machine that other work was using), so 3 ms of each second.
- The budget does not adapt to the link. ENet drops unreliable packets by itself when the round trip grows (`packetThrottle`, `protocol.c`), and netcode sees that as loss. Adapting waits until `netlab` can model a full link (see Left out).

### 6. Inputs

**Input packet** (guest to host, unreliable, channel 1, every tick):

```text
tag 8 · sequence 16 · newest state sequence 16 · the 32 before it · newest command tick 16 · seats 3 · commands 4 · any state came 1   = 12 bytes
for each seat: local 2 · the newest command whole · each older one as a delta of the one after it
```

- **Each packet has the last 4 commands of each seat** (`Schema` can say up to 8). With 2 % loss, independent for each packet, all four are lost once in 6 million commands. A burst of four or more ticks still loses some.
- **The host keeps up to 32 ticks of commands for each seat.** A tick already run, or more than 32 ahead, is dropped and counted (`late`, `too_early`), once and not for each copy in later packets. The first command for a tick counts, and a second one cannot change it.
- **When a tick's command is missing,** the host uses the seat's last one again and says so in `CommandInfo.repeated`. It never waits. The game decides what a stale command is worth; the first consumer lets go of the stick after 15 ticks.
- **Every seat that is held has a command in every tick, also one whose member is away:** its last one again, with `repeated` going up. So the game has one rule for a slow link and for a lost one. A seat has none before its first command, and none from the tick in which its member has left. Commands come in the order of the seats, those of the table that `hear` was given.
- **Presses are counters.** A command must say "jump was pressed 7 times", not "jump was pressed". Then a lost, repeated or merged command loses no press and doubles none. The schema cannot check this, so the documentation and the example must show it.
- **What a state does not have yet** are the commands for ticks after the state's own. One that came too late for its tick never gets into a state, so the report plays no part in this.
- A guest without seats sends the same packet without commands, but with the tick it would command. This is how the host knows that it is there and ready, and its clock is set before it plays.
- Commands for a player that the member does not have are left out and counted (`unseated`), and the rest of the packet is used. Some are usual while a seat is given or left.

### 7. Seats

Four names, kept apart:

| | What | Who gives it | How long |
|---|---|---|---|
| **Peer** | a connection | `platform.Net` | until it drops |
| **Member** | a machine. 0 is the host's own | netcode, at the welcome | the session, across reconnects. A number is never given to another machine |
| **Seat** | a player: a member and its `local` 0 to 3 | the game, in its tick | until the player leaves |
| **Actor** | what the seat plays: any `u64` of the game, where 0 is nothing yet. No two seats play the same one | the game | as the game likes |

`Seats` (the `SeatRouter` of ARCHITECTURE.md §6.7) is plain data **in the game's state**. The session outside the state only knows peers and members. News of members comes to the tick as data, the tick seats them, and `Host.send` reads the table and tells the guests. So who may sit where, and when, is a rule of the game and is replayed with it.

- **When the table is an old one,** because the game went back, `Host.hear` compares it with the session. For a member that is away, back or gone, and that the table has otherwise, the news comes again, and `follow` brings the table in line in that tick. Since ADR 0086 every member that is here is told as `Back` after such a jump, and the session remembers what each player asked for last: one with a wish and no seat in the table is `Asked` again, and one that gave its seat up and has it again is `Left` again.
- **Joining:** the guest asks for a seat for each local player with a number of the game's own (`wish`), and the tick gets `Asked`. The game answers when it wants to. `Seats.sit` seats a whole group or nobody. Until then the member watches and gets state. What is asked for on one tick of the guest goes out as one message, so a group reaches the host's tick together. If a player asks several times between two ticks of the host, the tick hears the last of them: nobody can pile up news.
- **Couch players** come and go with `ask` and `unask`. A local pad that is unplugged is `input.SeatManager`'s business (ADR 0072), not a network matter. The two meet at `local`: place 2 of a machine's `SeatManager` is `local` 2 of its member. Who joins there is asked for here, and `DroppedOut` becomes `unask`. The host's own players are not asked for: the tick seats member 0 from the `SeatManager` in its own state.
- **A connection that drops, or 5 s of silence:** the tick gets `Absent`. The seat stays that member's and keeps its actor. The game may let something else play it. A member that was only silent is `Back` with its next packet and needs no ticket. The seconds are counted in calls of the host's tick, not by a clock, so a host that stood still takes nobody for silent.
- **Coming back:** the welcome gave the guest a ticket: 16 random bytes from `std.sys.Random`. Saying hello with it gives the same member number, and the tick gets `Back`. A ticket works once, and each welcome has a new one. It is used up with the member's first packet after the welcome: if the connection drops before, the welcome may be lost, and the same ticket works again. So a guest sends nothing between its hello and the welcome. If the old connection is still open, it ends, and the tick gets `Back` without an `Absent` before it. After `hold_s` the tick gets `Left` and the ticket is worth nothing. A ticket that was used, is wrong or has expired is refused with `netcode.bad_ticket`, without saying which; the guest then joins as a new member. When the system gives no random bytes, nobody is let in.
- **A hello over a connection that is a member's already** (ADR 0086) is from a guest whose game was loaded anew. The connection says who it is, whatever its ticket. It is welcomed again as the same member with a new ticket, its seats go out with the welcome, and the tick gets `Back`. More than 32 of them in a minute remove it.
- **Who was kicked stays out** until the session ends, where the transport vouches for who a peer is. `platform.Net.account_of` says so: the Steam account over the relay, and 0 over ENet. `Host.kick` puts the member's account on a list of at most 64, and a hello from it gets `netcode.kicked`, whatever its name, code, ticket or connection. The list goes over a reload under `sausage dev`. `Host.refuse`, being away too long, and the limits of section 12 end a member and put nobody on the list: they may be a full table, a bad line or a broken build. `steam.Session.kick` has a list of its own in the relay and closes the connection unheard; with netcode, `Host.kick` is enough.
- **Over ENet a kick does not keep anybody out.** A name, a new number or an address proves nothing: the same person can send others, and friends in one house share one address. The ticket is dead, so the seat is lost, but whoever knows the code can join as somebody new. Only a new session with another code stops that. `MemberView.account` is 0 for such a member, so a game can say so before it kicks.
- **Steam accounts** are used for nothing else, and no identity comes from what a guest says.
- **The host leaves:** `Host.close` says so, reliably. `net.Live` can lose that message (ADR 0068, decision 8), so a `Disconnected` after a welcome means the same. After `close` the app goes on with `hear` for half a second, or the transport cannot deliver it. After 45 ticks without a packet the guest is `Stalled` and its picture stands still. After 10 s, or when the transport gives up, it is `Over`, and `Guest.problem` says why: `netcode.host_left` or `netcode.host_silent`. The welcome says how long to wait: 10 s, or an hour when the host runs under `sausage dev` (ADR 0086), counted in calls of `hear`. A `Guest` is one connection and does not come back from `Over`: to return, the app dials again and opens another with the ticket.

### 8. Drawing between samples

`Guest.sample` gives a row for the time that is drawn, and says how it got it:

- **`Between`:** blended from the samples on either side. Places and numbers linearly; `Turn` and `Angle` the short way round, by `slerp`; flags and whole numbers from the earlier one. The place of a `Near` is blended as an offset, so a limb goes with its root.
- **`Reached`:** past the newest sample. `Place` moves on at the speed of the last two samples for at most `reach_ticks` (6), and everything else stands still. The measurement is the reason: at 6 ticks the root is 14 cm off instead of 60, and a hand gains little.
- **`Held`:** after that, or across a change of `life`. It stands where it was, which after `Reached` is where that took it. When samples come again, the picture goes on from them; the game can hide the step with a `Correction`.
- **What has no neighbour to blend with:** before a slot's first sample, and from the tick at which it is `gone`, there is `Nothing`, so nothing is drawn before it is there. A row stands (`Held`) until the tick of a new `life` or of `gone`. It also stands past the newest sample when that is the only one of its life, as nobody knows its speed, and when its kind has no `Place`. At a sample's own tick the row is that sample to the bit, and counts as `Between`.
- **A kind that is sent `on_change` is silent while it stands still,** so its samples can be far apart, and blending from one to the next would make a number slide for seconds that jumped at once. `Guest.sample` therefore takes the old value to stand until one send before the new sample, and blends only over that last send. Up to the newest state packet that came, silence says that nothing changed, so such a row is `Between`. It is `Held` only when state stops coming, and its `Place` never moves on (`Reached`). The guest keeps the last sample from before a silence of any length.
- `sooner` draws a row up to `delay_ticks` earlier than the others, for the player's own limbs. Something thrown is the game's to draw: `newest` gives its last known place and tick, and the game knows its gravity.

A delay of 6 ticks leaves four ticks to spare for rows sent at 30 Hz and two at 15 Hz. It is fixed. With the 3 ticks that a 100 ms round trip takes one way, a guest sees others about 150 ms late.

`RowPlan.blend` does this on a list of samples (`TimedRow`: tick, `life`, `gone`, and where the steps begin in a buffer). The list may be in any order, so it asks nothing of how snapshots are kept. 22 rows of 15 bones, each out of 32 samples, take 19 µs when the bones turn slowly and 38 µs when every bone needs a real `slerp` (`blood bench`, one busy desktop machine).

### 9. Prediction

netcode does not predict. It keeps what a prediction needs, and the game's own code runs it:

1. `Guest.newest` gives the own actor's last true state.
2. `Guest.unapplied`, given the tick of that state, gives the commands that it does not have yet. The tick has to be the row's own, as rows go at different rates. The game runs its simple movement over them: a point on the ground, not a body.
3. Each time a newer state comes, `Correction.moved(shown, right)` takes the difference between where the actor was drawn and where it should be. The game draws at `right + off`, and `settle` lets `off` go (18/s, at most 0.65 m, both the consumer's numbers). It goes by `exp(-rate × dt)`, so it does not matter how a frame's time is cut into steps. What is no number, or too far away for an `f32`, leaves no `off`.

The limbs come from `sample(…, sooner: 2)` and are moved with the predicted root. What other actors do is not predicted.

### 10. Hello, and versions that differ

The first message on channel 0. **Its first 6 bytes never change,** in any version:

```text
"SNET" · wire version u16 · schema hash u64 · content u64 · digest of the files 32 bytes · a mark u32 for each pack and mod, 128 at most · whether there are more · each kind's hash u32 · code · name · ticket · zeros up to 1180 bytes
```

`content` is one number for the game's build. What the game reads, with the mods, is `files: platform.sim_files()` (ADR 0089, slice 3b). The hash covers the names and order of the kinds, every field, the command and the rates. The host answers with a welcome, or with a refusal that has a code and both sides' values. **An answer begins with the same 6 bytes,** so a guest of another version can still tell why it got no further. After them:

```text
welcome: 0 u8 · member u32 · the host's whole tick u32 · seconds to wait for a silent host u16 · number of the first input packet u16 · ticket 16 bytes
refusal: code u8, 2 to 10 · the host's value u64 · the guest's u64 · kind u8, 255 for none · the host's name of the kind · words
         and for other files: what of the host's the guest lacks, 16 names at most · which of the guest's marks the host does not know
to another wire version: nothing more than those 6 bytes
```

A hello always has the same length, and no answer is longer than it. So nobody can have a host send more than it was sent.

The later messages on channel 0 begin with a tag, never with an "S": 16 `TALK_ASK` (guest to host: for each `local`, a seat with its wish, no seat, or nothing new) 17 `TALK_SEATS` (host to guest: the seat of each `local`, when that changed), and 18 `TALK_SAY` (either way: a message of the game's own, for `heard`). The guest makes a `core.Diagnostic` of a refusal:

| Code | `path` | Says |
|---|---|---|
| `netcode.wire_version` | | both numbers, and which side is older |
| `netcode.schema_differs` | `kinds.figure`, the first kind that differs; none when it is the command or a rate | both hashes |
| `netcode.content_differs` | | both numbers |
| `netcode.files_differ` | `files` | which mods to get, to change and to take out. `Guest.files_differ` has them as lists |
| `netcode.wrong_code`, `netcode.bad_ticket`, `netcode.full` | | what to do |
| `netcode.refused`, `netcode.kicked`, `netcode.host_left` | | the game's own words, cleaned with `platform.clean_text`, or a sentence when it gave none |
| `netcode.host_silent` | | that no answer came |

Options that cannot be used are refused before anything is sent, with `netcode.bad_option` and the option as `path`. The host looks at the version, the schema, the content, the code, the files, the ticket and the room, in this order, and says the first that is wrong. The files come after the code, as the answer names the host's mods.

The files stay as they are for as long as a session lasts. `Host.watch_files` and `Guest.watch_files` look at them in each tick. When a mod was lost since, the session is over on that machine with `netcode.files_changed`; under `sausage dev` it goes on, and the log says so.

The wire version is 3 since ADR 0089, slice 3b, which gave the hello the files and its one length. It was 2 since ADR 0086, which added the two numbers in the middle of the welcome. The second keeps a guest that began anew apart from its last self: input packets of that one, still on their way, are older than all that the host takes from the new one.

There is no talking between versions. Both sides run the same build, or they do not play.

### 11. What lives where

| In the game's state | Not in the state |
|---|---|
| `Seats` | `Host`, `Guest`: buffers, baselines, clocks, peers |
| what the game made of a tick's commands | tickets: they are secret, and a state is printed, kept and handed to agents |
| | `peer_id`s: another run gives others |
| | `Correction`, unless the game wants it |

- **One value, `TickInput`, carries everything the network does to a tick:** the news of members and each seat's command. `tick(state, frame, net)` reads that and nothing else. It never calls `platform.Net` and never looks at the `Host`. The same state and the same `TickInput`s then give the same state on the same machine and build, as with `InputFrame`. `TickInput` derives `Pack`, `Json` and `HotState`.
- **A session is not part of a checkpoint.** Going back to an earlier tick does not take back what guests were sent. When a game rewinds while guests watch, `Host` cuts all its rows (section 2). The session's tick goes on (section 2), and the table of seats is brought in line (section 7). Two things are left to the game, and slice 7 has both. **Counters of presses** in the state go back, and those in the commands do not, so the first command of a seat after the jump only says where its counters are; or everyone does again what was pressed since. **A player who gave up its seat** has it again in a state of before that, and since ADR 0086 the news says `Left` for it again.
- **Not in the `Show`.** Every `on_reload` gets a new one ([ADR 0071](0071-each-load-its-own-across-reloads.md)), which would drop every guest. `app/` keeps the session beside the state.
- **Under `sausage dev` a session outlives a reload,** and its ticks repeat (ADR 0086). `Host` and `Guest` are made anew with each build. `hear` and `send` leave a note with `platform.Keeper`, from which the next one goes on, and put what a tick was given on the tape. So they need that service in every game; one that ships provides `platform.NoKeeper`, where every tick is live and nothing is kept.

### 12. Trust

A guest is hostile until shown otherwise.

| A guest can try | What happens | Where |
|---|---|---|
| Broken, short or long packets | Dropped whole and counted. After 32 in a minute the member is removed | `BitReader`, `host.blood` |
| Many input packets | At most 8 for each member in a tick. The rest is not read, and counted (`over_limit`). A member's share is 64 packets of any sort in a tick, and what it sends beyond that adds up over the ticks: with more than 4096 it is removed. Half a minute that comes at once after a break is less | `Host.hear` |
| Many or big messages | At most 4 KiB each, or it is a broken packet. A member that says more than 128 KiB in one tick is removed: a reliable message may not get lost unseen | `Host.hear` |
| Keeping the host busy with packets | At most 4096 in one `hear`, from all together. The rest waits for the next | `Host.hear` |
| Filling memory | Every buffer has its size when the session opens. Messages that the game does not take are gone at the next `hear`, and counted (`unheard`) | `Host.open` |
| Commands for another's seat | A packet names only its own member's locals. There is no field for another | input packet |
| Commands for old or far ticks, or to change one | Refused by the 32-tick window, and the first one counts | `inputs.blood` |
| Impossible commands | Numbers are in the field's range. Whether the act is allowed, the game's tick decides | schema, game |
| Acknowledging what was not sent | Ignored. Acknowledging what did not arrive spoils only its own picture | `snapshot.blood` |
| Taking another's seat | Needs its ticket, 128 random bits | `members.blood` |
| Text that breaks the screen or a log | `platform.clean_text`, and a limit | hello, refusals |
| Guessing the join code over many connections | All connections together have 20 wrong codes, and then one more for each half second. A hello beyond that waits, and those that wait are looked at by lot, so a friend with the right code gets in between the guesses. Who holds a ticket never waits. No turn within `silence_s`, or 16 that wait already: `netcode.refused`, with the reason, to a guest that is no member yet. A game then dials again by itself a few times, 1 to 2 s apart (`sausage guide online` has the code) | `members.blood`, `guide_online.blood` |
| Taking all of the host's connections | The transport has more places than there are members: `netcode.places(8)` is 40, for 7 guests, 32 connections without a welcome, and one that calls. When all 32 are taken, a newcomer gets the place of the one that has said nothing for longest, but not in its first second. After 10 s without a hello a connection ends in any case. See below | `members.blood` |
| Using the host to flood others | A peer without a welcome gets one answer. After 256 packets that nobody asked for its connection ends | `Host.hear` |

**How long a code has to be.** The limit leaves a guesser 7,200 codes an hour. With 32 letters to choose from, that finds a code of 4 letters once in 145 hours, one of 5 once in 4,600, and one of 6 once in 149,000. So a game should draw codes by chance, of 5 letters or more. While somebody guesses with 8 connections, a friend without a ticket is in after less than 6 s on average (`members_tests.blood`, 20 seeds); with more connections it takes longer, in proportion, and with 16 or more a friend may be told at once to try again. A reload under `sausage dev` forgets the count, and tells those that wait to try again.

**Who gives way when all places are taken.** With as many places as members, 8 connections that said nothing kept every friend out, and needed no code for it. Now:

- **The one that has said nothing for longest goes, but nobody in its first second.** So whoever calls often cannot end the call of a friend whose hello is on its way. To keep everybody out, one has to open 32 connections anew each second, where 8 in each 5 s were enough before.
- **Nobody who waits for its code to be looked at goes for a newcomer.** It said all that it had to say, and it is the host that lets it wait. If it had to go, a guesser could clear the line of friends without a single guess. But a hello costs a stranger nothing, so those that wait have at most half of the 32 places. Whoever comes back with a ticket does not wait, and finds a place among the others.
- **A connection may be silent for 10 s,** as long as a guest waits for an answer, and no longer for `silence_s` (5 s). A hello that is lost is sent again after 3 round trips or more, then after twice that. In `netlab`, with a jitter of half the round trip and 3,000 or 4,500 calls for each line, the hello came so long after the host saw the connection:

| Round trip, loss | Half within | 90 % within | 99 % within | After more than 1 s | After more than 5 s | After more than 10 s |
|---|---|---|---|---|---|---|
| 100 ms, 2 % | 0.07 s | 0.32 s | 0.62 s | 0.04 % | 0 | 0 |
| 200 ms, 5 % | 0.17 s | 0.67 s | 1.8 s | 4.5 % | 0.02 % | 0 |
| 300 ms, 10 % | 0.68 s | 1.3 s | 6.2 s | 16 % | 1.7 % | 0.3 % |
| 500 ms, 20 % | 1.3 s | 4.5 s | 18 s | 60 % | 6.9 % | 4.1 % |

An honest guest on a bad line can still lose its place while somebody calls all the time. It then has to call again.

An honest guest never comes near these limits: `Guest.say` lets it say 16 KiB at once and 4 KiB a second, and gives `false` above that.

**Not prevented:** a guest reading everything it is sent (send less with `want`), programs that aim, a guest that delays its packets on purpose (it only hurts itself: late commands are dropped), a kicked guest that comes back over ENet with the code (section 7), someone who opens connections all the time, more than 32 in each second, so that nobody else can join while they do (netcode sees no addresses; who is in the session already, and whoever comes back to it on a free connection, is not touched), a host that cheats, and on ENet anyone who can read or write the traffic between two machines. A guest checks a host's packets with the same reader, so a hostile host can lie but not break it.

### 13. Seeing what happens

- **`Host.view()` and `Guest.view()`** are structs with `std.Json`, and `show()` prints them. For each member: state, seats, bytes and packets a second each way, lost share, oldest and mean baseline age, rows whole and as deltas, `starved`, `late`, `too_early`, `repeated`, `malformed`. For the guest: the estimated tick, how far ahead it commands, how it got its rows (`Between`, `Reached`, `Held`), and the last correction. By kind: rows, bits, `clamped`, `not_finite`.
- **Counters** go to `platform.Telemetry` on a new engine channel, 7 `net`, once a tick: `state_bytes`, `input_bytes`, `lost_pct`, `baseline_age`, `rows_whole`, `rows_delta`, `starved`, `late`, `repeated`, `reached`, `held`, `correction_mm`. They show in `perf.jsonl` as others do.
- **Logs** on the same channel for what happens once: joined, welcomed, refused, removed, absent, back, left, stalled, over, and what became of a note. What can come every tick, such as a `NaN` in a row or strangers with a wrong code, is told the first time, and then at most once in 10 s for each sort, with how many were left out. **Not as `observe.event`:** `netlab.Lab` compares a guest's events with the host's, and a host's "guest 2 joined" would count as a difference.
- **What a guest saw against what was true** is `netlab.Lab.report`, as built.
- For the eye: `Guest.newest` beside `Guest.sample` is all that a ghost of the true place needs. An overlay with graphs is left out.

### 14. No allocation in the steady state

`Host.open` and `Guest.open` make every buffer from the schema and the limits. For 22 × 15 bones at 105 numbers of 4 bytes a row, 32 sends are 296 KB, once on the host and once on each guest. After the first 32 sends, `hear`, `put`, `send`, `command`, `advance` and `sample` allocate nothing for state and input. Each slice has a private wrapper with `@budget(max_heap_allocs: 0)`. Joining, reliable messages and views may allocate.

For slice 6 that is a whole tick of a host with 7 guests of 2 players each, and a whole tick of a guest with all its rows drawn, from the third second on, with 2 % of the packets lost and the counters on. **Their time,** with 22 rows of 15 bones, a release build on one desktop machine that other work was using, and with what the game's `put`s and the tests' wire cost: 92 µs for a tick of the host (154 µs for one that sends state), and 35 µs for a tick of a guest.

**The transport allocates today.** `platform.Net.poll` returns a `Vec` for each packet, and the budget tests would fail at it. Slice 0 changed that with `receive`. ENet and Steam allocate inside their C libraries, which `@budget` does not see.

### 15. Three calls that `platform.Net` lacks

*Built with slice 0, as written here.*

```blood
pub service Net {
    // as now: poll, send_reliable, send_unreliable, peer_count
    /// As `poll`, but the packet goes into the front of `into`. One that does not fit is dropped, and `length` says how long it was.
    fn receive(mut into: [u8]) -> NetArrival
    /// May be lost, come twice or come in any order, and is never held back for another packet. At most `MAX_UNORDERED`, 1372 bytes.
    fn send_unordered(peer_id: u32, channel: u8, data: [u8])
    /// Ends one connection. The next that is heard of the peer is its `Disconnected`. What it was sent reliably before still goes
    /// out where the transport can.
    fn drop_peer(peer_id: u32)
    fn account_of(peer_id: u32) -> u64      // who the transport vouches for, 0 for nobody
}
@derive(Copy) pub struct NetArrival { kind: NetKind, peer_id: u32, channel: u8, length: u32 }
```

- `send_unordered` is the answer to the 61 % above. netcode has sequence numbers of its own and can use a late row, as the drawing is 6 ticks behind. ENet has `ENET_PACKET_FLAG_UNSEQUENCED`; the relay leaves out its own ordering; Chaos skips its sequencing. A copy that arrives twice is dropped by netcode: ENet drops copies itself, the relay does not promise to, and Chaos hands them over, as the harsher of the two.
- **More than 1372 bytes are not sent unordered** and count as a failed send. ENet would send them reliably and in pieces, which is what the call promises not to do. A peer that asked for smaller datagrams when it connected gets less than that.
- **`receive` keeps the length apart from the bytes.** A packet with `length` over the buffer's is a `Packet` that was dropped, and the buffer is as it was. The caller compares the two.
- `drop_peer` is needed to remove anyone: before it only Steam's session could (`kick`), and `net.Endpoint` had nothing.
- **For the one who drops, it is over at once,** on every transport. What the peer sent and nobody has heard yet is gone, the next that is heard of it is one `Disconnected`, `peer_count` leaves it out, and sends to it fail. Peer 0 does nothing here, although it is everyone for a send. Steam's account may dial again, unlike after `kick`.
- **The one who is dropped hears what it was sent reliably before, and then `Disconnected`.** ENet first waits for the acknowledgements (`enet_peer_disconnect_later`), and the relay lingers. ENet resets its timeout at every acknowledgement, also a made-up one, so a hostile peer could keep its place for ever: `packages/net` ends it after 5 s. Until then its place is taken. The reason can still be lost when the dropped side does not poll but its links are kept alive, as while a trap holds a game under `sausage dev`: ENet then reads the disconnect with the packets still waiting, and drops them.

`netlab.check_transport` checks all three, so ENet, Chaos and the relay keep the same promises. For `drop_peer` it dials twice more, so a `netlab.Pair` can `dial` again. That an unordered packet passes a lost reliable one is tested over Chaos only, as nothing is lost on the other two.

**Measured on Chaos,** three 1180-byte packets every second tick, 100 ms round trip ± 20 ms, 2 % loss, 60 s, seeds 1 to 3: 98.0, 98.0 and 97.9 % arrive unordered, and 59.5, 58.7 and 59.7 % with `send_unreliable`.

## Bandwidth: 22 figures of 15 bones

**Measured with slice 6,** in the session of its proof (14 figures at every send, 8 at every second, cues and a score, no other state): 56 to 60 KB/s of payload to each guest and 59 to 63 on the wire, and from a guest with one or two players 1.2 to 1.6 KB/s, 3.6 to 4.1 on the wire. The rest of this section was worked out before.

1 KB is 1000 bytes, as in `netlab`. Payload is what netcode gives the transport; wire adds 40 bytes a packet (ADR 0062).

**One figure, whole:**

```text
place 3 × 16                      48
root's rotation 2 + 3 × 10        32
14 bones × (3 × 10 + 2 + 3 × 9)  826
                                 906 bits, + 21 for the row = 927 bits = 115.9 bytes
rows in a packet                 (1180 − 8) × 8 / 927 = 10
```

The same as raw floats, 22 × 15 × 28 bytes × 30 Hz, is 277 KB/s.

**One guest, at 30 Hz near and 15 Hz far.** The rest of the game's state is counted as the consumer sends it now, without deltas: about 460 bytes a send, with four seats (13.8 KB/s). As a check, its measured 49.8 KB/s for a watcher, less 38 KB/s of bodies, leaves about 12.

```text
8 near, 14 far:  (8 + 14 / 2) rows × 115.9 = 1738 bytes of figures a send
                 + 460 of state + 2 headers × 8 = 2214 bytes in 2 packets
                 × 30 = 66.4 KB/s payload;  + 2 × 40 × 30 = 68.8 KB/s on the wire
```

| Figures near the guest | Figures | Payload | Wire | Payload with the measured 11 % off figures |
|---|---|---|---|---|
| 0 (watching) | 38.2 KB/s | 52.5 | 54.9 | 48.6 |
| 8 | 52.1 | 66.4 | 68.8 | 61.0 |
| 22 (all) | 76.5 | 91.0 | 94.6 | 83.1 |

Under the budget of 72 KB/s the first two rows go as they are. With all 22 near, what is left for figures is 72 − 13.8 − 0.7 = 57.5 KB/s, or 16.5 rows a send, so figures go at 22 Hz on average, the heaviest most often.

**The host's upload,** with 8 near for each guest: 206 KB/s (1.7 Mbit/s) for 3 guests, 482 KB/s (3.9 Mbit/s) for 7. The budget caps 7 guests at 7 × (72 + 3.6) = 529 KB/s, 4.2 Mbit/s.

**A guest's upload,** with the consumer's command (20 bytes without its tick) and about 3 bytes for each older one: 12 + 30 = 42 bytes, 60 times a second, is 2.5 KB/s, and 4.9 on the wire. With four seats, 7.9 and 10.3. If every field changed every tick, 20.3 and 22.7.

**The budget does not count on deltas.** They are there for the rest of the state, where most fields stand still from send to send, and they cost figures no extra code. In slice 7, whose motion is made up as well, they save 28 % of the figures:

| Slice 7, against the row of 8 ticks before | Mean bits of 906 | Saved |
|---|---|---|
| Stands (under 0.5 m/s), and only breathes | 344 to 369 | 59 to 62 % |
| Under 5 m/s | 675 to 688 | 24 to 25 % |
| Faster | 757 to 761 | 16 to 17 % |
| In the air, falling or down | 682 to 689 | 24 to 25 % |

Its joints follow smooth curves, and the first consumer's are bodies that also shake. So the 11 % measured on its matches is still the number to plan with.

## Public API

These signatures were compiled with Blood 0.0.19 as a package with empty bodies; those of slices 1 and 6 are as built. Private fields, most doc comments, derives and defaults are left out here. The three calls of section 15 were not compiled.

```blood
namespace netcode

// schema.blood
@derive(Copy, Eq, std.Json)
pub enum Field {
    Flag
    Uint { bits: u32 }
    Int { bits: u32 }
    Angle { bits: u32 }
    Scalar { min: f32, max: f32, step: f32 }
    Place { reach: f32, step: f32 }
    Near { reach: f32, step: f32 }
    Turn { bits: u32 }
}
pub struct Kind { name: str, slots: u32 = 1u32, fields: Vec<Field>, on_change: bool = false }
pub struct Schema { kinds: Vec<Kind>, command: Vec<Field>, hz: u32 = 60u32, send_every: u32 = 2u32, commands: u32 = 4u32 }
pub fn Schema.check(s: Schema) fails { core.Diagnostic }
pub fn Schema.hash(s: Schema) -> u64
pub fn Schema.row_bits(s: Schema, kind: u32) -> u32
pub fn Schema.view(s: Schema) -> SchemaView                 // what each field costs, and its error; show() prints it

// rows.blood: the values of one row, put and got in the order of its fields. It keeps its storage.
pub enum Value { Flag(bool), Uint(u32), Int(i32), Real(f32), Vector(core.V3), Turn(core.Quat) }
pub struct Row { .. }
pub fn Row.clear(mut r: Row)
pub fn Row.put(mut r: Row, v: Value)
pub fn Row.put_flag(mut r: Row, v: bool)     // put_uint, put_int, put_f32, put_v3, put_quat
pub fn Row.rewind(mut r: Row)
pub fn Row.flag(mut r: Row) -> bool          // uint, int, f32, v3, quat
pub fn Row.fine(r: Row) -> bool              // false once a value was got as something it is not; problem() says which

// a checked schema. Steps are a row in whole numbers, `size` of them, in a buffer of the caller's
pub struct Plan { schema: Schema, kinds: Vec<RowPlan>, command: RowPlan, hash: u64 }
pub struct RowPlan { name: str, size: u32, bits: u32, most_delta_bits: u32, hash: u32, fields: Vec<Field>, .. }
pub enum Packed { Fine { clamped: u32 }, NotFinite { field: u32 }, WrongShape { field: u32 } }
pub fn Plan.open(move schema: Schema) -> Plan fails { core.Diagnostic }
pub fn RowPlan.pack(p: RowPlan, row: Row, mut out: [u32]) -> Packed
pub fn RowPlan.problem(p: RowPlan, slot: u32, row: Row, packed: Packed) -> Option<core.Diagnostic>
pub fn RowPlan.unpack(p: RowPlan, steps: [u32], mut row: Row)
pub fn RowPlan.place(p: RowPlan, steps: [u32]) -> core.V3
pub fn RowPlan.local(p: RowPlan, steps: [u32], field: u32) -> Value          // a Near as the way from the place
pub fn RowPlan.write(p: RowPlan, steps: [u32], mut w: BitWriter)
pub fn RowPlan.read(p: RowPlan, mut r: BitReader, data: [u8], mut out: [u32])
pub fn RowPlan.delta_bits(p: RowPlan, base: [u32], steps: [u32]) -> u32
pub fn RowPlan.write_delta(p: RowPlan, base: [u32], steps: [u32], mut w: BitWriter)
pub fn RowPlan.read_delta(p: RowPlan, mut r: BitReader, data: [u8], base: [u32], mut out: [u32])

// bits.blood. Also flags, 64 bits, bytes and text
pub fn BitWriter.sized(bytes: u64) -> BitWriter
pub fn BitWriter.put(mut w: BitWriter, value: u32, bits: u32) requires bits <= 32u32
pub fn BitWriter.put_varint(mut w: BitWriter, value: u32)
pub fn BitReader.get(mut r: BitReader, data: [u8], bits: u32) -> u32 requires bits <= 32u32
pub fn BitReader.get_varint(mut r: BitReader, data: [u8]) -> u32
pub fn BitReader.get_upto(mut r: BitReader, data: [u8], bits: u32, most: u32) -> u32    // get_varint_upto: a larger one is refused
pub fn BitReader.fine(r: BitReader) -> bool
pub fn BitReader.done(r: BitReader, data: [u8]) -> bool                                 // fine, and fewer than 8 bits left

// seats.blood: in the game's state
pub enum SeatUse { Open, Held, Absent }
pub struct Seat { use: SeatUse, member: u32, local: u32, actor: u64, since: u32 }
pub struct Seats { seats: Vec<Seat> }
pub fn Seats.new(count: u32) -> Seats
pub fn Seats.sit(mut s: Seats, member: u32, locals: [u32], tick: u32, mut out: [u32]) -> bool   // all or none
pub fn Seats.give(mut s: Seats, seat: u32, actor: u64) -> bool
pub fn Seats.leave(mut s: Seats, seat: u32)
pub fn Seats.of_actor(s: Seats, actor: u64) -> Option<u32>
pub fn Seats.follow(mut s: Seats, news: [MemberNews], tick: u32)    // Absent, Back and Left

// wire.blood: what several parts share. Also the tags, the channels and `widen`, for numbers sent as 16 bits
pub enum MemberChange { Asked, Absent, Back, Left }
pub struct MemberNews { change: MemberChange, member: u32, local: u32, all: bool, wish: u32 }    // all: the machine, not one player
pub struct Ack { newest: Option<u32>, before: u32 }          // take() and has()

// inputs.blood: what one tick takes from the network
pub struct CommandInfo { seat: u32, tick: u32, repeated: u32 }
pub struct TickInput { tick: u32, news: Vec<MemberNews>, commands: Vec<CommandInfo>, .. }
pub fn TickInput.command(t: TickInput, seat: u32, mut row: Row) -> Option<CommandInfo>

// host.blood
pub struct HostOptions { content: u64, files: platform.SimFiles, code: str, max_members: u32 = 8u32, seats: u32 = 32u32, budget_bytes: u32 = 72000u32, hold_s: f32 = 60.0f32, silence_s: f32 = 5.0f32, link: platform.LinkId }
pub struct Message { member: u32, data: Vec<u8> }
pub fn places(max_members: u32) -> u32                              // for the transport: 40 for 8 members (section 12)
pub fn Host.open(move schema: Schema, move options: HostOptions) -> Host fails { core.Diagnostic }
pub fn Host.tick_input(h: Host) -> TickInput                        // with room for all seats
pub fn Host.row(h: Host, kind: u32) -> Row                          // with room for the kind's values
pub fn Host.command_row(h: Host) -> Row
pub fn Host.command(mut h: Host, local: u32, row: Row)              // the host's own players, before hear
pub fn Host.hear(mut h: Host, tick: u32, seats: Seats, mut out: TickInput) needs { platform.Net, platform.Telemetry, std.sys.Random, platform.Keeper }
pub fn Host.heard(mut h: Host, mut out: Message) -> bool            // what is not taken before the next hear is gone
pub fn Host.put(mut h: Host, kind: u32, slot: u32, row: Row)
pub fn Host.remove(mut h: Host, kind: u32, slot: u32)
pub fn Host.cut(mut h: Host, kind: u32, slot: u32)
pub fn Host.want(mut h: Host, member: u32, kind: u32, slot: u32, every: u32, weight: f32)
pub fn Host.guests(h: Host, mut out: Vec<u32>)                      // for want: members, also those that only watch
pub fn Host.send(mut h: Host, seats: Seats) needs { platform.Net, platform.Telemetry, platform.Keeper }
pub fn Host.say(mut h: Host, member: u32, data: [u8]) -> bool needs { platform.Net }    // up to 32 KiB; member 0 for all
pub fn Host.refuse(mut h: Host, member: u32, reason: str) needs { platform.Net, platform.Telemetry }
pub fn Host.kick(mut h: Host, member: u32, reason: str) needs { platform.Net, platform.Telemetry }
pub fn Host.close(mut h: Host, reason: str) needs { platform.Net, platform.Telemetry, platform.Keeper }
pub fn Host.view(h: Host) -> HostView
pub fn Host.note_problem(h: Host) -> Option<core.Diagnostic>        // under `sausage dev` (ADR 0086)
pub fn Host.watch_files(mut h: Host) needs { platform.Assets, platform.Net, platform.Telemetry, platform.Keeper }        // after `hear`
pub fn Host.problem(h: Host) -> Option<core.Diagnostic>             // why it closed by itself
pub fn Host.tape_problem(h: Host) -> Option<core.Diagnostic>

// guest.blood
pub struct GuestOptions { content: u64, files: platform.SimFiles, code: str, name: str, ticket: Vec<u8>, delay_ticks: f32 = 6.0f32, reach_ticks: f32 = 6.0f32, link: platform.LinkId }
pub enum GuestState { Joining, Watching, Playing, Stalled, Over }
pub enum Shown { Nothing, Between, Reached, Held }
pub fn Guest.open(move schema: Schema, move options: GuestOptions) -> Guest fails { core.Diagnostic }
pub fn Guest.row(g: Guest, kind: u32) -> Row                        // and command_row
pub fn Guest.ask(mut g: Guest, local: u32, wish: u32)
pub fn Guest.unask(mut g: Guest, local: u32)
pub fn Guest.hear(mut g: Guest) needs { platform.Net, platform.Telemetry, platform.Keeper }
pub fn Guest.heard(mut g: Guest, mut out: Message) -> bool
pub fn Guest.command(mut g: Guest, local: u32, row: Row)
pub fn Guest.send(mut g: Guest) needs { platform.Net, platform.Keeper }
pub fn Guest.state(g: Guest) -> GuestState
pub fn Guest.problem(g: Guest) -> Option<core.Diagnostic>
pub fn Guest.ticket(g: Guest) -> Vec<u8>
pub fn Guest.member(g: Guest) -> Option<u32>
pub fn Guest.seat(g: Guest, local: u32) -> Option<u32>
pub fn Guest.advance(mut g: Guest, dt: f32)
pub fn Guest.drawn(g: Guest) -> f64                                 // the tick that sample draws
pub fn Guest.sample(mut g: Guest, kind: u32, slot: u32, sooner: f32, mut row: Row) -> Shown
pub fn Guest.newest(g: Guest, kind: u32, slot: u32, mut row: Row) -> Option<u32>        // its tick
pub fn Guest.unapplied(g: Guest, local: u32, since: u32) -> u32                         // since: the tick of newest
pub fn Guest.unapplied_at(g: Guest, local: u32, since: u32, index: u32, mut row: Row) -> Option<u32>    // its tick; oldest first
pub fn Guest.corrected(mut g: Guest, off: core.V3)                  // for view and the counters only
pub fn Guest.say(mut g: Guest, data: [u8]) -> bool needs { platform.Net }               // up to 4 KiB
pub fn Guest.view(g: Guest) -> GuestView
pub fn Guest.note_problem(g: Guest) -> Option<core.Diagnostic>
pub fn Guest.watch_files(mut g: Guest) needs { platform.Assets, platform.Net, platform.Telemetry, platform.Keeper }
pub fn Guest.files_differ(g: Guest) -> Option<FilesDiffer>
pub fn Guest.tape_problem(g: Guest) -> Option<core.Diagnostic>

// predict.blood
pub struct Correction { off: core.V3, limit: f32 = 0.65f32, rate: f32 = 18.0f32 }
pub fn Correction.moved(mut c: Correction, shown: core.V3, right: core.V3)
pub fn Correction.settle(mut c: Correction, dt: f32)
```

A host's tick, in `app/`:

```blood
host.command(0u32, my_command)
host.hear(tick, state.seats, mut net)    // the network, into data
game.tick(mut state, frame, net)         // the simulation, from data
game.publish(state, mut host)            // put, want
host.send(state.seats)
```

`hear`, `send` and `close` need `platform.Keeper`. `sausage dev` provides it to a game; `app/` and tests that keep nothing provide `platform.NoKeeper`.

The heads of `host.blood` and `guest.blood` have the smallest whole tick of each side.

**Where slice 6 differs from the plan:**

- `Host.hear` takes the table of seats. Which commands a tick needs is asked of the state that the tick starts from. A table remembered from the last `send` would be the wrong one after a game went back.
- `Host.send` takes no tick: it is the one of the last `hear`, in the session's count.
- `Guest.unapplied` and `unapplied_at` take the tick that `newest` gave. The plan had one tick for all rows, and rows at half the rate are older than that.
- `Guest.sample` changes the guest: it has its work space and its counters there.
- 8 KB for each peer in a tick became a limit for each sort of packet (section 12).

## Rollout

Each slice comes with its tests, a budget test for its hot path, and its part of `view()`. "Chaos" is `netlab.Chaos` at a **100 ms round trip**, both ways, 60 s at 60 Hz, three seeds, with the loss and jitter given.

| Slice | Files | Needs | Proof |
|---|---|---|---|
| **0. Transport** | `platform/src/services.blood`, `types.blood`; `net/src/*`, `net/csrc/enet_shim.*`; `netlab/src/network.blood`, `chaos.blood`, `contract.blood`; `steam/src/session.blood`, `csrc/steam_shim.*`; since ADR 0074 also `platform/src/sockets.blood`, `net/csrc/links.c` and `net_dev`, with its ABI number | ADR 0074, phase 3 | `check_transport` with the three calls over ENet, Chaos and the fake Steam. Three packets a send at 2 % loss, ± 20 ms: over 97 % arrive with `send_unordered`. `receive` allocates nothing on `net.Live` |
| **1. Bits and schema** | `netcode/package.blood`, `bits.blood`, `quant.blood`, `schema.blood`, `rows.blood`, all with tests; `workspace.blood`. Deltas are here, as slices 2 and 3 both use them | — | Every bound of section 4 on a million seeded values. A million random and cut packets: no trap, no value out of range. Every bad schema has its diagnostic |
| **2. Snapshots** | `snapshot.blood`, `priority.blood` | 1 | A sender and a receiver without a session, over Chaos at **5 % and 20 % loss, ± 20 ms, 2 % copies**: every row the guest has is equal to the bit to the host's of that tick. With a budget of a third of the need, no row waits more than 8 sends, and no second goes over the budget |
| **3. Clock and inputs** | `clock.blood`, `inputs.blood` | 1 | Chaos at **5 %, ± 20 ms**: under 0.5 % of ticks repeat a command after the first 2 s, every press counts once, and the lead settles within 2 s when the round trip goes from 40 to 160 ms |
| **4. Seats and hello** | `seats.blood`, `members.blood`, `hello.blood` | 1 | Chaos at **10 %, ± 20 ms**: 7 machines with 4 players each join. One drops and comes back to its seats; a used, a wrong and an expired ticket are refused. Each mismatch gives its diagnostic. A replay of the recorded `TickInput`s gives the same `Seats` |
| **5. Drawing and correcting** | `blend.blood`, `predict.blood` | 1 | On made-up samples with gaps: never `NaN`, never past `reach_ticks`, never blended across a `life`. Corrections shrink at every step |
| **6. Host and guest.** *Built* | `host.blood`, `guest.blood`, `view.blood`; channel 7 in `observe/src/perf.blood` | 0, 2, 3, 4, 5 | A `Lab` of a host and 3 guests at **2 %, ± 10 ms**. Hostile guests: floods, noise, other people's seats, old tickets; the honest guests' reports stay within their limits. No allocation in a tick after the first 2 s |
| **7. Acceptance.** *Built* | `examples/sandbox_netcode`, `compat/checks.toml` | 6 | 22 moving figures of 15 bones, 7 guests, seats on every machine, at **2 %, ± 10 ms**: all events agree, roots at p95 within 10 cm of the host's at the same drawn tick, at most 72 KB/s of state to each guest, one guest drops and returns. The same seed gives the same report to the byte. Then once over ENet on the loopback |
| **8. The first consumer** | in its own repository | 7, 9 | Its own limits for loss: hips within 8 cm, one press for one action, and the ball on the right carrier after possession changes |
| **9. Under `sausage dev`.** *Built* | `runner`, `guest`, `cli/src/glue.blood` | 6, and phase 3 of ADR 0074 | A take keeps `TickInput`s beside `InputFrame`s and repeats to the byte. A guest stays connected across a reload. [ADR 0086](0086-online-play-under-sausage-dev.md) has how, and `examples/dev_proof -- --session` proves it with two games under `sausage dev` and a guest beside them |

**Slice 6, as measured** (`session_tests.blood`, 100 ms ± 10 ms, 2 % loss, 62 s, three seeds, a host with one player and guests with 2, 1 and 2; the third is away for 3 s): what a guest draws is off by 3.2 mm at p95 from where the host had it at the drawn tick, and by 2 to 9 cm at most, after several losses in a row. Its own actor, worked out from `newest` and `unapplied`, is off by 2.3 mm at p95 (up to 1 cm for the guest that came back). All 187 cues come once and in order, no row that stands still ever reads as stale, 0 to 6 commands of each guest came late in a minute, and the recorded `TickInput`s alone make the same game. With a flood, noise and stolen tickets beside them the honest guests stay within the same limits. A short session runs over ENet on the loopback too (`packages/net/src/session_tests.blood`).

**Slice 7, as measured** (`blood run --release examples/sandbox_netcode`, 100 ms ± 10 ms, 2 % loss). Figures chase a crown: they start, stop, turn, jump, shove, bump and fall, and four of five move at any time. 14 are played, by 1 to 3 players on each of 8 machines, and the game plays the rest. One guest with three players is away for 3.3 s. Bytes are counted at the transport, outside of netcode.

| 60 s, the worst of 7 guests | Limit | Seed 1 | Seed 2 | Seed 3 |
|---|---|---|---|---|
| Facts that every machine told, the same and in the same order | all | 837 of 837 | 848 of 848 | 810 of 810 |
| Root at p95, against the host's at the drawn tick | 10 cm | 0.89 cm | 0.93 cm | 0.81 cm |
| The furthest that a root ever was off | | 32 cm | 37 cm | 22 cm |
| State in the busiest second | 72 KB/s | 62.2 | 61.9 | 62.2 |
| State on average | | 55.1 | 55.1 | 55.3 |
| The guest that dropped is the same member in the same seats | yes | yes | yes | yes |

- **The same seed gives the same report to the byte,** and the recorded `TickInput`s alone make the same match.
- **By kind,** to each guest on average: figures 50.4 KB/s, what a guest needs to foresee its own 0.5, facts 0.3, the crown 0.2, the score and the clock 0.03. From a guest come 1.2 to 2.3 KB/s.
- **A guest's own figure,** foreseen from `newest` and `unapplied`, is off by at most 0.29 cm at p95 while nobody is within 2 m of it, and by 19 to 29 cm at p95 over the whole match, where others shove it and bump into it. Guests cannot foresee that, as section 9 says.
- **The host's state goes back** three times in 45 s, also over 2 % loss: to a table that has a member as present which is away, to one that has it as away while it is back, and to before anybody was seated. All events agree, everybody gets its seats, and no figure is seen to slide: for at most 4.8 ticks one stands where it was. Without `cut` the proof fails.
- **The 16 bits of a tick come round** in a match that starts shortly before that, and in one of 21 minutes from tick 0 (`--long`), in which the numbers of the state packets and of the input packets of one connection come round as well. The limits hold: 17,975 facts, 0.85 cm, 62.9 KB/s.
- **Over real ENet** (`--enet`, three times): 8 processes on the loopback, each with its own socket and clock, 30 s in real time. One ends without a word, is `Absent` after 5 s, and another process comes back with its ticket. All facts agree, and roots are off by 0.7 to 1.0 cm at p95. The state for the guest that is gone reaches 72.0 KB/s, and the others' at most 49: without acknowledgements every row goes whole, until the budget stops it.
- **Not proved:** a link that is full, as `netlab` has no model of one (see Left out), a real link, two machines, and people at the pads.

```text
0 ──────────────────────────┐
1 ──┬── 2 ──┐               │
    ├── 3 ──┤               │
    ├── 4 ──┼──────────── 6 ┴── 7 ──┐
    └── 5 ──┘               └── 9 ──┴── 8
```

**In parallel:** 0 and 1 at once; then 2, 3, 4 and 5 at once, as they share no file and use only slice 1 and `wire.blood`. Slices 2 to 4 test over Chaos before slice 0 is in by sending each packet of a send on its own channel. 6 is for one person. 7 and 9 do not depend on each other, and 8 waits for both, so that the first consumer can work on online play under `sausage dev`. Slice 0 changes the `platform` contract that everything uses, so it should be short and go in early.

ARCHITECTURE.md §6.7 is in line with this ADR.

## Left out

- Rollback, lockstep, moving a match to another host, and rewinding for hits (section 1).
- **Adapting to the link:** a budget that follows congestion, and a delay that follows jitter. `netlab` has no model of a full link (ADR 0062), so neither could be proved. That model comes first.
- **Finding a match, lobbies, invitations:** `platform.Online`. Voice: ADR 0075. Encryption: the transport's.
- **Predicting other actors, or bodies.** Guests have no physics.
- **Any notion of distance** or area of interest beyond `want`.
- **Kinds of thousands of rows,** worlds that a guest sees only a part of, and joining several hosts.
- **Entropy coding,** and prediction from two baselines: hands moved on by 9 to 12 ticks are as far off as hands held still, so there is little to gain on figures.
- A graph overlay, a TOML schema, a way to keep a session across a restart of the host.

## Rejected

- **Absolute snapshots only, as the consumer has.** Simpler, and for figures nearly as small. But "send until acknowledged" for state that seldom changes needs the acknowledgements anyway, and deltas then cost one more function.
- **One baseline for a whole snapshot.** With several packets a send, one loss would make the whole send useless as a baseline. At 2 % loss and 3 packets that is 6 % of sends. It also does not allow rows at different rates.
- **Let ENet split a big snapshot.** It then sends it reliably, so one lost piece holds back the newer ones.
- **`bind.Pack` or JSON of the game's structs on the wire.** Whole floats, no limits on ranges, and any change to a struct changes the wire unseen. ARCHITECTURE.md §6.7 names `bind.Pack`; it is right for the state and for `TickInput`, and wrong here.
- **A trait that each row type derives.** Nicer to use. But interpolation, deltas, checks and the hash would be made anew for each type, and a hostile packet would meet code that every game generates for itself. A deriver can be put on top of `Row` later without touching the wire.
- **Separate channels instead of `send_unordered`.** It works for the packets of one send, as measured. It takes three channels, runs into those of voice, and still drops a whole send that a later one overtakes.
- **Using the newest command as it arrives, without ticks,** as the consumer does. It adds no waiting, but with jitter one tick gets two commands and the next none, and a prediction cannot know which tick had which.
- **Seats kept by the session, outside the state.** A tape would not know who played what.
- **Steam account ids as identity.** Not there on ENet. The ticket says who comes back, everywhere. Only the list of the kicked uses the account, where there is one (section 7).

## Where the evidence is thin

- **The recordings used bots.** Human input and different body rigs may produce other results.
- **The rest of the state is an estimate:** 460 bytes from reading the consumer's writer, checked against one measured total. What deltas save on it is not measured.
- **Processor time is measured for rows alone,** with `blood bench` on one desktop machine that other work was using: 22 rows of 15 bones take 8 to 10 µs to pack into whole numbers and 7 to 9 µs to write, whole or as deltas; 5 to 7 µs to read and about 3 µs to unpack. Working out how long the deltas are takes 4 to 5 µs. So 3,150 rows a second for 7 guests (8 near and 14 far: 15 × 30 × 7) are about 2 ms of each second. Choosing the rows and keeping the baselines is not in it; section 14 has the time of a whole tick.
- **Jitter of Chaos** is drawn for each datagram on its own, which is harsher than most links for packets sent together. Nothing here was tried on a real one.
- **Steam's relay has never been run against Steam** (ADR 0068). The 1200 bytes are the consumer's number, and its relay play is not verified either.
- **A guest that builds a scene and does not call `hear` for 5 s or more can lose its connection.** The consumer raised ENet's limit to 15 s for this, and `packages/net` has no such setting. The ticket brings the guest back.
