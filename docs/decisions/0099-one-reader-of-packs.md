# ADR 0099: One Reader of Packs: C Gets Only the Pieces

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-26, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0005](0005-hot-reload-seam-as-built.md), [ADR 0027](0027-scoped-assets-and-transitions.md), [ADR 0054](0054-compatibility-matrix.md), [ADR 0074](0074-core-and-optional-modules.md)
- **Amends:** [ADR 0089](0089-content-packs-vfs-and-streaming.md): "The reader in C", what "Generations and what a game asks" says of the table in C, and the worker of slice 4, which becomes a thread

**In short.** Two programs of ours read the table of a `.patty` pack: one in Blood, and one in C for the threads that load. From now on only Blood does. With each request it tells C which pieces an asset is made of, and C checks those numbers and reads. While this was written, a change that only one of the two readers learned had stopped every game with ground in it from starting. Before that, another fault of today is mended: a disk that hangs keeps a game from closing, for ever. The loader's threads stay C.

## Open questions (all answered as recommended)

1. **Do the threads of the loader stay C, for now?** To write them in Blood was the reason for this ADR. Measured again, that is no faster than C could be, and once C reads no table, it is no safer either. This is not about `content.bring`, which copies optional packs on a thread in Blood, and stays in Blood. *(Recommended: yes. What we measured, and what would open this again, is under "Alternatives considered".)*
2. **May a game start threads of its own?** One in the part that `sausage dev` reloads can crash it, because the code under the thread goes away. *(Recommended: no, not in `game/` and `sim/`. In `app/` it may, at its own risk.)*
3. **SHA-256 with the processor's own instruction in C (slice 6)?** Mods then load about three times as fast, for about 50 lines of C that differ by processor. It is the same for packs that come later. *(Recommended: yes, last, as a slice of its own.)*

## Context

### Two readers

[ADR 0089](0089-content-packs-vfs-and-streaming.md) wanted to "mirror only the tiny raw LZ4 block decoder and CRC32C" in C. What was built is more. `packages/sdl3/csrc/patty.c` has 931 lines and does all that `Pack.decode` in `packages/assets/src/patty.blood` does, down to the JSON that a pack says of itself, the rules for names and an inflate for tables. `Loader.open_for` lets it open and check each pack a second time, just after Blood did. Each change of the format is made twice.

