# ADR 0086: Online Play Under `sausage dev`: a Note and a Tape

- **Date:** 2026-12-25
- **Status:** Accepted. Parts 1 to 5 are built: see [As built: parts 1 and 3](#as-built-parts-1-and-3), [What part 2 built](#what-part-2-built), [As built: part 4](#as-built-part-4) and [As built: part 5](#as-built-part-5). Part 6 is optional and open
- **Amended by:** [ADR 0102](0102-external-history.md) (opted-in games only)
- **Builds on:** [ADR 0010](0010-record-and-loop.md) (takes), [ADR 0020](0020-live-timeline-and-rolling-dvr.md) (DVR), [ADR 0071](0071-each-load-its-own-across-reloads.md) (reload), [ADR 0074](0074-core-and-optional-modules.md) (links outside the game), [ADR 0084](0084-headless-replay.md) (`loop run`)
- **Is:** slice 9 of [ADR 0079](0079-netcode.md)

## Questions for the owner

**Answered on 2026-12-25:** all five recommendations are accepted.

1. **Do guests see it when the host loops or scrubs?** *Recommended: no. For them the game stands still, and goes on when the host is live again. A loop shown to guests would send them back in time every few seconds, and their input could not count.*
2. **How long does a guest wait for a host that stands still under `sausage dev`?** Today it gives up after 10 s, which is shorter than one look at a trap. *Recommended: one hour when the host says that it runs under `sausage dev`, and 10 s as today for every other host. A host whose process ended is noticed by the transport, as today.*
3. **May `Host.hear`, `Host.send` and their like in `Guest` need one more service?** Every caller then has to provide it, also in tests and in the shipped game (one line, `NoKeeper`). *Recommended: yes. The compiler then finds a game that forgot it. The other way is a second set of calls for development, and a take that quietly lacks the network.*
4. **Is a guest's take to hold what the guest drew?** *Recommended: no, not yet. A guest's take holds its pads. To repeat a fault in the rules, record on the host, which runs them. A guest's rows are about 60 KB/s.*
5. **Should `sausage dev` start several players at once?** *Recommended: later, as part 6. Until then each player has its own worktree or copy of the project.*

## Context

`sausage dev` keeps the sockets across a reload (`platform.Sockets`, ADR 0074). `netcode.Host` and `Guest` are made anew with each build, so everybody is thrown out. Takes and the DVR hold one `InputFrame` a tick, and what came over the network is not in them.

**To be met:** a take keeps `TickInput`s beside `InputFrame`s and repeats to the byte, and a guest stays connected across a reload.

What makes this smaller than it looks:

- `TickInput` is all that the network gives to the rules, but for `Host.heard`, the messages that guests sent. A game may use those in its tick too, so they have to be on the tape as well.
- Session ticks only go up, whatever the game's tick does. A game that goes back in time already has a session that goes on.
- **A new `Host` needs very little of the old one.** This was tried, see [What was checked](#what-was-checked): who the members are, a few counters, and 2 bits for each row. Not the rows, baselines, commands or buffers.

## Decision

The session stays in the game library, in the game's `Show`. The runner holds two things for it, both plain bytes that it does not read: **a note**, from which the next build goes on, and **a tape** of what each tick was given.

### 1. One service in `platform`

```blood
pub enum TickSource { Live, Kept, Takeover }
pub struct TickRead { pub source: TickSource = .Live, pub length: u32 = 0u32 }

pub service Keeper {
    fn tick(key: u32, mut into: [u8]) -> TickRead   // how this tick runs, and its bytes from the tape
    fn keep_tick(key: u32, data: [u8])              // what the tick was given, for the tape and the DVR
    fn note(key: u32, data: [u8]) -> bool           // false: nothing here outlives the game
    fn noted(key: u32, mut into: [u8]) -> u32
}
```

- `key` is the number of the session's `LinkId`. It may be in the state, and a run never uses it twice. So a game can have two sessions, over any transport.
- `sausage dev` answers it from the runner, over four new functions in the core table. `SAUSAGE_API_VERSION` goes from 31 to 32. The glue provides it to `on_reload` and `tick`.
- **A shipped game provides `platform.NoKeeper`:** every tick is live, and `note` returns false. That false also tells `netcode` that it is not under `sausage dev`.
- A length larger than `into` means that the bytes did not fit. `netcode` then reports `netcode.tape_too_long` and does not guess.

`netcode` stays in Ring 1 with `caps: []`. Only `runner` and `guest` (Ring 2, dev only) touch the ABI.

### 2. Where the session lives across a reload

| | A. Kept in the program around the game | B. Packed whole and carried across | C. Dropped, joined again by ticket | **D. A note (proposed)** |
|---|---|---|---|---|
| ABI | About 35 calls to batch, with rows and pictures | 1 to 2 calls | None for the guest; the host still needs a note, or its tickets are worthless | 4 calls, with the tape |
| Code | A second `Host` and `Guest` that pass everything on | Every struct packable. `HotState` refuses the fixed arrays in `Members`, and wants a default for every field | Little | One small format |
| Bytes | None | About 300 KB, by estimate | As D | A few hundred, and up to 1 KB of lives |
| The guest sees | Nothing | Nothing | A blank and a join at each save | Nothing, by the test below |
| `netcode` itself changes in the edit | `sausage dev` has to be started again | Unsafe: old bytes, new types | As D | Goes on, unless the note's own format changed |
| The game's schema changes | Session has to be opened again | As above | As D | Members kept, guests need the new build ([section 4](#4-when-the-edit-changes-more-than-code)) |
| After a trap | Goes on | Lost, unless packed every tick | As D | Goes on, from the last good tick |

**The host's note** has a format version, a hash of the schema, the `content`, the digest of the files (since [ADR 0089, slice 3b](0089-content-packs-vfs-and-streaming.md#as-built-slice-3b)), the session tick, the members (seats, ticket, transport peer, who is away or on the way out), who is connected without a welcome and since when, the next sequence of each link, each row's `life`, and each player's last command with those that wait for the next 8 ticks. `Host` writes it at the end of each live `hear` and `send`, into a buffer of fixed size. A trap cannot take it away.

**The game's part:** `on_reload` opens the `Host` as at the start, with its `LinkId`. `netcode` finds the note itself. The game then puts all its rows and `want`s again, which it has to do for a new `Host` anyway. Rows it no longer puts are told to the guests as gone. Every row goes out whole once: 450 to 600 more rows for each guest over four reloads, in the test.

**The guest's note** is its ticket and its peer. A new `Guest` says hello again over the connection it has. The host knows the member by its connection, keeps it and its seats, and sends the state from the start. A guest that reloads therefore has no rows for about a quarter of a second at a delay of 100 ms.

### 3. A tick that is not live does not touch the network

| Source | When | `hear` gives | `say`, `send`, `refuse`, `kick`, `close` |
|---|---|---|---|
| `Live` | Play, and a step past the newest tick | What came | Do their work |
| `Kept` | Loop, scrub, step back, DVR export, `loop run` | The tape's `TickInput` and messages | Do nothing |
| `Takeover` | The first tick of a build that is on trial | The last tick's commands again, no news and no messages | Do nothing |

In a kept tick a `Guest` leaves its picture as it is, since rows are not on the tape (question 4).

`Takeover` is there because a new build can trap in its first tick, and the old one then goes on. The trial must not have eaten a packet or written a note.

A game can also use a link without `netcode`. So the `Sockets` of `net_dev` are silent in ticks that are not live: `poll` has nothing, `send` drops, and `host` and `connect` give the `LinkId` of the recorded tick and open nothing.

**What people see:**

| | The others see |
|---|---|
| The host saves an edit | Nothing |
| The host's new build does not compile | Nothing; the old one goes on |
| The host traps without ADR 0102 | The game stands still (`Stalled` after 45 ticks). It goes on with the build that fixes it |
| The host holds, scrubs or loops | The same. Their input of that time is not used |
| The host steps past the newest tick | One tick of the game for each step |
| The host goes on from an earlier tick without ADR 0102 | The world jumps to there. They stay in it, with their seats |
| A guest saves an edit | News `Back`, without an `Absent`. Its seats are kept, and it blanks for a moment |
| A guest traps, holds or scrubs | `Absent` after 5 s, as on a bad line, then `Back` |

- When the game's tick is no longer where the session last saw it, `Host` cuts all rows by itself and tells the news of who is here again. The game does not have to know that somebody scrubbed.
- **Patience.** The welcome tells the guest how long to wait for a silent host, so the wire version goes to 2. A host for which `note` returned true says one hour. It also does not remove a member for silence while the connection is open, and does not count the talk that piled up while it stood still: 128 KiB of it in one tick removes a member today, which about 30 s of steady talk can reach.
- **The queue.** The runner keeps the links alive while the game does not poll, and I found no bound on what ENet then queues. After one second without a poll, `net_dev` takes the packets itself: it keeps the reliable ones and drops the others, which are old by then.
- Presses are counters. Those made during a pause all arrive at once after it. A guest should not count presses while its phase is `Stalled`; the guide has to say so.

### 4. When the edit changes more than code

- **The schema or the `content`:** the host keeps the members and their seats. It ends each guest's connection with `netcode.schema_differs` or `netcode.content_differs`, the answers that a hello gets today, and says that the ticket stays good. A guest comes back when its game has the new build and connects again, within the 60 s that a seat is kept. A game should not make `content` out of files that change with each save.
- **The files,** with `sausage dev --mods`: the session goes on, and the log says so. Members stay, and whoever joins later is compared with the new files.
- **The format of the note**, by somebody who works on `netcode`: the note is refused with a diagnostic (`netcode.note_differs`, with both versions), and the session begins anew.
- **The commands' fields:** an old take has other fields than the game. It is refused with a diagnostic that names the first field that differs, as a wrong command would only look like a fault in the game.

### 5. The tape

- **What a tick has:** the `TickInput` (commands, how often each was repeated, news) and the messages of `heard`, in an encoding that `netcode` owns and gives a version. Not `bind.Pack`: its bytes follow the struct, and a take that is kept as a test (ADR 0084) must outlive a change to the struct. With six players of three fields, `bind.Pack` took 72 to 75 bytes a tick and JSON 591, so the encoding should be near 75. The longest take (36,000 ticks) then has about 3 MB.
- **No secrets.** Tickets, codes and peers are not in a `TickInput`. A message holds what the game put there; the guide has to say that it lands on takes.
- **The file:** `ticks.bin` beside `take.json`, which names it with its count, its length and a hash. Such a take has `version: 2`. A take without network stays at version 1, byte for byte as today.
- **Old takes play as before.** An older engine refuses version 2 with `loop.bad_take`, as it does now. A `ticks.bin` that is missing or cut short is `loop.bad_take` too.
- **The DVR** has the same bytes in each of its slots, and uses the slots' buffers again. An export, a crash take and the undo of a request carry them. A crash take also has those of the tick that trapped: `keep_tick` runs before the game's rules do.
- **`sausage loop run`** has no sockets and needs none. There is no note, so `on_reload` opens a fresh, silent `Host`, and every tick is `Kept`. A tick without bytes on a take that has them is a diagnostic, not an empty network.
- **A take repeats only what is on it.** Rules that read `Host`'s statistics, or a guest's picture, go another way. `loop run` finds this, as it compares every tick.

### 6. Several players on one machine

Today a second `sausage dev` in the same folder starts, but it clears the libraries in `.sausage/dev`, writes the same `state.json`, and gets no requests. Two worktrees or copies work, as nothing is shared, and `NetOver` connects them over `127.0.0.1`.

Part 6 would add `sausage dev --guests N`: one build, `N + 1` runners, each with its own folder for state and takes, and the same reload sent to all. The game asks `HostFacts` which of them it is. It is last because nothing else needs it, and because the proof of part 5 needs two processes anyway and will show what is missing. For most work `netlab.Lab` stays the better tool: host and guests in one process, from one seed.

### 7. Rings, shipping, secrets, allocations

- **Ship:** `Keeper` is a contract with an empty layer. No code of the tape or the note's store is linked into `app/`. The code in `netcode` that writes a note asks first whether anybody keeps it.
- **Secrets:** a note has tickets. It is only in the runner's memory, is wiped by `Host.close` and at the end, and never goes into takes, logs, crash reports or `state.json`. An inspector may show its length and nothing else.
- **Allocations:** the note and the tick are written into buffers that `Host` and `Guest` make when they open. The allocation tests of slice 6 run again with a keeper that keeps.

## Work

Sizes are lines with tests, by estimate.

| Part | Where | After | Done when | Size |
|---|---|---|---|---|
| **1. Standing still.** *Built* | `netcode` | – | After a host's pause of 8, 12 and 70 s in `netlab` all guests play again, and their commands count within 90 ticks. A shipped host's guests still give up after 10 s | 250 |
| **2. The keeper.** *Built* | `platform`, `runner`, `guest`, `cli/src/glue.blood` | – | A game that stores bytes of its own with `keep_tick` gets them back in loop, scrub, export, crash take and `loop run`. Old takes play. A trial build that traps leaves tape and note untouched | 700 |
| **3. The note.** *Built* | `netcode` | – (a keeper made for the test) | Four new `Host`s in one session over a bad line: no guest leaves `Playing`, no command lost, no cue lost or told twice, no row held. A `Guest` begins anew and keeps its seats. No allocation in steady state | 500 |
| **4. Joining them.** *Built* | `netcode`, `net_dev` | 2, 3 | A recorded session with joins, a drop and messages repeats to the byte over `Lab`, and sends nothing while it does. The queue of a held host stays bounded | 450 |
| **5. The proof.** *Built* | `examples/dev_proof`, `compat/checks.toml`, the guide | 1, 4 | Two processes over ENet, through a reload, a new field, a trap with its fix, a loop and a scrub. The guest is connected to the end, and `loop run` of the host's take exits with 0 | 500 |
| **6. `--guests N`** (optional) | `cli`, `runner` | 5 | One command starts a host and two guests, and one edit reaches all three | 300 |

**In parallel:** 1, 2 and 3. 1 and 3 share the package and both touch `members.blood`, so 1 should go in first or be done by the same person. **2 changes the runner's table and `Play`, where ADR 0085 is being built:** it should begin when that is merged. Question 3 makes every caller of `Host.hear` provide `NoKeeper`, also the netcode sandbox, so that goes in with part 4 in one commit.

### A fault that this showed, now mended

A guest's command tick kept counting when no state came, against ADR 0079 section 2, so after a host's pause of 8 s the host repeated old commands for ten seconds. That is mended in `Clock`, whatever becomes of this ADR: after a pause of any length 16 or 17 ticks repeat a command. Only to stand still, as was tried here first, would have made a dead link worse, as the guest was then behind.

### As built: parts 1 and 3

With a keeper made for the tests (`standing_tests.blood`, `note_tests.blood`): one host and three guests in `netlab` at 100 ms ± 10 ms, seeds 1 to 3, 2 % loss.

| | Measured |
|---|---|
| Host's pause of 8, 12 and 70 s | All play again after 4 to 6 ticks. The last tick with an older command is the 48th or 49th; 37 to 39 ticks repeat one |
| The same with a host that nobody keeps | `Stalled`, and `Over` with `netcode.host_silent` after 10 s |
| Four new `Host`s in 60 s, two of them one tick apart | No tick outside `Playing`, none without a command, no news, 91 to 93 cues in order and once each. Drawn at most 4.4 to 9.7 cm off |
| Rows held in that | None on a line without loss. With 2 % loss 28 rows for 36 guests, seeds 1 to 12, and 34 with no reload at all: losses in a row hold a row up here and there, and reloads add none |
| A `Guest` begins anew | The same member and seats, 6 to 8 ticks outside `Playing`, no broken packet |
| The note | 391 bytes for 4 machines; 16,188 at most, for 64 machines and 4096 rows. The limit is 16,384. Version 2 of the note has the accounts of members and of who was kicked (ADR 0079, section 7): 25 bytes more for 4 machines, and the same limit. Version 3 has the connections without a welcome too: 1 byte more, and 17 for each. One that is silent then ends 10 s after its call, whatever builds came since, and one that waited for its turn is told to try again, as its hello is not in the note |
| Heap in a steady tick, with a keeper that keeps | None, for a host with 7 guests and for a guest |

**The 5 broken packets** of the trial came from the guest's last self, in two ways, each found by taking one guard away. Input packets of the old self that were still on their way acknowledged state that the new one never had, and the host then built deltas on it: up to 33 broken packets in a run. State packets sent before the hello was heard came after the welcome, and were deltas too: 2 in four runs. So the welcome says with which number the new self's input packets begin, and a guest drops state that is older than its welcome.

**Where this differs from the text above:**

- **`hear_kept`, `send_kept` and `close_kept` stood beside `hear`, `send` and `close`** until part 4, which gave the old names to the new calls.
- **Commands are in the note.** The trial found that they are not needed, and that held for its seed only: in 5 of 6 seeds some seat had no command in the first tick after a reload.
- **The guest's note also has how long to wait,** so that one that begins anew while the host stands still does not give up after 10 s.
- **A member is known by its connection, not by its ticket.** The ticket may have been used, or the new one may still be on its way.
- **Wishes are remembered,** with the seats, in the note too. A tick that trapped had perhaps heard one, and the build with the fix is told again. A message that a guest sent in such a tick is lost.
- **After a jump of the game's tick `Back` is told for everyone who is here,** not only for those whom the table has otherwise.
- **A kept host takes up to 16 MiB of talk from a guest in one tick,** instead of not counting it: it has no clock to know how long it stood still, and an hour of the most that `Guest.say` allows is 15 MB.
- **When the note is refused,** peers in the old session are told `netcode.host_left`, and new members get numbers that the table of seats does not have.
- **A tick that is not live gave an empty `TickInput`** until part 4.
- **A second tick on trial directly after a first,** with no live tick between, counts as a jump: rows are cut and `Back` is told. Nobody loses a seat.

### What part 2 built

`platform.Keeper` with `TickSource`, `TickRead` and `NoKeeper` (packages/platform/src/keeper.blood), as in section 1. The runner answers it (packages/runner/src/keeper.blood) over four functions of the core table, version 32. `netcode` asks it in `hear` and `send`; the tape and the silent sockets came with part 4.

**What a caller has to know**

- `Keeper.tick` can be asked again in the same tick. When `into` is too small nothing is written, and `length` is that of all the bytes. In a live tick it is 0.
- `Takeover` gives the bytes of the tick before, the one that the game stands at. What the trial keeps with `keep_tick` counts only when the build takes over. So a game calls `keep_tick` in every tick that is not `Kept`, before its rules run. A note written in a trial is dropped.
- In a `Kept` tick `keep_tick` stores nothing. It compares: other bytes than were given are told as `loop.other_tick_bytes`. Asking for a session that the tick has not is `loop.no_tick_bytes`, but only when the take has bytes at all, so an old take is not blamed.
- `on_reload` runs in a trial as `Takeover`, and before ticks that run again as `Kept` with length 0. `noted` always answers there.
- `note` returns true under `sausage dev` in every source, also where it writes nothing. Else `netcode` would take a loop for a shipped game. It returns false for a note that does not fit. An empty note wipes the one that is there.
- A request that is undone does not undo notes, as the session has gone on.

**Bounds.** Each is told once, until the next build or take:

| What | At most | Else |
|---|---|---|
| The bytes of a tick, for all sessions, with 8 for each | 64 KiB | `keeper.tick_too_long`: a recording ends before the tick, and the DVR's past begins after it |
| The bytes of a take | 64 MiB | `loop.tape_full`: the recording ends before the tick |
| The bytes in the DVR | 16 MiB | `dvr.short_past`: the oldest ticks go |
| A note | 64 KiB | `keeper.note_too_long`: false, and the old note is dropped, as it would be wrong |
| Notes | 8 sessions; one that was not written for 600 live ticks makes room | `keeper.too_many_notes`: false |

**The file.** `ticks.bin` begins with `SAUTICK1`. Then each tick has its length, and in it for each session its key, its length and its bytes; all numbers are `u32`, little-endian. `take.json` names it: `"ticks": {"file", "count", "bytes", "hash"}`, and has `version: 2`.

**`sausage tape diff` and `loop run`** name the first tick whose bytes differ or are missing. `loop run` tells it before a state that differs in the same tick or later, since that follows from it. The state file of the runner has `keeper`: how many bytes there are, and the length of each note.

**Otherwise than planned**

- The DVR has one buffer with the bytes of all its ticks, and not one in each slot. A slot each would have made 1,800 buffers, and each request copies the DVR to be able to undo it. The buffer grows to at most about four times what is kept, and then no more.
- For a `ticks.bin` that is missing or damaged, `sausage loop run` and `tape diff` say `tape.bad_file`, as they do for the other files of a take. The runner says `loop.bad_take`.
- A game that keeps nothing still pays one more access to the runner's store in each tick, about 0.5 µs.

**Cost**, on one machine (Linux, optimized build, median of 41 runs of 300 ticks; other work ran beside it). Live is a tick that asks, keeps and writes a note of the same size, and goes into the DVR. The rows include 1.3 µs that the same loop takes without bytes.

| Bytes in a tick | Live | Run again |
|---|---|---|
| None | 1.3 µs | – |
| 24 | 3.6 µs | 1.8 µs |
| 1,000 | 4.0 µs | 1.9 µs |
| 8,000 | 4.6 µs | 2.4 µs |
| 60,000 | 10.2 µs | 5.4 µs |

In a build that is not optimized, 24 bytes took 11.7 µs where nothing took 4.1. Most of either is the way to the runner's store, and not the bytes. In steady state nothing is allocated: a test with a limit of 0 has 2,000 ticks of 700 bytes, live and again, and `sausage test --max-allocs 0` passes for a game that hears something in every tick. A recording does allocate while its tape grows.

**Proved by** packages/runner/src/keeper_tests.blood, with a C game that has a world outside of its state, and by `blood run examples/dev_proof -- --keeper`: a game that mixes the clock of the machine into its state in every tick, through new code, a build that traps on trial, the timeline, a loop, an export, a trap, `loop run` of both takes, and a search for the note in every file that `sausage dev` wrote. **Not proved:** Windows and macOS; a take of an hour.

### As built: part 4

**Names.** `Host.hear`, `send` and `close`, and `Guest.hear` and `send`, need `platform.Keeper`. The `*_kept` calls are gone. `tape_problem` stands beside `note_problem`.

**The tape of a session** (packages/netcode/src/tape.blood) is written at the end of a live `hear`, before the rules run, under the number of the link.

- A host's tick has its `TickInput`, the messages of `heard`, whether it was closed, and the numbers of its members with whether each was here. So `guests`, `say`, `refuse` and `kick` answer the rules as they did.
- A guest's tick has its state, problem, member and seats, what it might still say, and the messages. Not its rows (question 4).
- Commands are kept as the steps that the host had, so they come back to the bit. A byte for each field of a command (three for one with a range) says what it was: a take with other fields is refused, and the first that differs is named.
- Tickets, codes and peers are not in it. A message is, as it was said.
- The first byte is a version. Another one, bytes that were cut or altered, and bytes of the other side are refused whole with `netcode.tape_differs`. The tick then has no commands, and the runner is told, so that `loop run` names it.
- `netcode.tape_too_long`: 65,528 bytes for one session in one tick. The runner then ends the recording and the DVR's past there.
- Reading and writing use buffers that are made once. A steady tick with a keeper takes nothing from the heap, live or run again, on either side.

**The sockets.** The runner tells every module how the game runs from here on: a fourth function in `SausageExt`, `run`, before each tick and `on_reload`, with the three sources and a fourth word, *undone*, for a build on trial that does not go on. `SAUSAGE_API_VERSION` is 33, and `SAUSAGE_NET_ABI` 3.

| | `Live` | `Kept` | `Takeover` |
|---|---|---|---|
| `poll`, `receive` | What came | Nothing, and it stays in the queue | The same |
| `send`, `drop_peer` | Go out | Go nowhere | The same |
| `host`, `connect` | Open | Open nothing, and give the link of then, or its refusal | Open. Closed again when the build does not go on |
| `close` | Closes | Does nothing | Closes when the build goes on |
| `info` | Of now | `open` is that of then, all else of now | Of now |

- The links that a tick opened, and those that it found closed, are on the tape under a key of the engine's own (`platform.ENGINE_KEYS` and up). A call that the tick did not make then fails with `net.not_live`.
- A build on trial that closes a link and opens its port again gets a link that says that port, and stands on another until the build goes on: the port stays with the old link, which the old build still needs when the new one traps. A plain game meets this with an `on_reload` that closes its link and hosts on a fixed port. (Until part 5 the new link took the port at once, and after a trap the old build had lost its session.)
- What only replays a take (`sausage loop run`, `sausage tape video`) tells the modules that all is of the past, also while it loads the game. So no port opens.

**The queue of a host that stands still.** After one second without a live poll, the ENet shim takes what arrives into a queue of its own: who joined and left, and the reliable packets, in their order. Others are dropped. It holds **16 MiB for each peer and 64 MiB for each link**, with 64 bytes counted for each entry. Beyond that the peer is disconnected, what waits of it is forgotten, the game hears `Disconnected`, and `net.queue_full` tells of it. When all together pass the 64 MiB, it is the peer that said the most, not the one that speaks next. During the first second ENet's own limit holds, which the shim sets to 4 MiB for each peer: what does not fit is sent again. The state file shows `waiting` and `waiting_bytes` for each link.

**Reading a tick of the past** (ADR 0085) is allowed with a connection open. It stays refused, with `dvr.not_repeatable`, in two cases:

- **A tick on the way heard something that the game did not keep.** The repeated tick would send and take nothing, but it would go another way, and the state shown would be wrong. `net_dev` marks such a tick by itself: an empty piece under the number of the link, which the game's own bytes replace. So a game over plain `platform.Net` is refused just for the ticks behind such a one, up to the next checkpoint. A loop over it still plays, and says `loop.not_kept` once.
- **A module has links open and no `run`.** It could still send and receive. No module of the engine is like that.

**Measured.** Bytes of a host's tick, without the 8 of its piece:

| | Bytes a tick |
|---|---|
| 1 machine, 2 players | 18 |
| 4 machines, 8 players | 46 |
| 8 machines, 16 players | 84 |
| A guest | 10 |
| The session of the proof, with joins, a drop and messages (3 seeds) | 122 on average, half have at most 38, the longest 18,166 |

Time, on one machine (Linux, optimized, medians; other work ran beside it): 0.43 µs to write a host's tick with 14 commands of three fields. A tick of that host that runs again takes 14 µs; the 22 numbers that the test game sends then go nowhere, but their cost is in it. A whole live tick of 8 machines takes 460 to 590 µs with or without a keeper; the difference is smaller than what other work on the machine did to it.

**Proved by**

- packages/netcode/src/tape_tests.blood: a session over `Lab` with joins, a drop and messages, seeds 1 to 3, runs again to the byte in rules, tape and answers, and sends nothing meanwhile. Loops and jumps with live guests, who stay and play on. Cut, altered and random bytes.
- The tests of `net`, `net_dev` and `runner`: the queue's order and both limits, a tick that runs again beside a live peer, a build on trial that goes on and one that does not, and what a module is told in each case.
- `blood run examples/dev_proof -- --net`: a game that hosts `netcode` under `sausage dev`, and a guest in a process of its own over ENet. New code, reads of past ticks, 2.5 s on the timeline, four passes of a loop, and `loop run` of its take while it plays on. The guest was the same member to the end.

**Otherwise than planned**

- The queue is in `net` and not in `net_dev`, beside ENet's own events, whose order it has to keep.
- `Takeover` opens links, against section 3. The first build that hosts could not start otherwise.
- `sausage dev` gives `on_reload` and `tick` of a game with `net` the service `std.sys.Random`, from which `Host.hear` draws tickets. Rules that draw from it do not repeat.
- A tick on trial leaves out the commands of a seat that was taken in the very last tick, as that tick had none for it.

**Not proved here:** a trap and a new field with a guest connected, and a guest under `sausage dev` in a real process, which part 5 has; Windows and macOS.

### As built: part 5

`blood run examples/dev_proof -- --session`: a game that hosts under `sausage dev`, a guest in a plain process, and a second game under a `sausage dev` of its own, in another folder, over ENet on the loopback. The game is the code of `sausage guide online`. The proof takes it out of the guide, builds it, and adds only what counts.

After each step the guests keep quiet until the host has all that they sent. Then the numbers of messages and presses are compared. The table has one run on Linux; how many ticks a trap undoes, and what is lost with them, differs from run to run.

| Step | What it showed |
|---|---|
| New code in the host | The guest stays. No message and no press lost; one tick of commands was used twice |
| A read of the past, 3 ticks | All three right, with the commands of then |
| The host stands on the timeline | The guest says that it waits. 11 packets with 759 bytes wait for the host. Nothing lost |
| A loop of 49 ticks in the host, 4 passes | Every pass ends the same. Afterwards 4 messages of the guest are lost: those of the part of the loop that has not happened |
| `sausage loop run` of the host's take | Exit code 0, 180 of 180 ticks the same, 6.7 kB |
| A build that closes the link, hosts on its port again and traps in its first tick | The old link, on its port, with its peer. Nothing lost |
| A new field in the host's state | Nothing lost |
| A trap in the host, and its fix | 40 ticks undone. 4 messages of the guest lost, 4 of the host said twice, no press lost. `loop run` plays the take of the crash to its end |
| A second game under `sausage dev` joins | The next free seat. Nothing lost |
| New code in that guest, then a new field | One or two ticks without a picture. Nothing lost |
| That guest stands on the timeline | The host hears `Absent` after 5 s, then `Back`. The same seat; nothing lost |
| A loop in that guest, 3 passes | Every pass ends the same. 7 messages said twice, 7 of the host not heard. `loop run` of its take: 120 of 120 ticks |
| A trap in that guest, and its fix | 53 ticks undone. 5 messages of the host not heard, 5 said twice |
| One edit in both at once | Nothing lost |
| A trap in both, the guest mended first | It waits for the host. 69 ticks undone, both together |
| The end | All are the members that they were, in their seats. None of 10 tickets in any file that `sausage dev` wrote |

**What is lost.** Nothing in a reload, a new field, a build that fails on trial, a read of the past and the timeline, on either side. After a trap and after a loop the state goes back, and what came since is not in it:

- **A trap** goes on from the last checkpoint, at most 60 ticks before it. The messages that this side heard since are lost for it, and it says again what it had said since, with the same numbers. That is more than the tick that trapped, of which part 3 told.
- **A loop** goes on from the tick at which it was stopped, and not from the end of the recording. The rest of the loop has not happened. The same is true when a person goes on from an earlier tick.
- **Presses are counters,** so the host loses none in either case. A guest that went back has a lower counter than the host knows. Rules that take the difference round 256 would see up to 255 presses, so a step of more than 127 has to count as none.

**Mended in parts 1 to 4**

- **`say` was true in the first tick of new code,** which sends nothing, so one message in the wrong tick was lost without a word. It is false now, on both sides, and says the same when that tick runs again. The game tries again in the next tick, as it does at any other false.
- **A guest that began anew dropped what the host had said to it** before the welcome came: about one round trip. It is given to the game now.
- **A build on trial that opened its port again** took it from the old one: see [part 4](#as-built-part-4).

**What is odd for a person who works this way**

- A guest that loads new code while the host stands still has no picture until the host goes on, as nobody answers its hello.
- After a loop or a trap of the host every guest is told as `Back`, also those that never left.
- Two `sausage dev` need two folders, until part 6. The second game is told where the first is with `sausage request '{"join": 7777}'`.

**Otherwise than planned**

- The session is opened in the first tick that finds none in the show, and not in `on_reload`. One place then has it for a new link and for a new build.
- The proof starts a small process beside itself that ends all the others when the proof is gone, also when that was killed. The last check is that no process and no port is left.

**Not proved:** Windows and macOS; two machines; a line that loses packets, with `sausage dev` on both sides (`netlab` has that for `netcode` alone); more than two guests.

## What was checked

Read in the code: the reload, tape, DVR, scrub and request paths of `runner`, the glue, `net_dev`, the ENet shim, and `netcode`. **Tried in a scratch copy of the packages, not committed:** one host and three guests in `netlab`, 100 ms ± 10 ms with 2 % loss, 3000 ticks, one seed.

| Question | Answer |
|---|---|
| Is the note enough? Four new `Host`s, two of them one tick apart | No guest left `Playing`, no news, no command repeated, 158 of 158 cues in order. Drawing at most 4.1 cm off; 5.0 cm without a reload |
| Is the row's `life` needed? | Yes. Without it 60 to 80 rows were held back, with jumps of up to 0.61 m |
| Can a guest begin anew on its connection? | Yes: same seats, playing after 8 ticks, rows after 15, 39 of 39 cues. It counted 5 broken packets, probably answers to its old self; not looked into |
| Does today's guest survive a pause of 12 s? | No: all three gave up after 10 s |
| Do the signatures hold? | The service, its empty layer, a call that wraps `Host.hear`, and a `Show` with an `Option<netcode.Host>` compile and pass a test |

**Not checked:** anything of this in the real runner or across the ABI; over ENet or Steam; a real take that repeats to the byte; a reload out of a trap; an edit of the schema; allocations of the new paths; Windows and macOS. That ENet's queue has no bound is from a search of its source, not from a test.

## Rejected

- **The session in the program around the game (A).** It would stay awake during a trap, but it needs a second face for the whole API, and a guest that is told nothing new sees a still picture either way.
- **The whole session packed (B).** The parts that are large are those that can be made again from the state.
- **Joining again by ticket (C).** For the guest that reloads, this is what is proposed, on the connection it has. For the host it would throw everybody out for a moment at each save, and still need the note.
- **The runner sending signs of life for a host that stands still.** It would have to know `netcode`'s wire. Saying once how long to wait does the same.
- **`TickInput` as JSON in `take.json`.** Eight times the bytes, in a file that is read whole.
- **The session in the state.** Tickets would get into takes, and a scrub would bring back members who left.

## Limits

- Real people wait while the host looks at a loop. `sausage dev` is no place for a match with strangers.
- A take with network that is loaded plays, but its session is over: going on live from it, the game finds its link closed.
- A tick with more messages than the buffer holds ends the recording there, with a diagnostic. The limit is 64 KiB for all sessions of a tick.
- The host's process has to live. Starting `sausage dev` again, or changing the runner, ends the session.
