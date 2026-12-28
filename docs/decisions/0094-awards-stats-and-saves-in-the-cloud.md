# ADR 0094: Awards and Stats (`packages/awards`), and Saves in the Cloud (`save.CloudSync`)

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user, with the recommendations on the API, the question in every conflict and a profile for each account
- **Built:** yes
- **Not tried:** the real SDK. All of it is proved with the fake Steam library
- **Builds on:** [ADR 0028](0028-save-data-and-storage-paths.md), [ADR 0068](0068-steamworks-shim.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0086](0086-online-play-under-sausage-dev.md)
- **Amends:** ADR 0068, which left out achievements, stats and Steam Cloud. Leaderboards and rich presence stay as they are; DLC and Workshop are slice 5 of [ADR 0089](0089-content-packs-vfs-and-streaming.md).

## Questions for the owner (answered as recommended)

1. **Saves go to the cloud by the API or by Auto-Cloud?** *Recommended: the API, as built. The player then sees the playtime of both saves in the game, and a slot that is being played is never replaced. Auto-Cloud needs no code, but it only knows files. Never use both for the same saves.*
2. **Is the player asked in every conflict?** *Recommended: yes. "The newest wins" loses an evening whenever a clock is wrong or somebody opened an old save.*
3. **One profile for each Steam account?** *Recommended: yes, where a computer may be shared. A game that keeps the profile `default` is told `cloud.other_account` when another account plays, and nothing is sent until it decides.*

## Context: what goes wrong for others

| Trap | Source | Here |
|---|---|---|
| `SetAchievement` changes only Steam's memory. Without `StoreStats` there is no pop-up and nothing on the server | [S] | `Teller` always sends |
| `StoreStats` is limited: "on the order of minutes, rather than seconds" | [S] | Limits in `Teller`; what comes together goes out together |
| Unlocking before the stats are there. `RequestCurrentStats` is deprecated, and SDK 1.65 does not have it: the client loads them before the game starts. A game that Steam did not start may still be early | [S] [R] | A name that Steam does not know yet is asked for again. Nothing is lost meanwhile |
| A name that is misspelt or not published in App Admin only gives `false` | [S] | `awards.unknown`, `awards.none_known` and `awards.not_in_store` name it |
| A stat that breaks a rule of App Admin comes back as `InvalidParam`, and Steam puts its old value back | [S] | `awards.stat_refused` names it, and it is not sent again until it changes |
| An award earned while Steam was not there is lost | – | The ledger is in the save, and is compared at each start |
| Auto-Cloud and the API on the same files | [C] | Section 4 |
| Two computers saved, and one save replaces the other | [C] | Section 4: a three-way comparison, and the player chooses |
| Steam replaces files under a game that was asleep ("dynamic sync"), and the game saves over them | [C] | Such a slot is `NewerInCloud`. The game's next save makes it a conflict, not a loss |
| The quota is used up and the write fails | [C] | `cloud.full`. The save on this computer is fine, and it is tried again |
| An old build writes over the save of a newer one | ADR 0028 | It is neither fetched nor written over: `save.future_version` |

Sources: [S] ISteamUserStats and [C] ISteamRemoteStorage and Steam Cloud at partner.steamgames.com/doc; [R] steamworks-rs at `eca4e34`, as in ADR 0068. How often `StoreStats` may be called is not written anywhere as a number.

## Decision

### 1. The game keeps a ledger in its state

`packages/awards` is Ring 1 and optional. It depends on `core` and `platform`.

```blood
s.awards.unlock("first_win")            // in tick, as often as you like; true the first time
s.awards.set("wins", s.wins.to_f64())   // the whole value, not a difference
```

`awards.Ledger` is plain data. It says what this player has earned, and calls nothing. It belongs in the state and in the save. **The engine never unlocks anything:** only the game's calls change a ledger.

`awards.Catalog` names what there is: each award and stat, its name in the store when that is another, whether a stat is a whole number, and whether it may fall. By default it only rises, so the value of another computer is never lowered. There is no TOML form until somebody wants to edit one.

`Ledger.join` puts two ledgers together, for a player who had to choose between two saves: what either has earned stays earned.

### 2. `Teller` tells the store

`app/` has one `awards.Teller` and calls `teller.step(ledger, dt)` after the ticks of a frame. It needs `awards.Storefront`, a contract that names no store: `steam.Awards`, `NullStorefront` (no store), or `StorefrontProbe` in tests.

- **Idempotent.** What the store has already is not sent again, in this run or the next.
- **Limits.** An award goes out at once, and the next sending is at least 10 s later. Stats alone go out every 2 minutes. `teller.send_soon()` is for the end of a round. After a failure it waits 30 s, then twice as long each time, up to 10 minutes. No answer in 30 s counts as a failure.
- **`teller.finish(ledger)`** at the end of the run sends what is left. Steam also sends by itself, when the game ends, what it was told before.
- **No heap memory** in a step in which nothing new was earned.

### 3. A tick that runs again tells nothing

- **By construction:** `tick` only writes to the ledger. A rewind, a loop or a take changes the ledger as it changes any state, and no store hears of it. `sausage dev` runs no `app/`, so there is no `Teller` in it at all.
- **And once more:** `step` asks `platform.Keeper` how the tick runs, and does nothing unless it is `Live`. That holds for a game that has the `Teller` in its tick.
- **After a rewind** the ledger may have less than was told. Nothing is taken back: stores cannot, and it did happen.

### 4. `save.CloudSync` keeps slots in step

It works over two contracts: `platform.SaveStore`, as before, and `save.Cloud` (`steam.Cloud`, `NullCloud`, `MemoryCloud` in tests). The cloud has the same bytes as the slot, under `<profile>/<slot>.sav`.

