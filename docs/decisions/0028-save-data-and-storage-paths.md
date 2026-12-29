# ADR 0028: Save Data and OS Storage Paths

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0002](0002-hot-state-and-checkpoint-spine.md), [ADR 0008](0008-build-run-dev.md), [ADR 0014](0014-game-options.md)

## Context

[ADR 0014](0014-game-options.md) intentionally scoped `packages/options` to machine/user preferences (`options.toml`). Player progression—save slots, campaign state, unlocks, statistics, and profiles—has fundamentally different requirements:
1. **Cloud-sync separation:** Mixing resolution/monitor/audio config into the save folder causes cloud sync (e.g., Steam Auto-Cloud) to overwrite a desktop's 4K settings with a handheld's 800p settings.
2. **Crash-proof durability:** Direct in-place writes (`File.write`) corrupt saves into 0-byte or half-written files on power loss or crash.
3. **Fast menus & safe evolution:** Load menus need to list dozens of slots in `< 1 ms` without parsing megabytes of world state, and older game builds must never silently clobber newer cloud-synced saves.
4. **Dev isolation:** Running `sausage dev` or automated tests must never clobber a developer's real player saves.

## Decision

Establish a canonical **4-bucket OS `StorageLayout`** shared across the engine, plus a Ring 1 **`packages/save`** package (`zero allow_ffi`, depends on `core`, `platform`) backed by a Ring 1 **`platform.SaveStore`** service and a Ring 2 atomic-file worker in `packages/sdl3`.

### 1. OS Storage Path Taxonomy (`platform.StorageLayout`)

Resolved once at host startup from `(org, app_id, StorageMode)` — where optional `org` and `id` live under `[project]` in `sausage.toml` (`id` defaults to `name`; `sausage build --release` warns if `org` is unset):

| Bucket | Contents | Cloud-Syncable? | Linux (XDG) | Windows | macOS |
|---|---|---|---|---|---|
| **`Config`** | `options.toml` ([ADR 0014](0014-game-options.md)), machine-local prefs | **No** | `$XDG_CONFIG_HOME/<org>/<id>` | `%LOCALAPPDATA%\<org>\<id>\config` | `~/Library/Application Support/<org>/<id>/config` |
| **`Save`** | Player profiles, save slots, progression | **Yes** | `$XDG_DATA_HOME/<org>/<id>/saves` | `%USERPROFILE%\Saved Games\<org>\<id>` | `~/Library/Application Support/<org>/<id>/saves` |
| **`Cache`** | Disposable shader/thumbnail caches | **No** | `$XDG_CACHE_HOME/<org>/<id>` | `%LOCALAPPDATA%\<org>\<id>\cache` | `~/Library/Caches/<org>/<id>` |
| **`Log`** | Rolling runtime logs, crash bundles ([ADR 0030](0030-dev-perf-hud-and-flight-recorder.md)) | **No** | `$XDG_STATE_HOME/<org>/<id>/logs` | `%LOCALAPPDATA%\<org>\<id>\logs` | `~/Library/Logs/<org>/<id>` |

- **`StorageMode.Ship`:** Real OS paths above (overridable via `--save-dir` / `SAUSAGE_SAVE_DIR` for portable installs). `OptionStore` ([ADR 0014](0014-game-options.md)) points at `Config`, `SaveStore` at `Save`, and the Crash Flight Recorder ([ADR 0030](0030-dev-perf-hud-and-flight-recorder.md)) at `Log`.
- **`StorageMode.Dev` (`sausage dev`):** Redirects all four buckets into `<project>/.sausage/dev/{config,saves,cache,logs}` so dev experiments and schema changes never touch real player files.
- **`StorageMode.Headless` / Tests:** Uses Ring 1 `platform.MemorySaveStore` (zero disk I/O, deterministic, with fault injection: `inject_corrupt_next`, `inject_io_fail`, `simulate_latency_ticks`).

### 2. Platform Service and Ring 2 Atomic Backend

- **Ring 1 (`packages/platform`):** Defines `StoragePaths` and `service SaveStore` (`list_slots`, `read_header`, `read_slot`, `read_backup`, `write_slot_atomic`, `delete_slot`, `poll_status`), plus `MemorySaveStore` and `NullSaveStore`.
- **Ring 2 (`packages/sdl3/csrc/`):** Small C atomic-file + background writer worker using OS folder APIs / `SDL_GetPrefPath` for path discovery and explicit durability:
  1. Write full envelope to `<slot>.sav.tmp.<seq>` and `fsync` (`FlushFileBuffers`).
  2. Rotate existing valid `<slot>.sav` → `<slot>.sav.bak` (preserving last known good).
  3. Atomic `rename` (`ReplaceFileW` / `MoveFileExW`) + `fsync` parent directory.
  4. Clean orphan `.tmp.*` files on startup.
  - Because `SaveStore` is a Ring 1 algebraic service, `SDL_Storage` or console save-container backends can be plugged in later without changing `packages/save` or game code.
- **Hot-reload bridge:** `packages/runner` and `packages/guest` bridge `platform.SaveStore` across the reload seam so saves survive code reloads.

### 3. Framed Container, Fast Header Peek, Recovery, and Migrations