Two parsers of one format are a known way to be fooled. Android had one that checked the signatures in a ZIP and another that installed from it. They took a doubled name differently, and [signed apps could be changed without breaking the signature](https://saurik.com/masterkey1.html).

**It has happened to us, while this was written.** Ground out of scene files ([ADR 0096](0096-navmesh-from-3d-scenes.md)) brought a new kind of asset, `Nav`. The reader in Blood learned it, and the one in C did not: it refused each pack with such a file as `pack.bad_entry`. So every game that ships with ground would have stopped at its start. All tests passed, as none gave such a pack to both readers. A reviewer of this ADR found it. It is mended: C knows the kind in three places more, and a test now gives both readers a file of every kind.

In all else they agree. A fuzzer that knows the format ran 2.3 million packs through today's reader in C, with the sanitizers for addresses and undefined behavior, and nothing was reported. It left 386 packs that reach nearly every line of the functions that check a table. Both readers of today say the same of all of them, as a pack of the game and as a mod. The reader in C from before the mending says something else of 43, so such a list would have found the fault.

What goes with the second reader is that it checks the first. Slice 2 keeps that, as a list of broken and whole packs with the verdict that both give today.

### A disk that hangs

`sausage_sdl_loader_close` in `packages/sdl3/csrc/loader.c` waits for its threads without a limit. When a read does not come back, the game never ends. We tried it on a small file system of our own that stops answering, as a network drive does when the other machine is gone. After 12 seconds today's loader still waited. The saves have an answer to this: `packages/sdl3/csrc/storage.c` gives up after 5 seconds and leaves the thread alone.

`content.bring`, which copies optional packs on a thread in Blood ([ADR 0089](0089-content-packs-vfs-and-streaming.md), slice 4), has the same fault. `sausage guide delivery` ends it with `delivery.stop(); bringing.join_ok()`, and `stop` is only looked at between two reads. On the same drive the join came back when we took the drive away by force, and not before.

### What others do

- **Chromium** [took its PNG reader in C out](https://chromium.googlesource.com/chromium/src/+/32b26f051b8dc7c2ff94f0e207b718761eece3e6) for one in a safe language. First both were there, behind a switch, and were compared. So here too the old one goes only after a comparison that stays.
- **What people report of loading in engines** is mostly about locks, and packs that come and go: [hangs in Godot](https://github.com/godotengine/godot/issues/78734), [a lock that the game waits for in Unity](https://discussions.unity.com/t/loading-lockpersistentmanager-issue/1569826), [crashes when packs change on different threads in Unreal](https://forums.unrealengine.com/t/crashes-when-mounting-and-unmounting-iostore-containers-in-different-threads/2527014). Ours changes packs by generations. So `loader.c` keeps its design, and only what a request carries changes.
- We found little on how other engines check packs on their threads.

## Decision

Where all of this is: `packages/assets`, `packages/content` and `packages/cli` in Ring 1, `packages/sdl3` in Ring 2. Module tier: Core, and `packages/content` Optional. Reload tier: none, as the readers, the loader and the thread that brings packs belong to the program and not to the game's library.

**A strict pack,** in all that follows, is one that did not come with the program: a mod, or an optional pack that came later. Each of its pieces is compared with its SHA-256 before it is unpacked. That is so today, and stays so.

### 1. Closing gives up on a disk that hangs

**The loader.** `Loader.close` waits until its threads have ended. After 2 seconds it gives up, as soon as every thread that is left is in a read. Nothing is lost with a read, so 2 seconds are enough, where the saves take 5. A thread that decodes a sound is in code of the mixer, so that one is always waited for. `close` gives back `false` then, as `SaveDisk.close` does, and the diagnostic is `assets.slow_disk`.

What the thread uses stays until the program ends: the loader, its open packs and what was asked for. A list keeps hold of them, so that a search for lost memory does not report them. A read that comes back late ends its thread, which touches nothing else.

**The thread of `content.bring`.** Today it is a task, and the `scope` around a task always waits for it. Blood 0.0.23 also has threads that a program can leave alone. So a new `LocalDelivery.start` runs `bring` on one of those, and `LocalDelivery.close` does as the loader's: after 2 seconds it leaves the thread alone and gives back `false`. A game needs no `scope` for it any more, and `app/` provides `std.sys.Threads.Live` in place of `std.tasks.PoolTasks`.

Both were tried on the drive that is gone. Closing gave up after 2 seconds and the program ended, where today it never does. All else was closed as always, and a program that stopped with a fault still gave its message and exit code 1. The loader was also tried with one thread in a read and one that decodes for 5 seconds, and with a read that comes back after `SDL_Quit`, each with the sanitizers for addresses, undefined behavior and threads. This takes about 45 lines in the loader of today and 30 in `packages/content`, so it can ship alone.

### 2. C gets the pieces of an asset, and never sees a table

**The one table that counts is the one that Blood checked, in memory.** When the loader opens a pack, in `Loader.open_for` and `Loader.publish`, it copies the entries and pieces of that table from the `assets.Session`. Nobody reads the table from the disk a second time, so it does not matter when it changes there later. C compares the first 64 bytes of the file with those that Blood saw, and refuses another pack under the same name (`pack.changed`, as today). If only pieces changed, they fail against their checksums. So a change can make an asset fail. It gives other bytes only when somebody forges both checksums in a pack that came with the program, and who can do that can change the program too. A strict pack has SHA-256.

To read the table again and compare its SHA-256, as C does now for strict packs, would give nothing more. To hand C the file that Blood has open would need both to agree on when it closes.

**Who has what, and until when**

| What | Who has it | Until |
| --- | --- | --- |
| Entries and pieces of each pack | The loader in Blood, in its own copy | A generation without the pack is published, or the loader closes |
| The open file of a pack | The loader in C, opened by itself | No generation lists it and the last request from it is done |
| What Blood passes in a call | Blood | The call returns. C keeps only copies |
| The pieces of one request | C, in one block of memory with the request | The request is taken, cancelled, dropped or refused. So one that was made before a pack was replaced has all that it needs |
| What was read | C | `poll` copies it out. When a read fails, nothing of it is handed out |
| All that a thread uses which was left alone | That thread | The program ends (slice 1) |

**What Blood passes**

- For a pack: its number, its path, where it starts in the file, its first 64 bytes, and `strict`. That is 1 when `Mount.origin` is not `.Game`, and 0 when it is; anything else is refused. `Mount.digest` has no other use than to say this, so it goes. Where the table starts, and so where the pieces end, C reads from the 64 bytes, as the file must have the same.
- For a request: the number of the pack, the size, the wyhash and the SHA-256 of the asset, and its pieces: the records of 56 bytes, as they are in the table. Each array comes with its own length.
- The new `pieces_of(mount, entry)` gives all of that from one entry. It gives nothing for a pack that it does not know, an entry that is not there or a tombstone, and the request fails. (`Library.pack_at` gives the first pack today when it does not know the number.) The size and the wyhash also have to be those that the generation has for the name. So another file's entry is refused, however well it fits with itself.
- A loader belongs to the session that it was opened for, as two sessions count their packs from the same number. `publish` and `follow` refuse another one (`assets.wrong_session`) before they touch it. A loader without a session takes only files of a folder, and says `assets.no_session` of packs. When the session is closed first, the loader reads on, and a pack that fails then has no file below it. Today that would end the game.

**What comes back**

- `enqueue` gives 0 when there is no memory for the request, as today, and when the request cannot be right. `assets.AssetStore`, which asks for all games, takes 0 as a file that did not come, so nobody waits for it. Every other number comes back once through `poll`, or is cancelled.
- An answer that failed says whether the pack was at fault: a read failed, or a checksum is wrong. Only then does the loader give up a strict pack, and look for the file below. Today a lack of memory counts against the pack too, and the game plays on without it.
- Opening a pack is the same. When memory is short, `Loader.open_for` and `publish` fail, and all stays as it was.
- Each thread has a buffer to unpack with from the start. So once there is room for the result, reading asks for no memory.

**What C checks itself,** before it reads a byte, as if Blood had it wrong:

- The first bytes are 64, the SHA-256 is 32 bytes, and the pieces are a multiple of 56 with exactly as many as the size needs, at most 4,000,000 as in Blood. An asset of 0 bytes has none.
- Each piece lies between byte 64 of the pack and its table, also when the pack starts in the middle of a file (`--single-file`).
- A piece is plain or LZ4, its reserved bytes are 0, and it has 1 to 65,809 bytes stored. A plain one is as large as it unpacks to. Every piece unpacks to 65,536 bytes, and the last one to what is left.
- The room for the result is exactly the size of the asset.
- Then, as today: the CRC32C of each piece, in a strict pack its SHA-256 before it is unpacked, and at the end the wyhash of the whole, in a strict pack also its SHA-256.
- The look at the first bytes of a picture in a plain piece comes before its checksum. It only decides how much memory is kept free.

**What goes from `patty.c`:** names, JSON, inflate, entries, and the rules for shared pieces and gaps. What stays: opening and reading on three systems, as it is (only plain files, each read says where, and on Windows nobody may write to an open pack), CRC32C, SHA-256, wyhash and the LZ4 block. In the trial 371 lines are left of 931, and `loader.c` grows from 479 to 543 with slice 1 in it.

We attacked this trial with half a million requests, and the form before it with 2.1 million: each length, count and size wrong by itself, pieces of other assets, unknown packs, a pack in the middle of a file, and memory that runs out on any thread. Each was read or refused as it should be, no lack of memory was blamed on a pack, and the sanitizers for addresses, undefined behavior and threads reported nothing.

### 3. The reader in Blood allocates once

`Pack.read` puts each piece in a buffer of its own and then appends it to the result, which grows as it goes. Instead:

1. It asks for the whole result at once. Its size is from the checked table, which `PackLimits` bounds for mods.
2. It reads plain pieces that lie one after the other in one go, up to 64 of them (4 MB), straight into the result, from `start` of the pack on. A read may give less than was asked for, and then it reads on. The end of the file before that is an I/O error, as today.
3. It checks each piece where it lies: CRC32C, and in a strict pack SHA-256. Then the whole, as today.
4. LZ4 pieces are read as today.

This is for whoever reads without the loader: `Assets.read`, the check of each mod when a game starts, and `sausage pack`.

In the trial, on one thread and in turns with today's, plain packs were read 1.5 and 1.8 times as fast, and strict ones 1.2 times, with less than a quarter of the memory allocated. LZ4 gained nothing, so it is not part of the slice.

### 4. `caps: []` for what `sausage dev` reloads

Every `sim/` has this line already. `game/` gets it in the template, in the games here and in the fixtures. `sausage check` refuses a game when a package of its own that goes into the reloadable library has no such line, and says what to write. It finds them as `sausage build` finds what ships: from the packages that `[targets]` names, along their dependencies. Games made before have to add the line once.

Tried with 0.0.23 on copies of five games here, one of them with an editor: all pass `sausage check` with the line. With it the compiler refuses `std.tasks.PoolTasks` and `std.sys.Threads`. Without it, it takes the first in a test, and the second in an exported function.

The line does not do it alone. A function may still *need* a service that its caller has to provide. That ends at the package that `packages/cli/src/glue.blood` generates: it provides `guest` and what the engine's own modules need, and nothing that starts a thread. The line allows a channel, so all it says is that such a package can start no thread.

`AGENTS.md` and `sausage guide rings` get one sentence on it.

### 5. SHA-256 with the processor's instruction

For question 3. Our C computes SHA-256 in plain code. So a strict pack loads with 248 MB/s, where the same one as the game's own has about 1800. `poll` hands out up to 4 MB in a frame, which is 250 MB/s at 60 frames a second. On this fast processor strict packs just keep up with that, and on a slower one they do not.

With the instruction it is 3.2 times as fast for the pack of the dev proof (3.0–3.4), and 2.7 times for one in LZ4 (2.3–2.8). It takes about 45 lines for x86-64, chosen when the program starts, and about 25 for ARM, for Macs with Apple's processor. Those for ARM compile for macOS, and we never ran them. A processor without the instruction keeps the plain code and gains nothing. We measured this with slice 3 in place, but it does not need it.

## Rollout

Each slice can ship without those after it, and be taken back alone. Slice 3 can only until the format changes the next time, as the old reader in C would not know the change. "Windows too" means that the row is recorded there with `bun tools/compat.ts run`; all of the loader's checks passed there with the C of today.

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1. Closing with a disk that hangs | `packages/sdl3`: `csrc/loader.c`, `loader.h`, `src/loader.blood`, `ffi.blood`, `session.blood` (what to do about `assets.slow_disk`), `tests/loader.c`. `packages/content/src`: `local.blood`, `thread_tests.blood`. `packages/cli/src/guide_delivery.blood`, `examples/dev_proof/src/delivery.blood` | — | With a read that never returns, `close` gives `false` after 2 to 3 seconds and the program ends with code 0. The same with one thread in a read while the other decodes for 5 seconds: `close` waits for the second and only for it. A read that comes back late does no harm. `bring` with a source that never answers: `close` gives `false`, all else is closed, and the program ends with code 0, or with 1 and its message after a fault. A delivery that was never started closes at once. On Linux both also on a file system that stops answering. `loader-generations` passes with each sanitizer, and without on Windows too | built |
| 2. Broken packs with their verdicts ([as built](#slice-2)) | `packages/assets/vectors`, `patty_hostile_tests.blood`, `packages/sdl3/tests/patty.c`, `patty.ts` | — | The 386 packs and four for what they miss (`pack.table_damaged`, an escaped control character, two names of which one begins the other, a whole table in Deflate with codes of its own), as changes to a few whole packs, below 100 kB. A whole one has a file of every kind, and a test fails when `KINDS` has one that is in none. Both readers of today give each its code, or the hashes of its assets, as a pack of the game and as a strict one | built |
| 3. Pieces ([as built](#slice-3)) | `packages/assets/src`: `patty.blood`, `library.blood`, `vfs.blood`, `shipped.blood`. `packages/sdl3`: `csrc/patty.c` (its CRC32C with `target("sse4.2,crc32")`, as newer Clangs refuse it without), `loader.c` and their headers, `src/loader.blood`, `ffi.blood`, `package.blood`. Both `tests/`, `compat/checks.toml` | 2 | C reads no table, name or JSON. The tests below pass, and so do `patty-loader`, `loader-generations`, `patty-loader-parity`, `dev-proof-packs`, `dev-proof-mods` and the loading in `examples/render_proof`, on Windows too. No more than 10% slower than before, measured in turns | built |
| 4. Allocate once ([as built](#slice-4)) | `packages/assets/src`: `patty_read.blood`, `patty_tests.blood` | 2 | `@budget`: 1 allocation for an asset in plain pieces. The packs of slice 2 pass, and so do a start other than 0, a file that is cut off and a strict pack's piece with a wrong SHA-256 | built |
| 5. `caps: []` | The template, `games/*/game`, `examples/*/game`, `examples/sandbox_scene/editor`, `examples/dev_proof/fixture/game`, `packages/cli` (`sausage check`, `guide.blood`), `AGENTS.md` | question 2 | A new game passes `sausage check`. One is refused with a diagnostic that says why when `game/` lacks the line, when a package that only `game/` names lacks it, and when a test has `PoolTasks` | built |
| 6. SHA-256 by instruction ([as built](#slice-6)) | `packages/sdl3/csrc/patty.c`, `tests/patty.c` | question 3 | Both ways agree on the known vectors and on random lengths, on ARM too. Where the processor has the instruction, a strict pack loads at least twice as fast, measured in turns | built |

**New tests of slice 3.** The rules of C are tested in C, and what Blood can get wrong in `loader_tests.blood`.

- **In C:** each length, count and size wrong by itself; an asset of 0 bytes; a start other than 0; first bytes that name another place for the table than the file; no memory, at each allocation and on each thread, which no answer may blame on the pack; a piece with the right CRC32C and a wrong SHA-256, which only a strict pack refuses; `strict` that is neither 0 nor 1; pieces that are overwritten as soon as the call is back.
- **In Blood:** an unknown pack, a tombstone, an entry past the end; the pieces and the entry of another asset of the same size, which must both fail; a request that gets 0, and leaves nothing behind; two sessions with the same numbers for their packs, of which `follow` changes neither when it gets the wrong one; a session that was closed first, and then a mod that fails; a `publish` that fails. A pack that came later, whose table names a wrong SHA-256 for a piece that is right in all else: the loader refuses the piece, and the game goes on without that pack. (The test builds its game from such a pack and writes the note `.seen` itself, or the pack is refused before the loader has it.) The same for a mod, while the game's own pack with this fault is read. A lack of memory while a pack is opened and while it is read, after which the pack is still there. And changes on the disk: the table after the check, the pack between `stage` and `publish` and after `enqueue`, a piece after the look at a picture's first bytes. Windows lets nobody write to an open pack, so there the test says what it leaves out.

**On acceptance** ADR 0089 changes in three places. In "The reader in C", the second point (the same checks in the same order as `Pack.decode`) and the inflate go. In "Generations and what a game asks", point 2 (C reads the chunks from a table that it has checked itself) becomes what is here. In slice 4, the worker is a thread and no longer a task. With slice 3, `patty-loader-parity` says that both read the same bytes, and no longer that they give a pack the same verdict.

## Alternatives considered

- **Leave both readers, with slices 1 and 2 only.** They agree wherever we looked. But the format still changes with the slices of ADR 0089, each time twice, and C parses what strangers send.
- **Threads in Blood 0.0.23 in place of `loader.c`.** This was the first form of this ADR. The table has the speed against the C of today, measured in turns, as medians with the middle half of the runs. All files were in memory, with 2 threads. The buffer for each thread came later, and changes nothing.

  | | Dev proof's pack | Plain | LZ4 |
  | --- | --- | --- | --- |
  | C of today, MB/s | 1778 | 2879 | 3039 |
  | C with the pieces (slice 3) | 1.00 (0.83–1.20) | 0.95 (0.90–1.01) | 1.01 (0.89–1.08) |
  | Threads in Blood, the reader of today | 0.84 | 0.82 | 0.92 |
  | Threads in Blood, allocating once | 1.53 (1.17–1.97) | 1.24 (1.01–1.41) | 0.82 (0.74–1.01) |
  | C of today, with an allocator that keeps its memory | 1.57 (1.36–2.10) | 1.54 (1.43–2.03) | 1.69 (1.57–1.97) |

  So what is fast is memory that is kept, in either language, and not Blood. A player would not see it: a game that runs takes at most 250 MB/s. Against the threads speak that memory grows by about 1.2 bytes for each small asset ([an open fault](https://github.com/anomalyco/blood/issues/2670)), [another fault on Windows](https://github.com/anomalyco/blood/issues/2687) with blocks of the size of our pieces, which we did not try, and that we ran them on Linux only. For them speaks that nothing trapped in 500,000 broken packs. They could also be left alone when a disk hangs, as in slice 1.

  **What would open this again:** those two faults are mended, and there is a second reason for Blood on a thread that lives as long as the program, or the C on the loader's threads becomes a burden again. Then measure in turns, against C with an allocator that keeps its memory, on Windows and a Steam Deck too.
- **Our other threads in Blood.** `content.bring` is. The callbacks of the sound device and of the microphone (`packages/voice_native/csrc/mic_sdl3.c`) may not wait. "audio-vorbis" shares a ring with the mixer, "sausage pipelines" only calls the graphics driver, and Jolt has its own. "sausage saves" could be Blood, but it works, and is mostly calls to the system.
- **C keeps its buffers and uses them again.** About 45 lines. With up to 48 MB kept, loading is 1.12, 1.27 and 1.32 times as fast for the three packs; with 16 MB it gains nothing. Only a loading screen would gain, and the memory is gone for the whole game. So no.
- **Hand C the checked table once for each pack,** and only a range with each request. As fast, with 396 lines. But C then has a table again whose numbers point to each other, and keeps it for as long as a request needs it. For an asset of 33 MB it would save a copy of 30 kB.

## Limits & risks

- **Pre-mortem:** *A mod loads the wrong bytes, because Blood gave the pieces of another asset.* The request carries the hash of the whole from the same entry, so what comes out is right or refused. `loader-generations` replaces packs 300 times under two threads, but all files of one generation are alike there, so it would not see this. That is why slice 3 tests two assets of the same size.
- **After slice 3 no second reader finds a fault in Blood's check of a table.** The vectors stay, but they are of today. Who changes the format has to add new ones.
- **A game that closes with a hanging disk** takes up to 2 seconds for the loader, 2 for `bring` and 5 for the saves. When a drive has taken a read and never answers it, Linux keeps the process in the list until the drive answers or is taken away. No program can change that from inside, but the window is closed by then. `Session.close` closes the same files in Blood, and that can wait too: on our file system it did, until that said that it has nothing to write back. We did not try this with a window, on a real network drive, on Windows, macOS or a Steam Deck.
- **The game still waits in three places:** for the file below when a strict pack cannot be read any more, once for a pack; in `Loader.follow`, between two frames, when packs change; and at the end.
- **A large game** (100,000 assets) starts about 45 ms sooner, as C does not check the table again. Blood's check takes 80 to 90 ms, as today. The frame in which a later pack comes gets shorter for the same reason, which we did not measure. The loader's copy of the table, about 14 MB there, moves from C to Blood.
- **All numbers are from one machine,** a Ryzen 9 7950X with Linux and other work beside it, and from programs outside of this repository. That is why they are ratios measured in turns. Half of the bytes in the three packs are one asset of 33 MB, so a game of small files gains less. Not measured: Windows, macOS, a Steam Deck, a slow disk, and a game that plays at the same time. The C of the trial compiles for Windows and for ARM, and never ran there.

## As built

### Slice 1

`Loader.close` and `LocalDelivery.close` give `false` after 2 seconds when a disk does not answer, and the program ends. What is not as in the plan, and why:

- **A thread that closes a pack counts as one in a read.** The last one to read from a pack that is gone closes it, and that can hang as well. In the trial `close` would then have waited for ever.
- **`delivery.start()` can fail,** with `content.no_thread`. The game then still has the `worker` and its `step`. A second `start` does nothing. `bring` is still there, for a program that would rather have a task.
- **The layers of `std.sys.Fs` and `std.sys.Clock` around `start` may have no state,** as a thread can outlive whoever provides them. Blood refuses others when it compiles, so nothing that a thread uses can go away under it. `ContentChaos` has a state, so it goes with the `worker` only.
- **The thread of `bring` is left alone wherever it is** after 2 seconds, not only in a read: all that it uses is its own. When the disk answers later, it takes its half copy away, gives its lock back and ends.
- **The player's console is told,** by one line that `play` in `app/` of a new game prints when `loader.close()` gives `false`, like the one about a save. A game made before has `defer loader.close()`, which drops the answer. `sdl3.last_error()` has it either way, with what to do.

**Checked,** on Linux only:

- `loader-generations`, plain and with each of the three sanitizers. Reads and closes that hang are played there, on every system in the same way: one thread in a read while the other decodes for 5 seconds, reads that come back after `SDL_Quit`, a close that hangs, a disk that is slow for half a second, and a read that never comes back before the program ends. Without the look at `quit` after a read, a sound is decoded after the end, and the test says so. Without the first point above, it hangs.
- `content-thread`: a read of `bring` that hangs and comes back late, a delivery that was never started, and no thread to be had.
- `dev-proof-packs`: the program of a game whose store does not answer ends with exit code 0, and with 1 and its message after a fault.
- By hand, on the file system of the trials that stops answering, which is not in this repository: the loader, and a release build with `bring`, each on a drive that takes no request any more and on one that takes them and never answers. All gave up after 2.0 seconds, with exit code 0, or 1 and the message after a fault. On the second kind Linux kept the process until the drive was taken away, as said under Limits.

Not run on Windows or macOS. `loader.c` and its test compile for both, the test for Windows only with `-mcrc32` where Clang is new (see slice 3).

### Slice 2

`packages/assets/vectors/patty_broken_v2.txt` (~~`patty_broken_v1.txt`~~) has 10 whole packs and ~~386~~ 370 broken ones, each with its verdict and a few words on what is wrong. `patty_hostile_tests.blood` and `packages/sdl3/tests/patty.c` read it. A test that fails names each pack whose verdict is another. Blood's part takes about 0.04 s, in memory.

- **`broken.ts` makes the file,** the same bytes each time. It writes the whole packs itself, with a layout, an LZ4 and a Deflate of its own, so that a fault in the engine's writer does not hide the same one in its reader. The changes are in `broken.txt`, by the names of fields (`entry3.wire_kind=0e`). When the layout moves, they move along. `patty.ts` refuses a file that is not what the script makes.
- **Since version 2 of the format (2026-12-28)** they are those packs with the new hash, which also puts the entries of a table in another order. A script moved each change to where its entry is now. 368 of the 389 kept their verdict. 19 that nothing else is made from were dropped, one of them a double, and two got another verdict. Each kind of fault is still there.
- **They were the packs of the trial, byte for byte:** each has the SHA-1 that it had there, and both readers of today give each the verdict from there. None differed. Three of the 386 are whole packs without a change, so 383 are left. The reader in C from before the mending of `Nav` fails with this set.
- **Where the four that were missing went:** the damaged checksum is a broken pack. The escaped control character, the two names (they stand in a list of the pack's JSON) and the table in Deflate with codes of its own are whole packs that have to be read. Two broken ones came with them: the two names the wrong way round, and a tab in the long form.
- **Some changes are made to another broken pack,** and not to a whole one, and bytes can be a copy from the pack that is changed. Without both the file would be about 117 kB.
- **The test for the kinds asks for every ending** in `Kind.endings`, as the reader in C has a list of those too. A new one gets a pack of its own at the end of `WHOLES`, since the changes count the entries of the others.
- **What the set does not reach** in the C that checks a table: the end of `take_symbol`, for a code of Deflate that stands for nothing, and the answers to a lack of memory or a read that fails.
- **After a change of the format** the packs of noise in a packed table stay noise, and the script cannot make better ones. That takes the fuzzer again, which is not in the repository.

### Slice 3

As planned. `patty.c` has 408 lines instead of 931, and `loader.c` 574 instead of 517. No constant of a version changes: what is new lies between the C and the Blood of `packages/sdl3`, and the format of a pack stays. For a game, `Loader.open` takes only the files of a folder now; `open_for` takes packs, as in every app of ours. What is not in the plan, or was not known:

- **SDL starts a thread with nothing when memory is short.** `SDL_CreateThread` does not look whether there was room for the pointer that it passes on, so the loader's thread began with `NULL` and the program ended. The test that lets each allocation fail once found it. The loader sets the properties of its threads itself now, and looks at each.
- **What the system calls a lack of memory is no fault of a pack either:** `ENOMEM`, and three errors of Windows, when a pack is opened or read.
- **A picture that is too large is refused after its checksums,** and no longer by the look at its first bytes. Those can be anything in a plain piece, and a pack that had changed would have got the blame of whoever painted the picture. When the look and the picture do not agree, the pack is at fault.
- **`enqueue` also gives 0** for a way to decode that it does not know, and for a file of its own that comes with pieces.
- **Two functions of the plan have other names or places:** `pieces_of` belongs to the loader's shelf, and to the `PackTable` that `assets.Library.table_of` copies for it. A request without pieces, or with those of another name, still gets a number, and its answer says that the file is not where the list has it.
- **A loader whose session is closed** still tells which optional pack a file was in (`pack_id`), from its own copy of the list. The first answer from a mod that fails then has no file below it. After that the loader asks for the one below by itself.
- **`follow` with the wrong session** writes `assets.wrong_session` to the `pack_problems` of the session that it was given, or nobody would hear of it. All else there stays.
- **One more hook for tests,** `sausage_sdl_loader_starve`, beside the one that holds the threads. Blood cannot put a layer over a service in C without writing out all of its functions. It counts for the calling thread only.
- **A mod with a wrong SHA-256 never gets to the loader,** as every file of a mod is read when the game starts. So the test puts that table into the loader's copy. The pack that came later is built with the fault and has its `.seen`, as planned.
- **`broken.ts --check` is a check of its own** (`patty-broken-packs`), as `patty.ts` has nothing to do with that file any more.

**Checked,** on Linux:

- `patty-loader` and `loader-generations`, plain and with each of the three sanitizers; `patty-loader-parity`; the new `loader-packs`; all tests of `packages/assets`, `packages/sdl3` and `examples/render_proof`; `dev-proof-packs` and `dev-proof-mods`. The tests of the closing from slice 1 are as they were.
- We took away 35 checks in C and 8 in the Blood loader, one at a time. The tests see all but three in C, and there a later check gives the same answer.
- The program that attacked the trial, against this version, with the sanitizers: 1.29 million requests, of packs in the middle of a file, both strict and not. Each was read or refused as it should be, no lack of memory was blamed on a pack, and no sanitizer had anything to say.
- **Speed,** in turns with the C of before, 10 runs of each, 2 threads, files in memory, with other work beside it: 0.98 (0.97–1.01) for the pack of the dev proof and 0.99 (0.96–1.02) for LZ4. A run before the last small changes gave 1.02 and 0.97. One small file takes 12.2 µs instead of 11.4, which is within the noise (0.95–1.16). Strict packs, 5 runs of each: 309 and 307 MB/s, and 622 and 617 with LZ4.

Not run on Windows or macOS. The C and its tests compile for both, and for Linux on ARM, with Clang 21 and without `-mcrc32`. Windows leaves out the tests that write to an open pack; `tests/patty.c` opens it there in another way to do so.

### Slice 4

In `patty_read.blood`, where `Pack.try_read` reads an asset whose pieces are all plain as planned: one allocation, runs of up to 64 pieces, each piece checked where it lies, then the whole. Nothing leaves it before all of that is right. What is not as in the plan, or was not said there:

- **An asset with an LZ4 piece is read as before, its plain pieces too.** Nearly all assets of an LZ4 pack have both (4208 of 4288 in the one we measured), and the trial, which read their plain pieces together, gained nothing.
- **The size that is asked for at once is never more than the pack is long.** The check of the table already sees to that for plain pieces: each is as long in the file as in the asset, and no two have the same bytes. An LZ4 piece of one byte can say that it holds 64 KiB. With the size from the table, a pack without `PackLimits` of 1.1 MB could then ask for 1.3 GB, so assets with such pieces get memory only as they are unpacked. A test has that pack. A mod has 64 MiB for one asset at most, as before.
- **When a piece is wrong and the file is also cut off within the same 4 MB,** the answer can now be the I/O error and not the damage, as the whole run is read before its first piece is checked. Both refuse the asset.
- **A read that gives more than it was asked for** is an I/O error as well, as in `read_exact_at` of Blood.

**Checked,** on Linux only. The new tests are in `patty_tests.blood`: the budget for one piece, for 66 and for pieces that lie the other way round in the file; a pack in the middle of a file; one cut off in four places after it was opened; one wrong bit, and one wrong SHA-256, in five of 66 pieces; a disk that gives 4099 bytes at a time, or nothing, or too much. The reader of before fails the one with the budget. We broke the new one in six ways, and each time a test failed. The packs of slice 2 keep their verdicts.

**Measured** with the packs of the trial, on one thread, before and after in turns, with all files in memory. Other work ran beside it, on about 25 of the 32 threads of the processor:

| | Before, ms | After, ms | As fast, median (middle half; all turns) | Allocated |
| --- | --- | --- | --- | --- |
| Plain, 69 MB, 100 turns | 47.4 | 28.2 | 1.66 (1.55–1.75; 1.27–2.22) | 309 MB before, 69 after |
| The same, strict, 80 turns | 120.6 | 96.7 | 1.23 (1.16–1.28; 1.04–1.40) | the same |
| LZ4, 558 MB, 24 turns | 426 | 470 | 0.95 (0.87–1.05; 0.76–1.23) | 1336 MB both times |

For LZ4 both run the same code, so that row shows the noise, and no loss. The other two are outside of it.

### Slice 5

As planned, in `packages/cli/src/reload.blood`. The diagnostic is `check.reload_caps`. What is not in the plan, or was not known:

- **"What `[targets]` names" is the list from which the glue is made** (`reloaded_targets`): the packages of `game`, `state`, `show`, `request`, `seat` and `editor`. So `sausage check` and `sausage dev` cannot differ. `ship` is not in it, and neither is `schema`, whose function runs in a program of its own. Where a package lies does not count: one in `dev/` that is reloaded needs the line, and a tool of `[dev.commands]` does not.
- **One diagnostic names every package without the line,** so a game is mended in one go. The consumer fixture passed after declaring empty capabilities in its three reloadable packages that lacked the declaration.
- **A list that is not empty is refused too,** such as `caps: [.Fs]`. The fix then says to write `caps: []` in its place.
- **Blood itself does not tell a missing line from an empty list:** `blood pkg info` gives `[]` for both. So who depends on whom comes from Blood, and the line from the file.
- **Tests can be given more than the package,** with `test_caps: [.Fs]`. The diagnostic says so, as tests that read files are what the line is most likely to stop. `test_caps: [.Scheduler]` lets a test start threads, which does no harm: tests are not in the library, and the compiler still refuses it to the package's own code.
- **A name under `[targets]` that is no package** now fails `sausage check` (`build.bad_package`). Before, only `sausage dev` found it. A project that names no game and has none is left alone.
- **C is refused as well,** which was not in the plan: a package with `caps: []` and an `ffi` of its own may call C, and C can start a thread. `sausage check` gives `check.reload_ffi` for an `ffi`, or an `allow_ffi` in `deps`, in any of these packages. The rule of the rings asked for that already, but nothing checked it.
- `sausage dev` itself refuses nothing, as decided: only `sausage check` does.

### Slice 6

As planned, in `patty.c`. What is not in the plan, or was not known:

- **It is chosen with each pack that is opened,** and not when the program starts, as for CRC32C. The answer lies in the pack and never changes, so threads share nothing that one of them could be writing. The trial had one answer for the whole program, which the first thread to need it wrote.
- **The processor is asked for SSSE3 and SSE4.1 too,** as the code uses both. The trial left out SSSE3. There is nothing to ask the system: the code uses the registers of SSE only, which every system for x86-64 keeps for each thread.
- **Clang 18 and older for Windows need three more headers by name,** or they do not know the instructions, as `immintrin.h` leaves them out there.
- **The four groups of words have a variable each,** and no array. With Clang 18, that alone brings the code from about 1600 to 2500 MB/s, where the plain code has 450.
- **On ARM the compiler says whether the instruction is there,** as for CRC32C. For Macs with Apple's processor Clang always says so. For Linux on ARM it does so only with `-mcpu` or `-march`, which Blood's build does not have from us, so there the plain code stays.

**Tested** in `tests/patty.c`, both ways in one program: the vectors, and a million times "a" from FIPS 180-4; every length up to 320 bytes and 3679 others up to 200,000, whole and in parts, from any address; all that is asked of a strict pack, with the instruction and without; and eight threads that read from one strict pack while each opens it for itself. On Linux the test also compares the choice with `/proc/cpuinfo`, as to miss the instruction would break nothing and only be slow. We broke the code in ten ways, and the tests see each.

**Checked,** on Linux with x86-64 only:

- `patty-loader` and `loader-generations`, plain and with each of the three sanitizers, all tests of `packages/sdl3`, and `dev-proof-mods`.
- The same test on a processor that says it has no SHA, no SSSE3, no SSE4.1, or does not know the question. We caught the instruction that asks, and changed its answer. The plain code was chosen each time.
- **The code for ARM never ran on an ARM processor.** There is none here, and no emulator. It passes the same test on x86-64 with its intrinsics written out in plain C, after Arm's description of them. That tests our use of them, and not what a compiler makes of it.
- Only compiled: the C and its test for macOS (both processors), for Windows and for Linux on ARM, with Clang 21; and `patty.c` with Clang 14, 15 and 18 as they compile for Windows, with stand-ins for the headers of the system.

**Measured** with the program and the packs of the trial, 2 threads, files in memory, before and after in turns, with little other work beside it:

| | Before, MB/s | After, MB/s | As fast, median (middle half; all turns) |
| --- | --- | --- | --- |
| Plain, 70 MB, strict, 20 turns | 310 | 1182 | 3.84 (3.76–3.88; 3.47–3.98) |
| LZ4, 558 MB, strict, 6 turns | 625 | 2092 | 3.36 (3.22–3.36; 3.20–3.40) |
| Plain, as the game's own, 8 turns | 2664 | 2651 | 1.00 (0.99–1.00; 0.93–1.04) |

The last row has no SHA-256 in it, and shows that nothing else changed.

### Later: a finder of broken packs

`packages/assets/vectors/find.ts` breaks the whole packs of slice 2 in ways that know the format, about 5,500 a second, and `examples/pack_finder` reads them with the reader in Blood. It takes the place of the fuzzer in C, without its look at which code was reached, as Blood offers none. We took five checks away, one at a time, and it found each within a second.
In 1.6 million packs it found no trap, no hang, no wrong bytes and no memory without a reason. It did find refusals that left out `actual`, and one with a control character of the pack in it. `sausage pack inspect` also showed those of a pack's `version`. All are mended, and three packs of the kind are in the broken set.
It does not see a pack that should be refused and is not, when all that is read from it is right.