`start` comes before the first menu, and `poll` after `SaveManager.poll` in each tick. For each slot, `start` compares three things: the save here, the one in the cloud, and a note of what both were when they were last the same.

| Here | Cloud | What happens |
|---|---|---|
| as noted | changed | fetched; the save it replaces becomes the backup |
| changed | as noted | sent |
| none | a save | fetched |
| a save | none, and no note | sent |
| as noted | gone | `GoneFromCloud`: kept here, and sent when it is saved again |
| changed | changed | `Conflict`: nothing moves |
| damaged or gone, and its backup is as noted, or as in the cloud, or there is none | a save | fetched |
| damaged or gone, and its backup is another save | a save | `Conflict`, and `sides` shows the backup (`from_backup`) |
| damaged | none, or damaged | `Stuck`: the game loads the backup, and what it saves next is sent |
| a save | damaged | sent |
| cannot be read, or of a newer build | anything else | `Stuck`: neither side is written over |
| anything else | cannot be read, or of a newer build | `Stuck`: neither side is written over |

- **In a conflict the game shows both** (`sides` gives both summaries with playtime, date and the game's own `meta`), and then calls `settle(slot, .Here)`, `settle(slot, .Cloud)` or `keep_both(slot)`, which puts the cloud's save in a free slot. Until then the player can play on, and each save stays on this computer.
- **Steam asks first.** When two computers saved with Steam on, its own window comes before the game starts. The game does not ask again: after that choice one of the two sides is as noted. The game asks when a save was made without Steam, or changed while the game ran.
- **Nothing is deleted by guess.** Only `CloudSync.delete` deletes in the cloud. A slot that is merely missing here comes back. When the cloud does not let go of a file, `cloud.not_deleted` says that the save will come back at the next start.
- **While the game runs nothing is fetched by itself,** as the player may be in that slot. It shows as `NewerInCloud` until the game calls `settle(slot, .Cloud)` and loads.
- **"Here" is what `SaveManager.load` would give:** the backup, when the save itself is damaged or gone. Nobody can say whether that backup is older or newer than the cloud's save, so the player is asked. What the game saves after such a load is a conflict too, and not simply newer: the note forgets the slot.
- **"Cannot be read" is not "not there".** `Cloud.read` tells them apart (`CloudRead`), and so does the list of slots on this computer. The slot is looked at again every 30 s.
- **Nothing is settled before it is on the disk.** The copy of `keep_both` is written and read back first. Only then does the note say that the slot is settled, and only then is the save here sent. When a write on this computer fails, the row is what it was before, with `cloud.not_fetched`.
- **Before each sending both sides are read again,** as the store may not have said yet that a file changed.
- **A write that fails** is tried again after 30 s, then twice as long each time, up to 10 minutes. The other slots do not wait for it.
- **The note** is a save of its own, `_cloud/<profile>`, written with the same care. Without it, equal saves are in step and different ones are a conflict. It has the account's number: another account gets `cloud.other_account`. A note that is there and cannot be read is not one that is missing: nobody knows whose the saves are, so nothing moves (`cloud.unreadable_note`) until it can be read, or the player says that they are theirs (`adopt`).
- **Saves of `sausage dev` never go to the cloud** (`cloud.dev_saves`).
- **To use Auto-Cloud instead,** do not call `CloudSync`, and point App Admin at the `Save` folder of ADR 0028, with a root override for each platform.

### 5. In `packages/steam`

- `steam.Awards(session.handle)` and `steam.Cloud(session.handle)`. 19 more functions, 77 in all, through `STEAMUSERSTATS_INTERFACE_VERSION013` and `STEAMREMOTESTORAGE_INTERFACE_VERSION016`. A library without them is `steam.old_library`, as before.
- Answers are counts in a status and not events, so they cannot push lobby events out of the queue.
- Writes to the cloud are asynchronous. Reads are not: they come from Steam's copy on this disk, in `start` or in a change that Steam reports.
- `tools/steam_sdk_check.ts` checks the new declarations, structs, ids and limits.

### 6. Looking at it

`teller.view(ledger)` and `sync.view()` give JSON, and `.text()` of either gives one line for each award, stat or slot, with the reason when something is stuck. Under `sausage dev` the ledger shows in the state like everything else.

## Rejected

- **`Storefront.unlock` in the tick.** Shorter by one object, but every replay would have to be caught, and an award earned without Steam would be gone.
- **Asking the store in the tick whether an award is unlocked.** The answer comes from outside, so a take would play differently on another computer.
- **Adding to a stat.** A difference that is sent twice counts twice. Whole values do not.
- **The newest save wins.** See question 2.
- **A package `cloud` of its own.** It would need what is private in `save`.

## Left out

The pop-up for progress (`IndicateAchievementProgress`), stats that are rates, global stats, icons, clearing awards (Steam's console has `reset_all_stats`), other stores, and mounting `steam` in `sausage dev`.

## Not verified without the real SDK and an account

- Every new declaration. The fake uses the same header as the shim. Run `bun tools/steam_sdk_check.ts` (`steam-sdk` in `compat/checks.toml`).
- When Steam answers `StoreStats` offline, whether `StoreStats` is refused when it comes too often, and with what.
- Whether Steam copies the bytes of `FileWriteAsync`. The shim keeps them until the answer, which is right in both cases.
- Whether Steam reports a game's own writes as changes from outside. If so, they are compared and found equal.
- That Steam's own window and the game do not both ask. This follows from the documentation. `steam-progress` in `compat/checks.toml` says how to look.
- What the four short questions about the cloud cost in each `poll`. They go to the Steam client, not to the network.
- Windows and macOS.