Slots live at `saves/<profile>/<slot>.sav` (default profile `"default"`; Postel-validated ASCII `[a-z0-9_-]`, rejecting path traversal with `core.Diagnostic { code: "save.bad_slot_name", ... }`):

```text
[Magic "SGSAVE01" (8B)]
[ContainerVer: u16] [Flags: u16 (codec: Json|Pack, compressed)] [SchemaVer: u32]
[SummaryLen: u32] [SummaryCrc32: u32]
[PayloadLen: u32] [PayloadCrc32: u32]
[SummaryBytes (UTF-8 JSON of SlotSummary<M>)]
[PayloadBytes (canonical UTF-8 JSON of P in v1; Pack bit reserved)]
```

- **Fast slot-select menu:** `list_summaries(profile)` reads only the 32-byte header + `SummaryLen` bytes, checks `SummaryCrc32`, and decodes `SlotSummary<M>` (`slot`, `schema_version`, `saved_at_unix_ms`, `playtime_secs`, `app_version`, plus game-defined `meta: M`) without touching `PayloadBytes`.
- **Automatic `.bak` recovery:** On `load(profile, slot)`, if the primary file is missing, truncated, or fails either CRC32, `SaveManager` automatically loads `<slot>.sav.bak` and emits a structured `save.recovered_from_backup` warning `core.Diagnostic` (never fails silently). If both fail, returns `core.Diagnostic { code: "save.corrupt", ... }`. A file that is there but cannot be read, as while another program has it open, is `save.unreadable`: it is not replaced, as it may be the only save. What a crash left unfinished is removed when the store is opened, but only once it is a minute old, as a younger file may be that of another copy of the game.
- **Two copies of the game:** They take turns when they change names in the folder of saves, by a lock of the system that ends with its owner. So every save of either is a whole file, the last one is the slot, and the one before it is its backup, whoever wrote it. `SaveManager` compares the header in the slot with the one it last read or wrote, and tells `save.changed_elsewhere`, a warning, when it saves over the other copy's. It saves all the same. The other copy's save is gone after two saves more, so a game that may run twice shows the warning to its player.
- **A second copy is told before anything is lost:** `sdl3.SaveDisk.open` finds out whether another copy has the same save folder open, and then says so in a small window over the game's (`SDL_ShowSimpleMessageBox`), and on stderr. It is a warning: the game goes on after OK. Without a window it goes on at once.
  - Every copy shares a `flock` on an empty file `.lock` in the save folder; on Windows it holds a mutex named after the folder's full path. The system lets go of both when a process ends, a crash included, so nothing goes stale. A file with a process id would. The folder is therefore made when it is opened, and no longer with the first save.
  - The save folder decides: a copy with a `--save-dir` of its own is not warned, though `options.toml` is still the same file for both.
  - Where the lock cannot be taken, as in a folder that is read-only, the player hears nothing. stderr has `save.copies_unknown` with the reason, and `SaveDisk.copies` has it too.
  - `--allow-second-copy` turns the warning off. `sdl3.StartArgs` reads it, with `--save-dir`, for every game. In `StorageMode.Dev` there is only the line on stderr; `sausage dev` itself opens no save folder.
  - A game asks with `platform.SaveStore.second_copy()`, which is false by default, so other stores need no change and `SAUSAGE_API_VERSION` stays. It says what was so at the start: the first copy never learns of the second.
- **Schema versioning & migration chain:** Games declare `CURRENT_SCHEMA_VERSION: u32` and register pure step migrations `migrate(from_ver: u32, raw_json: str) -> str fails { core.Diagnostic }`. Canonical UTF-8 JSON (`@derive(std.Json)`) is the v1 default so migrations transform raw JSON cleanly without compiling N historical structs (while the header `Flags` bit reserves `bind.Pack` + compression for huge worlds later). If `file.schema_version > CURRENT_SCHEMA_VERSION`, `SaveManager` refuses cleanly with `core.Diagnostic { code: "save.future_version", ... }`.

### 4. Non-Blocking Queue, Save Indicator, and Observability

- **Zero gameplay hitch:** `save_mgr.request_save(profile, slot, summary, payload)` hands an immutable buffer to the Ring 2 worker. Pending writes to the same `(profile, slot)` coalesce (latest wins). Clean shutdown drains the queue with a bounded wait.
- **Zero-alloc tick poll & UI hook:** `SaveManager.poll()` (`@budget(max_heap_allocs: 0)`) updates `SaveIndicator { active, min_display_timer_s, last_outcome, last_slot }` so any UI can show a saving icon or error toast.
- **Observability & dev tooling:** `.sausage/dev/state.json` exposes `save` (`mode`, `paths`, `pending_writes`, `last_write`, `slots`). Dev-only runner commands (`save.list`, `save.inspect`, `save.snapshot`/`save.restore`, `save.reset`, `save.corrupt <slot> <truncate|bitflip|future_version>`) let developers and agents test corruption recovery and migrations deterministically.

## Consequences

- Options, cloud-syncable saves, caches, and logs live in clean, OS-idiomatic locations, and `sausage dev` never touches real player saves.
- Every game gets atomic writes, `.bak` failover, CRC32 verification, fast slot headers, and schema migrations out of the box.
- Both [ADR 0014](0014-game-options.md) (`OptionStore`) and [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md) (`FlightRecorder`) reuse `StorageLayout` rather than inventing ad-hoc paths.
