# ADR 0100: Effort Budgets, Steppable Jobs, and Bounded Async Lanes

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user, with the recommendations of questions 1–3 and 5, and replacing `AssetStore.pump` and `AssetLoader.poll` directly for question 4
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0005](0005-hot-reload-seam-as-built.md), [ADR 0018](0018-unified-time-timelines-and-feel.md), [ADR 0027](0027-scoped-assets-and-transitions.md), [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0086](0086-online-play-under-sausage-dev.md), [ADR 0089](0089-content-packs-vfs-and-streaming.md), [ADR 0092](0092-how-we-write-adrs.md), [ADR 0094](0094-awards-stats-and-saves-in-the-cloud.md)
- **Requires:** Slices 1–3 require no unreleased prerequisites (work on Blood 0.0.19 today). Slice 4 (host-owned multi-frame compute offload) requires Blood 0.0.23+ and passes its own platform compute gate (building on the Ring 0/1 thread boundary in ADR 0099, in flight on `docs/adr-0099`).
- **Amends:** [ADR 0027](0027-scoped-assets-and-transitions.md) (replaces `AssetStore.pump(budget_ms, max_uploads)` with `core.Limit`-bounded `pump(PumpLimit)` + explicit blocking `finish_loading()`, and replaces `AssetLoader.poll(max_items)` with byte-capped `poll(max_items, max_bytes, allow_oversized_first)`)
- **Extends:** [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md) (adds engine telemetry channel `CHAN_JOBS = 8u16` and widens `PerfTick` counter/span capacity to 64)

**In short.** Threads answer *how to run code concurrently*, not *how to break up multi-frame work without blowing a 16.6 ms frame, breaking deterministic replays, or crashing `sausage dev` hot-reload*. Today, Sausage has isolated per-subsystem budgets (`AssetStore.pump`, `sdl3.POLL_BYTES`, `QueryScratch.max_nodes`, `FlowField.step_budget`) with no shared presentation frame budget, no general Ring 0 steppable job queue, and no unified lane policy for background transfers or compute offloads. This ADR defines: (1) `core.Limit` plus a Ring 0 deterministic steppable job kit (`packages/jobs`) with O(1) intrusive priority lanes, explicit `Started` cleanup lifecycle, keyed coalescing, scope cancellation, and staggered cadence; (2) a Ring 1 presentation-only `EffortFrame` governor (`packages/effort`, living strictly in `GameShow` or host—never `GameState`) with unified telemetry (`CHAN_JOBS`) and `core.Limit`-bounded `AssetStore.pump` + `AssetLoader.poll`; (3) reference steppers for `nav` A*, `scene_physics` staged spawning, and procedural/AI work; and (4) the shared `TransferLaneBudget`, determinism/replay law, and gated compute-offload contract (Slice 4), while deferring a concrete HTTP/S download+upload native stack to a dedicated follow-up ADR that coordinates with [ADR 0089](0089-content-packs-vfs-and-streaming.md)'s `content.Delivery`.

## Open questions (answered on 2026-12-25)

1. **Package split (`core.Limit` + optional `packages/jobs` in Ring 0 + optional `packages/effort` in Ring 1) vs. placing `EffortFrame` in `packages/platform`?** *Answered: `core.Limit` + separate optional `packages/jobs` and `packages/effort`.* Keeps `packages/assets` free of optional dependencies (per [ADR 0074](0074-core-and-optional-modules.md) Rules A and C) while keeping `jobs` and `effort` opt-in.
2. **How should `EffortFrame` size each presentation frame's commit budget under `EffortClock.Wall`?** *Answered: fixed per-mode budgets (`Gameplay = 1.5 ms`, `Menu = 4.0 ms`, `Loading = 12.0 ms`) with same-frame shrink-on-overrun toward a non-zero floor*, avoiding VSync/variable-refresh-rate slack pitfalls.
3. **Defer the concrete HTTP/S download+upload service and native backend to a dedicated follow-up ADR?** *Answered: yes.* Keeps ADR 0100 focused on `TransferLaneBudget` and the backpressure/replay/trust laws, avoiding overlap with [ADR 0089](0089-content-packs-vfs-and-streaming.md)'s `content.Delivery` and Blood's unaudited pre-alpha `http`/`tls`.
4. **Keep legacy `AssetStore.pump(budget_ms, max_uploads)` / `AssetLoader.poll(max_items)` beside new `*_limited` methods, or replace them directly?** *Answered: replace directly (no external users, zero duplicate tech debt).* Replace `AssetStore.pump` with non-blocking `AssetStore.pump(limit: PumpLimit) -> PumpReport` plus explicit blocking `AssetStore.finish_loading() -> PumpReport`, and replace `platform.AssetLoader.poll` directly with `poll(max_items, max_bytes, allow_oversized_first)`.
5. **Gate Slice 4 (host-owned multi-frame compute offload for heavy engine work like runtime `nav_bake`) on its own Blood 0.0.23+ compute gate rather than ADR 0099's pack-loader gate?** *Answered: yes — keep Slice 4 `undecided` until Blood 0.0.23+ lands and a game needs runtime 3D nav baking.*

## Context

### Code-verified ground truth in Sausage today

Inspecting the current workspace shows five independent subsystems that already budget, queue, or offload work—none of which share a frame budget or common scheduling primitives:

1. **Asset loading & GPU upload ([store.blood](../../packages/assets/src/store.blood), [loader.blood](../../packages/sdl3/src/loader.blood), [loader.c](../../packages/sdl3/csrc/loader.c)):**
   - `AssetStore.pump(budget_ms, max_uploads)` ([store.blood:388](../../packages/assets/src/store.blood#L388)) calls `std.perf.now_ns()` inside a private `Room` ([store.blood:440-445](../../packages/assets/src/store.blood#L440-L445)). `budget_ms <= 0.0` means **no time limit**, and `r.used == 0u32` guarantees at least one item runs regardless of `budget_ms`. With `(0.0, 0)`, `pump` also calls blocking `platform.Render.finish_pipelines()` ([store.blood:419-422](../../packages/assets/src/store.blood#L419-L422)). (Note: under `sausage dev`, `render.Session.set_at_once` can also make pipeline preparation synchronous, [session.blood:41-43](../../packages/render/src/session.blood#L41-L43).)
   - `AssetStore.pump` fetches from `AssetLoader.poll` once per call ([store.blood:396-399](../../packages/assets/src/store.blood#L396-L399)), takes no byte cap, and reports no byte count. `platform.AssetLoader.poll` accepts only `max_items: u32` ([asset_loader.blood:63](../../packages/platform/src/asset_loader.blood#L63)); `sdl3.AssetLoader.poll` hardcodes `POLL_BYTES = 4_194_304u64` (4 MiB, [loader.blood:113](../../packages/sdl3/src/loader.blood#L113)) when `max_items > 0` and bypasses that byte cap when `max_items == 0` ([loader.blood:145-155](../../packages/sdl3/src/loader.blood#L145-L155)). Below it, `sausage_sdl_loader_next` ([loader.c:385-406](../../packages/sdl3/csrc/loader.c#L385-L406)) and `runner/src/assets.blood:38-52` dequeue the ready item *before* the caller knows its byte size, and `loader.c` admits a single oversized payload alone ([loader.c:154-157](../../packages/sdl3/csrc/loader.c#L154-L157)).
   - `AssetStore` already models `ScopeId` ([scope.blood:6-24](../../packages/assets/src/scope.blood#L6-L24)) and generation-tagged late-arrival rejection (`AssetStore.is_late`, [store.blood:297](../../packages/assets/src/store.blood#L297)). Under `sausage dev`, `AssetLoader` is synchronous so tapes load the same file on the same tick ([0051](0051-pipeline-preparation.md), [layers.blood:214](../../packages/guest/src/layers.blood#L214)); `games/ragball` pumps `(0.0, 1)` ([show.blood:258](../../games/ragball/game/src/show.blood#L258)).
2. **Saves & Cloud sync ([manager.blood](../../packages/save/src/manager.blood), [cloud.blood](../../packages/save/src/cloud.blood), [storage.c](../../packages/sdl3/csrc/storage.c)):**
   - `SaveManager.request_save` ([manager.blood:87](../../packages/save/src/manager.blood#L87)) encodes and round-trip validates JSON synchronously, coalescing pending writes by `(profile, slot)` before handing bytes to the `"sausage saves"` thread ([storage.c:485](../../packages/sdl3/csrc/storage.c#L485)). On close, `storage.c` waits at most `CLOSE_MS = 5000` and abandons a hung disk thread, and coordinates multiple copies via `.lock` freshness ([storage.c:20-21, 392-403](../../packages/sdl3/csrc/storage.c#L392-L403)).
   - `save.Cloud` ([cloud.blood:38](../../packages/save/src/cloud.blood#L38)) executes one cloud write at a time via `CloudSync.poll`.
3. **Navigation & baking ([flow.blood](../../packages/nav/src/flow.blood), [scratch.blood](../../packages/nav/src/scratch.blood), [bake.blood](../../packages/nav_bake/src/bake.blood)):**
   - `nav.FlowField.step_budget` ([flow.blood:144](../../packages/nav/src/flow.blood#L144)) already implements incremental multi-tick work in Ring 0 (`max_tiles: u32` → `.Partial` / `.Found`), deliberately finishing an in-flight wave even when the grid changes every tick so the field is never left empty ([flow.blood:60-63](../../packages/nav/src/flow.blood#L60-L63)).
   - `nav.QueryScratch` ([scratch.blood:53](../../packages/nav/src/scratch.blood#L53)) caps a single A* search via `max_nodes: u32`, but `begin()` resets its frontier ([scratch.blood:104](../../packages/nav/src/scratch.blood#L104)) and `clear()` discards all search progress ([scratch.blood:85-95](../../packages/nav/src/scratch.blood#L85-L95)).
   - `nav_bake.bake` ([bake.blood:7-8, 141](../../packages/nav_bake/src/bake.blood#L7-L8)) warns *"A bake takes milliseconds to seconds, so it has no place in a tick."* Release-build timings of `nav_bake` on a 128 m floor with 600 boxes showed single tiles of `make_tiles` ([bake.blood:116](../../packages/nav_bake/src/bake.blood#L116)) averaging 14–20 ms (worst 39–56 ms) and `NavMesh.from_tiles` ([bake.blood:143](../../packages/nav_bake/src/bake.blood#L143)) taking 89–117 ms in one call—making runtime 3D nav baking a background-offload workload, not a main-thread stepper.
4. **Scene physics instantiation ([bodies.blood](../../packages/scene_physics/src/bodies.blood), [jolt_shim.cpp](../../packages/jolt/csrc/jolt_shim.cpp)):**
   - `ScenePhysics.take` validates the scene in `plan()`, creates colliders and all bodies in one bulk call with rollback on failure ([bodies.blood:214-269](../../packages/scene_physics/src/bodies.blood#L214-L269)), and batches `drive`/`read_back` in chunks of `BATCH = 64u64` ([bodies.blood:70, 350-363](../../packages/scene_physics/src/bodies.blood#L350-L363)). Jolt activates moving bodies immediately upon `add_bodies` ([jolt_shim.cpp:743-748](../../packages/jolt/csrc/jolt_shim.cpp#L743-L748)), `remove_bodies` wakes nearby bodies ([services.blood:13-14](../../packages/platform/src/services.blood#L13-L14)), and bodies cannot change to or from `.Fixed` ([physics.blood:114-116](../../packages/platform/src/physics.blood#L114-L116)).
5. **Frame loop, glue, telemetry & `Keeper` ([frame.blood](../../packages/runner_core/src/frame.blood), [scrub.blood](../../packages/runner_core/src/scrub.blood), [replay.blood](../../packages/runner_core/src/replay.blood), [glue.blood](../../packages/cli/src/glue.blood), [telemetry.blood](../../packages/platform/src/telemetry.blood), [perf.blood](../../packages/observe/src/perf.blood), [runner/telemetry.blood](../../packages/runner_core/src/telemetry.blood), [tick_tape.blood](../../packages/observe/src/tick_tape.blood)):**
   - One rendered frame runs `0..4` fixed-step simulation ticks (`core.FixedStep`, [math.blood:569-589](../../packages/core/src/math.blood#L569-L589); [ragball/app/src/main.blood:86-101](../../games/ragball/app/src/main.blood#L86-L101); [frame.blood:235-259](../../packages/runner_core/src/frame.blood#L235-L259)), while DVR scrubbing ([scrub.blood:50-64](../../packages/runner_core/src/scrub.blood#L50-L64)) and headless replay ([replay.blood:34-48](../../packages/runner_core/src/replay.blood#L34-L48)) step ticks directly without rendered frames. Under `sausage dev`, `glue.blood` provides `AssetLoader` and `Audio` to `on_reload` and `tick`, **not** to `draw` ([glue.blood:63, 106-112](../../packages/cli/src/glue.blood#L106-L112)); optional exports follow the `request` pattern ([glue.blood:129-150](../../packages/cli/src/glue.blood#L129-L150)), while `seat` is inlined into `tick` ([glue.blood:99, 186](../../packages/cli/src/glue.blood#L99)). `GameShow` is excluded from checkpoints ([hot_guest.blood:117-140](../../packages/core/src/hot_guest.blood#L117-L140)).
   - `platform.Telemetry` uses channels `0..7` ([telemetry.blood:15-23](../../packages/platform/src/telemetry.blood#L15-L23), [perf.blood:5](../../packages/observe/src/perf.blood#L5)) and reserves `31` for `CHAN_TIMELINE` ([timeline.blood:8](../../packages/observe/src/timeline.blood#L8)); channel `8` is available. Both `Channels.mask` default and `ENGINE` are `0xffu64` ([perf.blood:49, 113](../../packages/observe/src/perf.blood#L49)), and `runner`'s `PerfTick` holds literal `[...; 32]` arrays guarded by `KINDS = 32u64` ([runner/telemetry.blood:33-46, 81-89](../../packages/runner_core/src/telemetry.blood#L33-L46)). `observe.PerfSummary` uses `FRAME_BUDGET_MS = 16.67f32` and notes VSync waits inflate `frame_total` ([perf.blood:163-164](../../packages/observe/src/perf.blood#L163-L164)).
   - `platform.Keeper` / `observe.TickTape` caps external tick data at `MOST_TICK_BYTES = 65_536u64` (64 KiB/tick, with `PIECE_HEAD = 8` bytes per key; `put_piece` overwrites same-key pieces, [tick_tape.blood:10-14, 34-48](../../packages/observe/src/tick_tape.blood#L10-L14)), `MOST_TAPE_BYTES = 64 MiB`, DVR memory at 16 MiB ([dvr.blood:21](../../packages/runner_core/src/dvr.blood#L21)), and `Takeover` repeats the preceding tick's bytes ([keeper_tests.blood:193-195](../../packages/runner_core/src/keeper_tests.blood#L193-L195)).
6. **Blood language & ADR 0099 constraints:**
   - Blood closures are second-class (inline literals only; cannot be boxed in a `Vec`, though inline closures can call `needs` services). Traits cannot declare `needs` (they may declare `fails`, e.g., [schema.blood:5-8](../../packages/save/src/schema.blood#L5-L8)). Generic methods moving a `J` out of an `Option<J>` require `J: std.Storable`.
   - `@derive(core.HotState, bind.Pack, std.Json)` forbids fixed-size arrays ([ADR 0005](0005-hot-reload-seam-as-built.md)), requires defaults on every field ([hot_state.blood:75](../../packages/core/src/hot_state.blood#L75)), does not cover `Map`, `VecDeque`, or `core.Diagnostic` ([diag.blood:4](../../packages/core/src/diag.blood#L4)), and `bind.Pack` drops spare `Vec` capacity on round-trip.
   - `std.perf.now_ns()` compiles under `caps: []` (and three `packages/nav/src/bench*_tests.blood` test files legitimately use `std.perf.Bencher`), and consumer `sim/` packages can currently import Ring 1 packages (e.g., [games/ragball/sim/package.blood](../../games/ragball/sim/package.blood)). Ring 0/`sim` determinism therefore requires explicit `sausage check` enforcement on production sources.
   - ADR 0099 (in flight on `docs/adr-0099`) verified on Blood 0.0.23 that OS threads inside a hot-reloaded `game` cdylib segfault on swap, `std.sys.Thread` is linear and must be joined, and `game/` and `sim/` must never spawn threads.
   - `blood guide packages` explicitly warns that Blood's first-party `http` and `tls` packages are *"early pre-alpha and unaudited... Don't use them in production."*

### What other engines do, what breaks, and what Sausage adopts or rejects

| Engine / System | Design | What developers actually report & complain about | Sausage's stance |
|---|---|---|---|
| **Naughty Dog** ([GDC 2015](https://www.gdcvault.com/play/1022186/Parallelizing-the-Naughty-Dog-Engine)) | Stackful fibers with fixed-size pooled stacks and counter-based waits | Fixed stacks risk silent overflow or RAM waste; TLS breaks across yields; suspended stacks are opaque and cannot serialize into hot-reload, DVR, or saves | **Reject stackful fibers for gameplay.** Plain-data cursors serialize cleanly into `core.HotState`, `bind.Pack`, DVR, and saves (matching [ADR 0018](0018-unified-time-timelines-and-feel.md)). |
| **Unity** ([asyncUploadTimeSlice](https://docs.unity3d.com/ScriptReference/QualitySettings-asyncUploadTimeSlice.html), [asyncUploadBufferSize](https://docs.unity3d.com/ScriptReference/QualitySettings-asyncUploadBufferSize.html), [SynchronousAddressables](https://docs.unity3d.com/Packages/com.unity.addressables@2.0/manual/SynchronousAddressables.html)) | Dedicated GPU upload ring buffer with per-frame ms slice + `Addressables` async downloads | Oversized textures force slow buffer resizes and hitches; `WaitForCompletion()` stalls the main thread; download, decode, and instantiation budgets are uncoordinated knobs | **Adopt** explicit time + byte slicing and mode profiles. **Reject** blocking waits during play and uncoordinated per-subsystem limits. |
| **Unreal Engine** ([Level Streaming](https://dev.epicgames.com/documentation/en-us/unreal-engine/level-streaming-overview-in-unreal-engine)) | Async loading thread + main-thread CVars (`s.AsyncLoadingTimeLimit`, `s.LevelStreamingActorsUpdateTimeLimit`, `s.PriorityAsyncLoadingExtraTime`) | Scattered CVars still let HTTP chunk writes, pak mounts, and actor registration hitch the game thread when chunks complete together | **Adopt** shared main-thread time slicing with loading-screen burst profiles. **Reject** scattered CVars and unthrottled background transfers. |
| **Bevy** ([AsyncComputeTaskPool](https://docs.rs/bevy_tasks/latest/bevy_tasks/struct.AsyncComputeTaskPool.html), [IoTaskPool](https://docs.rs/bevy_tasks/latest/bevy_tasks/struct.IoTaskPool.html), [TaskPoolOptions](https://docs.rs/bevy/latest/bevy/app/struct.TaskPoolOptions.html)) | Semantic pools (`Compute`, `AsyncCompute`, `Io`) sized by core ratio; Rust `Future` polling | No built-in frame budget or backpressure: flooding `AsyncComputeTaskPool` saturates cores and causes frame jitter; unbounded channels back to main thread spike RAM | **Adopt** explicit lane separation (`Sim`, `Presentation Commit`, `Compute`, `Transfer`) with core caps. **Build in** frame budgeting, coalescing, and byte-bounded backpressure. |
| **Godot** ([WorkerThreadPool](https://docs.godotengine.org/en/stable/classes/class_workerthreadpool.html), [#78734](https://github.com/godotengine/godot/issues/78734), [#125097](https://github.com/godotengine/godot/issues/125097)) | Global thread pool + `ResourceLoader.load_threaded_request` | Deadlocks/stalls on concurrent loads ([#78734](https://github.com/godotengine/godot/issues/78734)), shutdown hangs when low-priority tasks remain queued ([#125097](https://github.com/godotengine/godot/issues/125097)) | **Reject** global singletons, blocking main-thread waits, and uncancellable shutdown queues. Use scoped cancellation and pull-only commits. |
| **libcurl** ([curl_multi_perform](https://curl.se/libcurl/c/curl_multi_perform.html), [CURLOPT_MAX_RECV_SPEED_LARGE](https://curl.se/libcurl/c/CURLOPT_MAX_RECV_SPEED_LARGE.html), [CURLOPT_MAX_SEND_SPEED_LARGE](https://curl.se/libcurl/c/CURLOPT_MAX_SEND_SPEED_LARGE.html)) | Multiplexed non-blocking HTTP/S with per-handle speed caps and pause/unpause | Per-handle caps multiply with concurrency; HTTP/2+ pause can buffer up to a full stream window; default proxy/redirect/resolver behaviors require explicit hardening | **Defer native HTTP/S to a dedicated ADR** that explicitly bounds aggregate bandwidth, stream windows, TLS/CA bundles, async DNS, redirects, and uploads under `effort.TransferLaneBudget`. |

**Where evidence is thin:** Real-world interaction between `netcode` RTT/jitter and throttled background transfers on handheld Wi-Fi (Steam Deck) has not been measured in Sausage yet, and Blood 0.0.23's multi-threaded allocator behavior under allocation-heavy compute (`nav_bake`) on Windows/Steam Deck remains unmeasured. Slices 1–3 require zero new OS threads and zero new native dependencies.

## Decision

### Architectural Law: Determinism Boundary & Three Workloads

Games conflate three workloads under "jobs". Sausage separates them by **both** execution mechanism and **determinism boundary**:

1. **Simulation-affecting incremental work (`GameState`, `Physics`, gameplay `nav`) — ALWAYS deterministic `WorkBudget`:**
   - Runs inside `sim/` or `game.tick` using **`packages/jobs`** (Ring 0) with fixed integer **work-unit and dispatch caps**.
   - **Never** reads wall-clock time (`std.perf.now_ns()`), **never** uses `EffortFrame`, and executes the **exact same schedule** in live play, `sausage dev` recording, takeover, headless tests, and DVR/tape replay. Identical inputs always produce identical `GameState` hashes on every machine.
2. **Presentation & host-commit work (`GameShow`, GPU uploads, pipeline prep, audio buffer uploads, cache warming) — `EffortFrame` strictly in `GameShow` or host (NEVER `GameState`):**
   - `EffortGovernor` lives exclusively in **`GameShow`** or the host (`app/`), **never** inside `GameState`, and presentation stages **never** mutate `GameState`.
   - **Host-chosen clock & cadence (resolving live vs. dev replay cleanly):**
     - Under **`EffortClock.Wall`** (shipped `app/` live play): the presentation commit hook runs **once per rendered frame** (after `0..4` catch-up ticks, before `draw`), pacing GPU/audio uploads by wall-clock `commit_us` + `commit_items` + `upload_bytes`. Simulation state stays 100% deterministic; presentation readiness (which rendered frame an async texture finishes uploading) may vary with hardware speed.
     - Under **`EffortClock.CountOnly`** (`sausage dev` live recording, `sausage loop`, DVR scrubbing in `scrub.blood`, headless `replay.blood`, and tests): the host invokes the presentation commit hook **after every simulation tick** inside the single shared tick execution path (`Play.tick`, `run_to`, `replay`), passing `time_ns: core.Limit.Unlimited` so `AssetStore.pump` **never reads a wall clock** and commits strictly by deterministic `commit_items` / `upload_bytes`! Regardless of how ticks are grouped into live frames, `sausage dev` recording, `sausage loop`, DVR scrub, and headless replay commit the exact same assets and audio cues on the exact same tick.
   - `assets.Transition.step` remains in `game.tick` ([transition.blood:101-119](../../packages/assets/src/transition.blood#L101-L119)), while `AssetStore.pump` runs in the presentation commit hook.
3. **Multi-frame background offload (disk/network I/O, asset decode, save fsync, heavy engine compute like 3D `nav_bake`) — Ring 2 host-owned lanes only:**
   - `sim/` and `game/` never spawn OS threads (honoring ADR 0099 Decision #3).
   - Offloads communicate via **byte-bounded queues**, **scope/generation stamps**, and **pull-only budgeted commit**.
   - Heavy offloads (`nav_bake`, network downloads) whose outputs enter `GameState` NEVER use inline main-thread fallback on a missed deadline (which would reintroduce the exact multi-millisecond hitch); they commit either at a loading boundary or via a **`platform.Keeper`-recorded batch** ([ADR 0086](0086-online-play-under-sausage-dev.md)) using a reserved key under `platform.ENGINE_KEYS`, encoding one ordered bounded batch per tick (`(id, sha256, bytes)` = 48 bytes per item, accounting for `PIECE_HEAD = 8` bytes and sibling sessions within `MOST_TICK_BYTES = 64 KiB`), deduplicated by persistent ID across `Takeover` ([keeper_tests.blood:193-195](../../packages/runner_core/src/keeper_tests.blood#L193-L195)), with large artifacts pinned in a hash-addressed store for the session/replay lifetime and explicit diagnostic refusal if evicted. Inline completion on a target tick is permitted **only** for independently bounded micro-workloads (verified `< 0.5 ms`).

---

### Layer 0 / Layer 1: `core.Limit` & Ring 0 Steppable Jobs (`packages/jobs`)

- **`core.Limit`:** Added to **`packages/core`** (Ring 0, Core Spine, Reload Tier 2/3) so Core Spine `packages/assets` uses `core.Limit` with **zero dependency on optional `packages/jobs`** (honoring [ADR 0074](0074-core-and-optional-modules.md) Rules A and C).
- **`packages/jobs`:** **Ring 0** (`caps: []`, deps: `core`, `world`, zero `needs`, zero FFI, zero `std.sync`, zero `std.perf`), **Module tier:** Optional, **Reload tier:** Tier 2 / Tier 3 (`@derive(std.Json, bind.Pack, core.HotState)` on all persisted types whenever `J` derives them; no fixed-size arrays, no `Map`/`VecDeque`, no `core.Diagnostic` in persisted state, and `ensure_room()` re-reserves `Vec` capacity after `Pack` restore).

#### Explicit `core.Limit` and `jobs.WorkBudget` (Zero Ambiguity, Zero Infinite Loops)

```blood
namespace core

/// Explicit bound used across Ring 0 and Ring 1. Never conflates 0 with unlimited or paused.
@derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
pub enum Limit {
    /// Strictly zero work (or paused for rate caps). Never executes a single item.
    Zero
    /// At most `n` units/items/nanoseconds/bytes/bytes-per-sec. `AtMost(0)` normalizes to `Zero`.
    AtMost(u64)
    /// Explicitly uncapped (loading screens, boot, or CountOnly time axis).
    Unlimited
}

/// Normalizes `AtMost(0)` -> `Zero`.
pub fn Limit.at_most(n: u64) -> Limit { if n == 0u64 { .Zero } else { .AtMost(n) } }
pub fn Limit.is_zero(l: Limit) -> bool { match l { .Zero => true, .AtMost(n) => n == 0u64, .Unlimited => false } }
```

```blood
namespace jobs

/// Deterministic work budget for Ring 0 steppers (zero wall-clock access).
@derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
pub struct WorkBudget {
    pub units_limit: core.Limit = .Zero
    pub units_used: u64 = 0u64
    /// Always finite (never Unlimited): `0` means strictly zero dispatches.
    pub max_dispatches: u32 = 64u32
    pub dispatches_used: u32 = 0u32
}

pub fn WorkBudget.new(units: core.Limit, max_dispatches: u32 = 64u32) -> WorkBudget
pub fn WorkBudget.has_room(b: WorkBudget) -> bool
pub fn WorkBudget.try_spend(mut b: WorkBudget, n: u64) -> bool
pub fn WorkBudget.take_up_to(mut b: WorkBudget, want: u64) -> u64
```

- `pump` / `begin_step` reserves **1 dispatch before calling the stepper** (with saturating arithmetic). If a stepper returns `StepOut.Working` while having spent **0 units**, the queue automatically converts that outcome to `StepOut.Yielded` (parking it until `finish_pump()`). Infinite loops are impossible even with buggy steppers.

#### Identifiers, Scopes, Priority & `StepOut`

```blood
@derive(Copy, Eq, Hash, std.Json, bind.Pack, core.HotState)
pub struct JobId { pub slot: u32 = 0u32, pub gen: u32 = 0u32 } // gen == 0 is invalid

@derive(Copy, Eq, Hash, std.Json, bind.Pack, core.HotState)
pub struct ScopeToken { pub slot: u32 = 0u32, pub gen: u32 = 0u32 } // gen == 0 is invalid

/// Numeric ranks: Background = 0, Normal = 1, Interactive = 2, Critical = 3.
@derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
pub enum Priority { Background, Normal, Interactive, Critical }

@derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
pub enum CoalescePolicy { ReplacePending, DropDuplicate }

@derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
pub enum OverflowPolicy { Reject, EvictBackground, Grow }

@derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
pub struct SubmitSpec {
    /// Must be a live token from `open_scope` or `q.root_scope()`. Default `{0, 0}` returns `DeadScope`.
    pub scope: ScopeToken = ScopeToken {}
    pub priority: Priority = .Normal
    pub coalesce_key: u64 = 0u64
    pub coalesce: CoalescePolicy = .ReplacePending
    pub overflow: OverflowPolicy = .Reject
}

@derive(Copy, Eq, std.Json)
pub struct StepInfo {
    pub id: JobId = JobId {}
    pub scope: ScopeToken = ScopeToken {}
    pub priority: Priority = .Normal
    pub cancelled: bool = false
    pub superseded: bool = false
}

@derive(Copy, Eq, std.Json)
pub enum StepOut {
    /// Made progress (`units_spent > 0`); resets wait age and rotates to tail of base lane (if 0 units spent, treated as Yielded).
    Working { done: u32, total: u32 }
    /// Finished this pump's slice or blocked; parked in `yielded` list until `finish_pump()` (never repolled in the same pump).
    Yielded { done: u32, total: u32 }
    /// Completed successfully; payload stays in slot as `Done` until `take(id)` / `discard_terminal()` / `close_scope()`.
    Done
    /// Failed with a caller-defined `Copy` error code; drops payload immediately, retains status until `ack_failed(id)` / `discard_terminal()` / `close_scope()`.
    Failed(u32)
    /// Aborted cleanly after observing `cancelled` or `superseded`; frees slot immediately.
    Cancelled
}

@derive(Copy, Eq, std.Json)
pub enum JobStatus { Pending, Started, Running, Done, Failed(u32), Unknown }

@derive(Copy, Eq, std.Json)
pub enum FullReason { QueueFull, ScopeTableFull, CoalesceTableFull, DeadScope }

/// Refused or dropped-duplicate submissions return `move job` to the caller with zero heap allocations.
pub enum SubmitOut<J> {
    Accepted(JobId)
    Coalesced(JobId)
    Duplicate { existing: JobId, job: J }
    Refused { reason: FullReason, job: J }
}
```

#### `JobSlot` State Machine & Complete Lifecycle

Every slot in `JobQueue<J>` (with `J: std.Storable` on move-out methods, compiler-verified on Blood 0.0.19) is in exactly one of seven states:

| State | In lane? | In scope list? | In coalesce table? | On `cancel(id)` / `close_scope` | On `ReplacePending` / `EvictBackground` |
|---|---|---|---|---|---|
| `Free` | No | No | No | No-op | — |
| `Pending` *(never stepped)* | Yes (base lane) | Yes | If keyed | **Eager O(1) free:** unlink lane + scope + coalesce, drop payload, bump `gen`, push `free_head` | `ReplacePending`: overwrite payload in place; if promoted, reset `enqueued_tick = age_tick` and move to tail of new lane. `EvictBackground`: eager free (only `Pending` `Background` slots are ever evicted). |
| `ParkedAfterRunning` *(keyed successor)* | No | Yes | Yes (as successor of key) | **Eager O(1) free:** unlink scope, clear `predecessor.successor = JobId {}` and `predecessor.superseded = false`, drop payload, bump `gen`, push `free_head` | `ReplacePending`: overwrite parked payload in place (0 slots needed). Never evicted. |
| `Started` *(stepped `>= 1` time; returned `Working` or `Yielded`)* | Yes (base lane or `yielded` list) | Yes (until `close_scope`) | Yes (until `close_scope`) | **Never silently dropped:** sets `cancelled = true`; on `close_scope`, also detaches from scope list & coalesce table and clears `slot.scope = ScopeToken {}`. Gets **one final step** with `info.cancelled == true` so stateful cursors release external resources. | **Never overwritten or evicted.** `ReplacePending` admits successor first (atomic); only if admitted, links `successor: JobId` / `predecessor: JobId` and sets `superseded = true`. |
| `Running` *(checked out in `pump`/`begin_step`)* | No | Yes (until `close_scope`) | Yes (until `close_scope`) | Same as `Started` (flags `cancelled = true`; `close_scope` detaches from scope list & coalesce table immediately). `end_step` rechecks live `cancelled`/`superseded` flags. | Same as `Started`. |
| `Done` *(retains result payload)* | No | Yes | **No** *(removed on completion)* | Freed immediately (drop payload, bump `gen`, push `free_head`). | Never matches coalesce key (new submit starts fresh). Freed by `take(id)` or `discard_terminal()`. |
| `Failed(code)` *(payload dropped)* | No | Yes | **No** *(removed on failure)* | Freed immediately (bump `gen`, push `free_head`). | Never matches coalesce key. Freed by `ack_failed(id)` or `discard_terminal()`. `take(id)` returns `.None`. |

- **Storage & invariants:**
  - Plain `Vec<JobSlot<J>>` (no `world.Pool<J>`, no `Map`, no `VecDeque`, no fixed arrays), `payload: Option<J> = .None`, full `scope: ScopeToken` (`slot` + `gen`), generational `successor: JobId` and `predecessor: JobId`, intrusive doubly-linked lane links (`lane_prev`, `lane_next`), intrusive scope links (`scope_prev`, `scope_next`), and guarded `gen` increment (`if g == 0xFFFF_FFFFu32 { 1u32 } else { g + 1u32 }`, matching [scratch.blood:114-119](../../packages/nav/src/scratch.blood#L114-L119)).
  - **Coalescing hash table:** Open-addressed linear probing in a plain `Vec<CoalesceEntry>` sized `next_pow2(max(8, room * 2))` using **backward-shift deletion** (zero tombstones, zero probe degradation under infinite churn). `OverflowPolicy.Grow` doubles `room` and rebuilds the coalescing table (explicitly allocating, unlike `Reject`/`EvictBackground`). `DropDuplicate` matches only `Pending`/`ParkedAfterRunning`/`Started`/`Running` and returns `SubmitOut.Duplicate { existing, job }` without losing `job`.
  - **O(1) priority lanes + capped aging:** 4 intrusive FIFO lanes (`lane_head`/`lane_tail: Vec<u32>`, len 4) + `yielded` list. `advance_aging()` increments `age_tick` in O(1). `pick_next()` inspects the 4 heads in O(1); aging promotes at most up to `Interactive` (`rank = 2`), **never** tying or preempting `Critical` (`rank = 3`). Every new enqueue, rotation (`Working`), or priority promotion sets `enqueued_tick = age_tick` and appends at tail, strictly preserving the oldest-head FIFO invariant. Tie-breaks: higher `effective_rank`, older `enqueued_tick`, lower `seq`.
  - **`close_scope(token)`:** Bumps `scope_slot.gen` (guarded wrap), frees all `Pending`/`ParkedAfterRunning`/`Done`/`Failed` jobs in O(k), detaches all `Started`/`Running` jobs from both the scope list and coalescing table (clearing their `scope` to `{0, 0}`), and only then returns `scope_slot` to the scope free list—making scope reuse 100% corruption-free. When a `Started`/`Running` job finishes with a parked `successor`, the successor enters its lane if and only if `is_scope_alive(successor.scope)` is still true.
  - **Post-reload zero-alloc:** `JobQueue.ensure_room()` re-reserves `Vec` capacities after `bind.Pack` restore (same pattern as [scratch.blood:104-113](../../packages/nav/src/scratch.blood#L104-L113)). `JobQueue.new_with_root(...)` allocates `root_scope()` once at creation.
- **Stepping APIs (safe under `?` and zero live borrows):**
  1. **Primary closure API (`pump`):** Moves `J` out of `slots[idx].payload`, calls the closure on `(mut job, mut budget, info)` (works with both pure Ring 0 and effectful Ring 1 `needs` closures; the closure must not independently reborrow `mut q`), commits `end_step`, and calls `finish_pump()` (splicing `yielded` back to tails of base lanes) before returning.
  2. **Fallible move-out/move-in pair (`begin_step` / `end_step` / `finish_pump`):** Tracks `active_slot: Option<u32>` inside `JobQueue`. Callers using `?` catch errors to finalize `end_step` before propagating and pair `defer q.finish_pump()`; if a caller ever drops `ActiveStep<J>` without calling `end_step`, the next `begin_step` or `finish_pump` automatically reclaims `active_slot` as `.Failed(CODE_ABANDONED)` and unblocks any parked successor:
     ```blood
     defer q.finish_pump()
     while q.begin_step(mut budget) is .Some(active) {
         let out = try { step_fallible(mut active.job, mut budget, active.info)? } catch {
             err => { q.end_step(move active, .Failed(err_code(err))); fail err }
         }
         q.end_step(move active, out)
     }
     ```
- **Staggered cadence (`Cadence`):** `Cadence.every(period: u32) -> Cadence fails { core.Diagnostic }` rejects `period == 0` with `jobs.bad_period`; `runs_on(tick, slot_index)` and `slice_for(tick, total)` spread work deterministically.
- **Observability:** `JobQueue.view() -> JobQueueView` (`@derive(std.Json)`) + `inspect_text()`.

---

### Layer 2: Ring 1 Presentation `EffortFrame` & Mode Governor (`packages/effort`)

- **Ring:** Ring 1 (zero `allow_ffi`; deps: `core`, `platform`, `jobs`).
- **Module tier ([ADR 0074](0074-core-and-optional-modules.md)):** Optional.
- **Reload tier ([ARCHITECTURE.md](../ARCHITECTURE.md)):** `EffortGovernor` lives strictly in `GameShow` or host (`app/`)—**never** in `GameState` (uses `Vec<StageState>`, zero fixed arrays, `@derive(std.Json)`). `EffortFrame` is an ephemeral stack struct discarded at `end_frame` (uses fixed inline `[StageSample; 16]`, zero heap allocations).

#### Mode Profiles, Safe Shrink Arithmetic & Accounting

```blood
@derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
pub enum EffortMode { Gameplay, Menu, Loading, Background }

@derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
pub enum EffortClock { Wall, CountOnly }

@derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
pub struct TransferLaneBudget {
    /// Aggregate across all concurrent transfers (NOT per-handle). Limit.Zero = paused; Limit.Unlimited = uncapped.
    pub recv_bps: core.Limit = .Zero
    pub send_bps: core.Limit = .Zero
    pub max_concurrent: core.Limit = .Zero
    /// Total RAM ceiling across all in-memory + paused native transfer buffers.
    pub max_ready_bytes: core.Limit = .AtMost(8_388_608u64)
}

@derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
pub struct EffortProfile {
    pub target_hz: u32 = 60u32                              // validated in 1..=1000
    pub commit_us: core.Limit = .AtMost(1_500u64)           // validated <= 1_000_000 when AtMost
    pub floor_us: u64 = 250u64                              // validated <= commit_us when AtMost
    pub commit_items: core.Limit = .AtMost(4u64)            // matches Gameplay default
    pub upload_bytes: core.Limit = .AtMost(2_097_152u64)
    pub hot_start_pct: u8 = 50u8                            // validated: start_us < full_us
    pub hot_full_pct: u8 = 80u8
    pub compute_workers: u32 = 1u32
    pub transfer: TransferLaneBudget = TransferLaneBudget {}
}
```

| Mode | `commit_us` | `floor_us` | `commit_items` | `upload_bytes` | `transfer` (`recv` / `send` / `max_concurrent`) | `compute_workers` |
|---|---|---|---|---|---|---|
| `Gameplay` | `AtMost(1_500)` | `250` | `AtMost(4)` | `AtMost(2 MiB)` | `Zero` / `Zero` / `Zero` (paused during `netcode`, or game-set trickle) | `max(1, cores / 4)` |
| `Menu` | `AtMost(4_000)` | `1_000` | `AtMost(8)` | `AtMost(4 MiB)` | `AtMost(2 MiB/s)` / `AtMost(512 KiB/s)` / `AtMost(2)` | `max(1, cores / 2)` |
| `Loading` | `AtMost(12_000)` | `4_000` | `AtMost(32)` | `AtMost(16 MiB)` | `Unlimited` / `Unlimited` / `AtMost(4)` | `max(1, cores - 1)` |
| `Background` | `AtMost(500)` | `0` | `AtMost(1)` | `AtMost(512 KiB)` | `AtMost(64 KiB/s)` / `AtMost(32 KiB/s)` / `AtMost(1)` | `1` |

- **Validation & dual-parity authoring:** Both `EffortProfile.from_toml(text)` (via Blood's `toml` package) and code-constructed profiles pass through `EffortProfile.check() fails { core.Diagnostic }`, enforcing `target_hz` in `1..=1000`, `hot_start_pct < hot_full_pct <= 100`, integer `start_us < full_us`, and (when `commit_us` is `AtMost(c)`) `c <= 1_000_000` and `floor_us <= c`.
- **Overflow-safe `Limit`-aware shrink formula (only under `EffortClock.Wall`; `CountOnly` always yields `time_ns: core.Limit.Unlimited`):**
  - `commit_us == Zero` → `0 ns` (never grants `floor_us` to a paused mode).
  - `commit_us == Unlimited` → `core.Limit.Unlimited` (skips shrink).
  - `commit_us == AtMost(c)`: with `target_us = 1_000_000 / target_hz`, `start_us = target_us * hot_start_pct / 100`, `full_us = target_us * hot_full_pct / 100`:
    - `active_us <= start_us` → `c`; `active_us >= full_us` → `floor_us`;
    - otherwise `c - ((c - floor_us) * (active_us - start_us)) / (full_us - start_us)`. Because `c <= 10^6` and `full_us <= 10^6`, the product is `<= 10^12 << u64::MAX` (zero overflow). Overruns are logged to `CHAN_JOBS.overrun_ms`; no hidden cross-frame debt.
- **Explicit `enter` / `leave` accounting & non-sticky 1-per-frame starvation guard:**
  - `effort.enter(stage_id, waiting: bool, cap) -> Option<EffortSlice>`: marks `entered_this_frame[stage_id] = true`. If `!waiting`, resets `skipped_frames[stage_id] = 0` and returns `.None`. If remaining frame budget cannot satisfy the stage (and `stage_id` is not this frame's chosen forced-starvation winner), increments `skipped_frames[stage_id]` and returns `.None`.
  - `effort.leave(slice, items_done: u32, copied_bytes: u64, uploaded_bytes: u64, made_progress: bool)`: deducts elapsed time (`now_ns - slice.start_ns`, when `Wall`), `items_done`, and `max(copied_bytes, uploaded_bytes)` from the frame's shared remaining `time_ns`, `items`, and `bytes`. If `!made_progress` (e.g., an oversized front item couldn't fit remaining bytes), increments `skipped_frames[stage_id]` so it qualifies for the single global forced grant on a later frame; if `made_progress`, resets `skipped_frames[stage_id] = 0`.
  - In `end_frame`, **any stage with `!entered_this_frame[stage_id]` has `skipped_frames[stage_id]` reset to `0`** (so a removed/inactive stage can never hold the single global forced grant!). At the next `begin_frame`, `EffortGovernor` picks **at most one** stage with `skipped_frames >= starve_after` (tie-broken by rotating round-robin cursor) to receive `forced_progress = true` (capped to 1 bounded operation).

#### Byte-Bounded `AssetStore.pump`, Explicit `finish_loading`, & Atomic Pre-Admission `AssetLoader.poll`

Because Sausage has no external users yet, replace the old signatures cleanly rather than carrying parallel legacy methods:

- **`platform.AssetLoader.poll` (direct replacement, coordinated with ADR 0099):**
  - Replace `fn poll(max_items: u32) -> Vec<LoadReady>` with `fn poll(max_items: u32, max_bytes: u64, allow_oversized_first: bool) -> Vec<LoadReady>` and migrate all engine/test layers (`sdl3.AssetLoader`, `assets.SyncLoader`, `NullAssetLoader`, `guest.AssetLoader`, [probe_tests.blood:152-196](../../packages/assets/src/probe_tests.blood#L152-L196), [ragball/tests/src/play_tests.blood:192-196](../../games/ragball/tests/src/play_tests.blood#L192-L196)) in Slice 2.
  - **Strict zero ABI:** `0` means **strictly zero** items or bytes (returns `[]` immediately); `u32::MAX` / `u64::MAX` means uncapped.
  - **Atomic native pre-admission before dequeue:** Add `sausage_sdl_loader_try_next(loader, max_bytes, allow_first, out)` in `packages/sdl3/csrc/loader.c` (and matching peek check in `packages/runner/src/assets.blood` and `packages/assets/src/sync_loader.blood`) that inspects `ready.first->held` **before** popping or decrementing ready-memory accounting; if `copied + held > max_bytes` (and not `copied == 0 && allow_first`), leave the item in `ready` untouched and stop draining. Also track synchronous mod-fallback reads (`sdl3/src/loader.blood:159-173`) against `copied_bytes`. Coordinate directly with ADR 0099's `loader.c` cleanup (Slice 1 of 0099 touches `patty.c`; if 0099 Slice 5 later replaces `loader.c` with Blood threads, the Blood loader implements the exact same `poll` pre-admission rule).
- **`assets.AssetStore.pump(limit: PumpLimit) -> PumpReport` & `AssetStore.finish_loading() -> PumpReport`:**
  - `PumpLimit { time_ns: core.Limit, items: core.Limit, bytes: core.Limit, max_pipeline_probes: u32, allow_oversized_first: bool }`.
  - **Unconditional strict zero:** If `limit.time_ns.is_zero() || limit.items.is_zero() || limit.bytes.is_zero()`, `pump` returns immediately with **zero** `AssetLoader` or `Render` calls, **regardless of `allow_oversized_first`**!
  - **Pre-admission & separate counters:** Before uploading `s.arrived.front()`, verify `uploaded_bytes + item_est_bytes <= limit.bytes` (admitting a single oversized item alone only when `uploaded_items == 0 && allow_oversized_first` and `limit.bytes` is positive). `PumpReport` separates `copied_bytes`, `uploaded_bytes`, `uploaded_items`, `pipelines_stepped`, `pipelines_pending`, and `hit_limit`.
  - **Bounded pipeline cursor & explicit blocking drain:** `AssetStore.prepare` advances a round-robin cursor across open batches/uses and stops after `max_pipeline_probes` (counting both `.Pending` and implied probes). `AssetStore.pump` **never** calls blocking `platform.Render.finish_pipelines()`. Callers in tests, boot screens, or tools that genuinely want a blocking drain call **`AssetStore.finish_loading() -> PumpReport`** (uploads everything ready and waits for `finish_pipelines()`), replacing the old implicit `pump(0.0, 0)` behavior across the 4 non-test call sites and test suites.

#### Unified Telemetry (`CHAN_JOBS = 8u16`, `KINDS = 64`)

- Add `pub const CHAN_JOBS: u16 = 8u16` in [packages/platform/src/telemetry.blood](../../packages/platform/src/telemetry.blood) (channel `31` remains `CHAN_TIMELINE`).
- Update [packages/observe/src/perf.blood](../../packages/observe/src/perf.blood): add `"jobs"` to `CHANNELS`, populate `span_names(8)` and `metric_names(8)` (`:21-44`), widen default `Channels.mask` (`:49`) and `ENGINE` (`:113`) from `0xffu64` to `0x1ffu64`, and update `bad_channel` (`:117`).
- Widen **both** `KINDS = 64u64` AND the literal `[platform.SpanSample; 64]` / `[platform.CounterSample; 64]` arrays and initializers in [packages/runner/src/telemetry.blood:33-46](../../packages/runner_core/src/telemetry.blood#L33-L46) (dev-runner-only memory trade-off: ~2× per `PerfTick`, ~15 MiB extra over 36,000 replay ticks), and add a dedicated `Phase.Frame` telemetry flush so presentation commit samples never suppress `Draw` or overwrite `draw_heap_allocs`.
- **Fixed spans (6):** `jobs.commit_total`, `jobs.assets`, `jobs.nav`, `jobs.scene`, `jobs.transfer`, `jobs.custom` (`EffortView` retains all 16 stages by name).
- **Fixed stable counters (8):** `budget_ms`, `spent_ms`, `overrun_ms`, `upload_kib`, `deferred_stages`, `starved_grants`, `queued_jobs`, `stale_drops`.

---

### Layer 3: Ring 0 Enforcement, Reference Steppers & Bounded Async Lane Contract

#### 3A. `sausage check` Ring 0 & `sim/` Determinism Guard

- Extend `sausage check` (coordinating with ADR 0099 Slice 3) and engine workspace tests to reject:
  1. Any reference to `std.perf` or `std.sync` in **production sources** of engine Ring 0 packages (`core`, `world`, `time`, `geo`, `nav`, `nav_bake`, `jobs`) and consumer `sim/` packages (exempting `*_tests.blood` / `*_spec.blood` so existing `packages/nav/src/bench*_tests.blood` benchmarks remain valid).
  2. Any dependency on `effort` (or future transfer packages) from Ring 0 or `sim/`.

#### 3B. Reference Steppable Integrations (Slice 3)

Keep `nav` and `scene_physics` free of mandatory dependencies on `packages/jobs` (per [ADR 0074](0074-core-and-optional-modules.md) Rule C) by exposing pure cursor steppers taking plain `u32` limits:

1. **Resumable A* (`packages/nav`, checkpoint-safe):**
   - Persist only **`PathCursor`** (`start`, `goal`, `profile`, which mesh it is on, `nodes_taken: u32`, `max_nodes: u32`, and the way when it has one) in `GameState`, never the search itself. **Never** call `QueryScratch.clear()` on an active search!
   - Draw working `QueryScratch` instances from a small reusable pool (e.g., 4–8 scratches in `GameShow` or transient state, clearing only *idle* scratches). If a `PathCursor` resumes after a checkpoint/reload restore without its warm scratch, it deterministically replays A* for exactly `nodes_taken` expansions to restore the exact frontier before advancing—preserving identical completion ticks with zero megabyte checkpoint bloat.
   - **Any change of the mesh starts the search over, and the third change under it ends it** with the way to the nearest place it has reached, as `.Partial`. *Decided by the user on 2026-12-26, in place of `OnMeshChange { FinishThenValidate | AbortStale }`.* The reason: a cursor gets its search back after a load by taking the same nodes again, and after an edit these cost something else. So with `FinishThenValidate`, a run with a save and load in it could end in another tick or with another way than one without. Now both are the same. Bound corridor reconstruction via `QueryScratch.max_corridor`.
2. **Staged Scene Physics Spawning (`packages/scene_physics`):**
   - `SceneSpawnStepper` runs in four explicit phases: (1) pure validation `plan_pure(...)` (no physics mutations), (2) budgeted collider creation (`add_convex_hull`/`add_triangle_mesh`), (3) budgeted body creation (`add_bodies` with **`layer = 0` and `mask = 0`**, and `.Kinematic` for dynamic/upright bodies, `.Fixed` for static bodies—preventing live contacts, gravity drops, or sensor queries before commit), and (4) atomic `commit()` switching motion/layers via one `change_bodies` call and swapping `ScenePhysics`.
   - `SceneSpawnStepper` owns every collider and body it created; `cancel()` removes BOTH (`remove_bodies` + `remove_colliders`, matching [bodies.blood:218, 249](../../packages/scene_physics/src/bodies.blood#L218-L249)). For worlds where `remove_bodies` waking existing neighbors is unacceptable, staged spawning is explicitly restricted to loading / inactive-world boundaries. Inside a `JobQueue`, `Started` state guarantees `cancel` delivers one final step so `SceneSpawnStepper` always runs its effectful cleanup.
3. **Procedural Generation & Staggered AI Proofs:**
   - Deterministic Ring 0 procedural chunk cursor in `JobQueue<ChunkJob>` + staggered `Cadence` 200-agent AI update proof.

#### 3C. Contract for Future HTTP/S Transfers (Dedicated Follow-Up ADR)

To avoid overlapping [ADR 0089](0089-content-packs-vfs-and-streaming.md) Slice 4 (`packages/content` / `content.Delivery`) while specifying how downloads and uploads fit Sausage's effort model, the follow-up HTTP/S Transfer ADR **must** implement these invariants over `packages/effort`:

1. **Aggregate lane governance:** Obey `effort.TransferLaneBudget` (`recv_bps`, `send_bps`, `max_concurrent`, `max_ready_bytes`) as **aggregate** caps across all active handles (dividing/token-bucketing across concurrency; clamping HTTP/2+ stream windows so paused handles cannot exceed `max_ready_bytes`), separating `core.Limit.Zero` (paused) from `core.Limit.Unlimited`.
2. **Download + upload lifecycle:** Bounded upload sources, retry policy for side-effecting methods, streaming `.part` files with `If-Range` resume, per-file staging locks for multi-copy safety (matching `storage.c`), and verified pack handoff to ADR 0089's content coordinator (preserving frozen multiplayer `VfsGeneration`s).
3. **Hardened trust boundary & bounded shutdown:** Single URL parser, canonical HTTPS origins + port/IP-literal/private-IP checks at connection time, explicit proxy policy (never silently reading env vars), manual redirect reauthorization without forwarding credentials or upload bodies, mandatory SHA-256 verification for `content` artifacts, async DNS, wakeable non-blocking teardown (`close() < 100 ms`), and dev-only chaos/host packages (`*_lab`/`*_dev`) excluded in [build.blood:87](../../packages/cli/src/build.blood#L87) and wired into `modules.blood` with a trusted dev-host config source.
4. **Replay & side-effect isolation:** Record one ordered bounded batch per tick under a reserved `platform.ENGINE_KEYS` slot referencing large artifacts by `(id, sha256, bytes)` (48 bytes, fitting `MOST_TICK_BYTES = 64 KiB`), deduplicating across `Takeover`, never storing secrets or multi-MB blobs in takes, and suppressing network side effects during `SAUSAGE_RUN_KEPT`, `SAUSAGE_RUN_TAKEOVER`, and `SAUSAGE_RUN_UNDONE` ([sausage_api.h:65-72](../../packages/guest/csrc/sausage_api.h#L65-L72)).

#### 3D. Host-Owned Multi-Frame Compute Offload (Slice 4 — Own Compute Gate)

- **Ring / Module / Reload tiers:** Ring 1 service (`packages/nav_bake` or `packages/effort_compute`, Optional) + Ring 2 worker pool (Optional, Reload Tier: none — lives in host; game holds only opaque request IDs in `GameShow`).
- **Scope & cancellation:** Runs only host-linked engine code (`nav_bake` first; never `game/` cdylib closures), obeys `EffortProfile.compute_workers`, checks cancellation between tiles **and** between assembly/validation/zone phases (`from_tiles`, `check_mesh`, `set_zone`, [bake.blood:141-148](../../packages/nav_bake/src/bake.blood#L141-L148)), bounds ready memory, and commits via loading boundary or `Keeper`-recorded completion (never inline fallback on a missed gameplay tick). Ships with a deterministic `SyncNavBaker` layer for `sausage dev` and tests.
- **Dedicated Compute Gate (independent of ADR 0099's pack-loader gate):** Before enabling worker threads by default in Slice 4, `examples/compute_gate` must pass on **Linux, Windows, and Steam Deck** on Blood 0.0.23+: (1) RSS growth `< 16 MiB` over 500 sustained `nav_bake` cycles (watching Blood allocator issues #2670 / #2687), (2) cancellation acknowledgement within 1 tile/phase + `< 5 ms` close drain (measured separately from in-flight worker completion and final thread join), (3) zero traps on 10,000 fuzzed inputs + ASan/TSan, and (4) `p99` main-thread commit `<= 2.0 ms` under `Gameplay` mode while baking concurrently.

### Compliance with `AGENTS.md` Hard Invariants

1. **Zero game-specific concepts:** Zero game-specific concepts anywhere in `packages/`.
2. **Three-Ring Capability Isolation:** `core.Limit` and `packages/jobs` are Ring 0 (`caps: []`, zero `needs`, zero `std.sync`, zero `std.perf` in production code); `packages/effort` is Ring 1 (zero `allow_ffi`); Slice 4's worker backend is Ring 2. `AGENTS.md` and `docs/ARCHITECTURE.md` ring lists are updated in each slice that adds a package.
3. **Postel's Law:** `Cadence.every`, `EffortProfile.from_toml`, and `EffortProfile.check` emit structured `core.Diagnostic` (`code`, `path`/`field`, `expected`, `actual`, `did_you_mean`, `fix`).
4. **Zero-allocation steady state:** `JobQueue` (submit, coalesce, pump, begin/end step, take, cancel, close_scope, advance_aging — before and after `bind.Pack` + `ensure_room()`) and `EffortFrame` (`begin_frame`, `enter`, `leave`, `end_frame`) are guarded with `@budget(max_heap_allocs: 0)` in private test wrappers.
5. **Dual-parity authoring:** `EffortProfile` maps cleanly between typed Blood structs and TOML (`from_toml` / `to_toml` parity tests).
6. **Observability built in:** `JobQueueView`, `EffortView` (JSON + text), and `platform.CHAN_JOBS` wired into F9 Perf HUD and `perf_summary.json`.
7. **Ship vs. Dev isolation:** `sausage_game_frame` glue and dev chaos probes never link into `app/`.
8. **Scripts in Bun TS:** Any future build-dep or tooling script stays Bun TypeScript.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1. `core.Limit`, Ring 0 jobs kit & purity guard ([as built](#slice-1)) | `packages/core/src/limit.blood` (`core.Limit`), `packages/jobs/` (`WorkBudget`, `JobId`, `ScopeToken`, `JobQueue<J>`, `Cadence`, `JobQueueView`), `workspace.blood`, `AGENTS.md`, `docs/ARCHITECTURE.md`, `sausage check` Ring 0/`sim` production-source guard (`std.perf`/`std.sync`/`effort`) | — | `blood test packages/core packages/jobs`: compiles on Blood 0.0.19 with `J: std.Storable`, pure Ring 0 and effectful Ring 1 closures + `begin_step`/`end_step` (including `?` failure recovery); deterministic order across seeds; `Critical` never preempted by aged `Background`; `Started` job always receives final cancelled step and is never evicted/overwritten; `close_scope` → reopen same slot → `end_step` of old running job does not corrupt new scope; backward-shift coalescing churn test; `@budget(max_heap_allocs: 0)` passes before AND after `bind.Pack` + `ensure_room()`; generation wrap near `u32::MAX` does not trap; `sausage check` rejects `std.perf`/`effort` in `sim/` while allowing `packages/nav/src/bench*_tests.blood` | built |
| 2. Presentation `EffortFrame`, `pump`/`poll` replacement, & `CHAN_JOBS` ([as built](#slice-2)) | `packages/effort/` (`EffortGovernor`, `EffortFrame`, `EffortProfile` + TOML parity, `TransferLaneBudget`, `EffortView`), `packages/platform/src/asset_loader.blood` (`poll(max_items, max_bytes, allow_oversized_first)`), `packages/platform/src/telemetry.blood` (`CHAN_JOBS`), `packages/sdl3/csrc/loader.c`, `loader.h`, `packages/sdl3/src/ffi.blood`, `loader.blood`, `packages/assets/src/sync_loader.blood`, `store.blood` (`PumpLimit`, `PumpReport`, `pump`, `finish_loading`), `packages/guest/csrc/sausage_api.h`, `packages/guest/src/layers.blood`, `packages/runner/src/assets.blood`, `exports.blood`, `frame.blood`, `scrub.blood`, `replay.blood`, `telemetry.blood` (`KINDS = 64` + 64-element arrays + `Phase.Frame`), `packages/host/csrc/image.c`, `raw.blood`, `session.blood`, `packages/cli/src/project.blood`, `glue.blood` (`[targets] frame`), `packages/observe/src/perf.blood` (`0x1ff`, `jobs`, span/metric names), caller migrations (`games/ragball`, `examples/render_proof`, test layers), `AGENTS.md`, `docs/ARCHITECTURE.md` | Slice 1 | `blood test packages/effort packages/assets packages/observe packages/runner packages/sdl3` + `ragball` tests: `pump(Zero)` and `AtMost(0)` perform 0 loader/render calls even with `allow_oversized_first = true`; `finish_loading()` drains and waits for pipelines; native pre-admission leaves oversized items intact in `ready`; 4-tick catch-up frame under `Wall` gets 1 (shrunk) presentation budget; at most 1 starved stage forced per frame and gone stages reset in `end_frame`; `@budget(max_heap_allocs: 0)` per `EffortFrame`; 33, 53, 64, and 65 distinct metrics tested across `render` + `net` + `jobs` under `--perf all`; `sausage dev` live recording (varied frame groupings), DVR scrub, `Takeover`, and headless replay commit identical assets/cues on identical ticks under `CountOnly` | built |
| 3a. Reference steppers & guide ([as built](#slice-3)) | `packages/nav/` (`PathCursor`, `ScratchPool`), `packages/scene_physics/` (`SceneSpawnStepper` with staging and rollback of colliders and bodies, `plan_pure`), procedural-gen cursor + 200-agent staggered AI tests, `sausage guide jobs` in `packages/cli/`, `[targets] rules` in `sausage.toml` | Slice 1 | `PathCursor` matches single-shot A* bit-for-bit for any quantum, survives a save and load anywhere with the same way in the same tick, also with edits of the mesh in the middle, and ends at the third edit; `SceneSpawnStepper` produces zero pre-commit contacts/queries/movement and leaks 0 bodies/colliders on cancel (including via `JobQueue.close_scope`); 200 agents and ground made in steps are the same to the last bit with loads in between | built |
| 3b. All of it in one game ([as built](#slice-3b)) | The yard of `examples/sandbox_scene`: it loads pictures and sounds, spawns a scene, lets 200 agents think and makes ground, all at once | Slices 2, 3a | Identical `GameState` hashes across synthetic wall clocks, a replay, a reload in the middle and the timeline | built |
| 3b-2. And within a frame's budget ([as built](#slice-3b-2)) | `packages/sdl3/csrc`: `gpu.c`, `loader.c` | Slice 3b | `p99` presentation commit `<= 2.0 ms` under `Gameplay` mode in that game. Measured: it holds for pictures of up to 512x512, and only just at 1024x1024 (1.6 to 2.1 ms) | built |
| 4. Host-owned compute offload (`nav_bake`) | Typed Ring 1 `NavBakeOffload` service + `SyncNavBaker` + Ring 2 Blood-thread worker pool, `examples/compute_gate`, `compat/checks.toml` | Slice 2, Blood 0.0.23+, Question 5 answered | `compute_gate` passes on Linux, Windows, and Steam Deck: `< 16 MiB` RSS growth over 500 bakes, cancel across tile/assembly/validation phases + `< 5 ms` close drain, 0 traps on 10,000 fuzzed inputs + ASan/TSan, and `p99` main-thread commit `<= 2.0 ms` under `Gameplay` mode | undecided |

## Alternatives considered

- **Stackful fibers (Naughty Dog / cooperative coroutines):** Suspended call stacks cannot serialize into `core.HotState`, `bind.Pack`, DVR, or saves; fixed stacks risk overflow or RAM waste; and Blood's second-class closures + linear ownership conflict with arbitrary mid-stack yields.
- **Global background thread pool running `game/` closures (Godot / Bevy style):** Crashes `sausage dev` on cdylib swap (proven in ADR 0099), cannot hold second-class closures, and breaks deterministic replay if `sim/` polls wall-clock completions.
- **Bundle HTTP/S downloads & uploads (`packages/transfer` + `libcurl`) inside ADR 0100:** Overlaps [ADR 0089](0089-content-packs-vfs-and-streaming.md) Slice 4 (`packages/content`), requires its own TLS/CA/Range/upload/redirect/proxy security design (curl dropped Secure Transport in 8.15.0 and Linux has no OS TLS API), and would block Slices 1–3 behind unrelated native-dependency decisions. Keeping `TransferLaneBudget` and the determinism/trust laws here lets the dedicated HTTP/S ADR stay cohesive.
- **Run `nav_bake` incrementally on the main thread (Slice 3):** Rejected after release-build measurements on a 128 m / 600-box scene showed single tiles taking 14–56 ms and `NavMesh.from_tiles` taking 89–117 ms—exceeding a 16.6 ms frame budget even at 1 tile/frame.
- **Use `world.Pool<JobSlot<J>>` inside generic `JobQueue<J>`:** Rejected after compiling on Blood 0.0.19 showed generic `Pool.new` requires `Discard` (breaking generic `Json`/`Pack` derivation even though concrete `Pool` types serialize cleanly in [world_tests.blood:81-105](../../packages/world/src/world_tests.blood#L81-L105)), `Pool.remove` can trap on `u32` generation wrap, and intrusive lanes need direct slot links anyway. Plain `Vec<JobSlot<J>>` with `Option<J>` compiles cleanly, stays `HotState`-safe, and guarantees O(1) eager unlink.
- **Dynamic slack-to-VSync budgeting (`16.67 ms - elapsed`):** Breaks on 40 Hz handhelds, 120/144 Hz monitors, VRR, and VSync blocking in `begin_screen()`. Same-frame shrink-on-overrun over explicit `target_hz` is hardware-agnostic.

## Limits & risks

- **Pre-mortem — Simulation accidentally consumes wall-clock timing:** A developer passes `EffortFrame` remaining microseconds as integer units into a `sim/` `JobQueue`, breaking `sausage loop` and `netcode` determinism. *Mitigation:* `sausage check` bans `std.perf` and `effort` from `sim/` and Ring 0 production sources; `EffortGovernor` is forbidden in `GameState`; Slice 3b includes a cross-clock determinism test asserting identical `GameState` hashes under varied synthetic clocks.
- **Pre-mortem — Single oversized GPU upload overruns `EffortFrame`:** A 16 MB texture cannot be split mid-upload, so `allow_oversized_first` (when `bytes` is positive) can still spike one frame. *Mitigation:* `AssetStore.pump` admits at most one oversized item only when `uploaded_items == 0`, records `overrun_ms` in `CHAN_JOBS`, and relies on [ADR 0097](0097-gpu-compressed-pictures.md) compressed textures to shrink individual upload sizes.
- **Pre-mortem — Unclaimed `Done` or `Failed` jobs exhaust `JobQueue` capacity:** Callers forget to call `take(id)` or `ack_failed(id)`, silently filling `room`. *Mitigation:* `JobQueueView` exposes `done_unclaimed` and `failed_unclaimed`, `close_scope` reclaims all terminal jobs for that scope, and `discard_terminal()` sweeps both in one call.
- **Pre-mortem — Post-reload `Vec` reallocation breaks zero-alloc budget:** `bind.Pack` deserialization drops spare `Vec` capacity. *Mitigation:* `JobQueue.ensure_room()` re-reserves capacity explicitly on load/reload, verified by `@budget(max_heap_allocs: 0)` tests run *after* a `bind.Pack` round-trip.
- **Scale limits:**
  - *Small game (`fireflies`, `ragball`):* Pays zero cost—neither `jobs` nor `effort` is linked unless added to `package.blood` (only the tiny `core.Limit` enum lives in `core`).
  - *Large game (10,000+ queued jobs):* Intrusive 4-lane links + O(1) `age_tick` keep `submit`, `pick_next`, `advance_aging`, and `cancel` O(1); `close_scope` is O(k) in the cancelled scope's jobs only; backward-shift coalescing table stays O(1) average with zero tombstones at `>= 2 × room`.
- **Thin evidence:** Mode defaults (`1.5 ms`, `2 MiB`, `50%..80%` shrink window) are engineering starting points, not yet tuned on a Steam Deck under live 60 Hz play. Slice 2/3b and Slice 4 benchmarks will record measured p50/p95/p99 numbers under `As built`.

## As built

### Slice 1

Built on Blood 0.0.23, after [ADR 0099](0099-one-reader-of-packs.md) and slice 1 of [ADR 0101](0101-hot-state-save-and-load.md). So the new types derive only `std.Json` and `core.HotState`, and where this ADR says `bind.Pack`, the tests save and load with `HotState`, and with JSON too. `packages/jobs` depends on `core` alone, as it needs nothing of `world`.

**Other than planned:**

- **`end_step` takes the budget too:** `q.end_step(move step, budget, out)`. Without it the queue cannot see that a step spent nothing.
- **There is no `CoalesceTableFull`,** as the table has at least twice as many places as the queue. It is a `Vec<u32>` of places. A parked job is not in it, but found through the one it waits for. The hash is our own, since the table is saved.
- **`open_scope` answers `Result<ScopeToken, FullReason>`,** and `ensure_room` an `Option<core.Diagnostic>`: it looks through the whole queue, and starts a broken one anew (`jobs.broken_queue`) where it would trap later. `problem()` is the same without a change.
- **`superseded` is not a field,** but follows from `successor`. To the outside, a parked job is `Pending` and one that yielded is `Started`.
- **As the default of a field,** Blood wants all three arguments: `jobs.JobQueue.new_with_root(64u32, 8u32, 60u32)`.
- **More than planned:** `Limit.left` and `fits`, `WorkBudget.units_left`, `JobQueue.progress`, `is_idle`, `used` and `room`, `JobTotals`, `SubmitOut.id`, and `FullReason.problem` for a diagnostic.

**Where this ADR said nothing,** we chose:

- A key counts within its scope.
- Waiting lifts a job by one priority in `ticks_per_rank` calls of `advance_aging`: 60 unless told otherwise, and 0 for never.
- A job that has begun rises to the priority of a more urgent one with its key that waits for it. Else jobs in between would hold up the urgent one.
- `DropDuplicate` does not count a job that was cancelled and only has its last step left. The new one waits for it, or its work would be lost.
- After its last step a cancelled job is gone, whatever it returned. One that is cancelled during a step, and is not at its end, gets one more.
- Closing the root scope ends its jobs and opens a new root at once, so `root_scope()` is always open. Ask for it again after that.
- `EvictBackground` drops the job that has waited longest and never began. It walks past those that have begun, so it is not O(1) with many of them.
- A job that a reload could not read, as its type has changed, ends as `Failed(CODE_LOST)`. All others go on.

**The guard** is [rules.blood](../../packages/cli/src/rules.blood), with `check.rules_clock` and `check.rules_effort`. It reads words of code and not types, so it stops mistakes and not somebody who hides a clock. It skips comments and texts, but not the code in `"${..}"`; it knows `Atomic`, `Mutex` and `Shared` without `std.sync`; and it goes on to the game's own packages that `sim/` depends on. In the engine's folder `sausage check` looks at Ring 0. `games/ragball`, `examples/fireflies`, `examples/sandbox_nav`, `examples/sandbox_scene` and the game of `dev_proof` pass unchanged, and nothing had to be mended. 

**`[targets] rules` in `sausage.toml`** (2026-12-26, accepted by the user) names the packages with the rules when they are not in `sim/`, by name or by folder: `rules = ["cards", "code/dice"]`. `sim/` counts whatever is named beside it, as the determinism law is about it. A package that is not there is refused (`check.no_rules_package`). A game with neither gets one line of advice from `sausage check` (`check.no_rules`), which `rules = []` ends. A consumer migration verified that rule packages stayed deterministic while its loading indicator could read the clock outside the rules.

**Tested** against a plain list of jobs that finds everything by looking through all of it: after each of 1.4 million random calls, from 100 seeds, both must agree in every answer, and `problem()` must find nothing. The random calls include loads, by both formats. Saved states were damaged at random: each is told as broken or works, and none traps. That found one bug, an id with a place but no generation. The heap budget of 0 holds for submit, coalesce, pump, steps, take, cancel, closing scopes and aging, before and after a load.

We broke the queue on purpose in 11 ways and the guard in 5, and each time at least one test failed. One of them only the plain list found: a job that rises to another lane and keeps its age.

**Not checked:** macOS and Windows, and what a step costs in time.

### Slice 2

Built on Blood 0.0.23. `packages/effort` is in Ring 1, says `caps: []`, and depends on `core`, `platform` and `toml`. No old form stays: `pump(budget_ms, max_uploads)`, `poll(max_items)`, `POLL_BYTES` and `sausage_sdl_loader_next` are gone. `SAUSAGE_API_VERSION` is 39. A library with the table of before is refused as `hot.wrong_table`, which a test now shows, and the old game goes on.

**`frame` in `[targets]`** names a function such as `commit(state, mut show, clock, active_us)`. **Under `sausage dev` it is the end of every tick, and not once for each picture.** It gets `CountOnly` and 0. So a tick does the same whoever runs it: live with four ticks for one picture, on the timeline, in a loop, in the first tick of new code and in a replay. It works on the show, so `show` must be set as well, and `sausage check` says so. The program that ships calls the function itself, once for each picture, with `Wall`. The library exports it as `sausage_game_frame`, which is optional, so `HOT_ABI` stays.

**A new instance no longer gets the files that the one before had asked for.** The first run of a replay differed from its recording. A replay plays one tick before it goes to the start of the take, and what that tick had asked for came among the first files of the new show. The fault is older than this slice. `host.Outside` has two more calls for it, `begin` and `settle`. When a build is refused, the old one still gets its files.

**Other than planned:**

- **A stage is a `Stage`,** `effort.ASSETS` or one that `governor.stage("terrain")` gives, and not a number. There are 16 at most, with the engine's four.
- **Who waited too long gets the rest of the budget,** and may take one thing that is too large. Only when nothing is left does it get one item and the time of the floor. The plan gave it one item always, which is less than a stage that did not wait.
- **`starve_after` is in the profile:** 8 frames for `Gameplay`, 4 for `Menu`, 1 for `Loading`, 30 for `Background`.
- **`enter` takes an `EffortCap`,** for a stage that is to have less than what is left.
- **A pump with a limit of time and none of bytes copies at most 4 MiB** out of the loader, as `poll` did before.
- **`PumpReport` also has `in_flight`,** and `AssetStore.wants_pump()` is what `enter` asks for. `finish_loading` returns while a batch waits for a pack that is not there, and does not wait for files that a thread still reads.
- **`packages/effort` does not depend on `packages/jobs`.** The game says `f.note_queue(queued, stale)`.
- **`EffortGovernor.new()` takes nothing,** as Blood refuses a call that leaves out arguments as the default of a field. `for_mode(mode, cores)` takes both.

**On the timeline** the show does not go back with the state. A game that loads while it plays has to follow the state after `on_rewind`, and calls `effort.restart()` there. `follow` in [loads.blood](../../examples/dev_proof/src/loads.blood) does so.

**Tested:** `packages/effort` with a clock that the tests set, and all points of the row above. A new part of `dev_proof`, `--loads`, plays a game that loads 10 pictures every 40 ticks. It compares each tick live, in three passes of a loop, under new code, and in a take that is replayed without a GPU. We broke the code on purpose in 12 ways: in the store, the loader, the runner, the host and the governor. A test failed for 11 of them at once. The other one, a stage that comes twice in a frame and is favoured twice, had no test and has one now.

**Measured** with `render_proof --scope-bench`, which now also loads a scene with 200 pictures of 512x512, five times in each run. One `pump` for each frame, in ms, on an RTX 3070, with the lock of the GPU held. Other work kept the machine busy (load 14 to 26), so these are the medians of 9 runs of the old code and 5 of the new.

| 200 pictures | median | p99 |
|---|---|---|
| before, `pump(2.0f32, 8u32)` | 2.7 | 8.5 |
| after, the same limits | 2.6 | 8.3 |
| after, as `effort` has it for `Gameplay` | 2.0 | 6.4 |
| all decoded before the first `pump`: before | 2.8 | 10.5 |
| the same, after | 2.9 | 10.5 |
| the same, as `effort` has it for `Gameplay` | 2.1 | 9.7 |

So the new limits cost nothing that can be measured, and the budget of a frame makes loading gentler. It is no hard bound: one picture is not divided, so a pump can still take longer than its 1.5 ms. [Slice 3b](#slice-3b) found that the size of a picture is the smaller part of this. The benchmark itself had to be mended first. It waited for a loader that reads nothing, and has not come to an end since a thread waits for room with a picture that does not fit.

**Not checked:** macOS and Windows, a Steam Deck, and a game that ships with `Wall` for longer than a benchmark. The numbers of the profiles are still a first guess.

### Slice 3

**3a is built** (2026-12-26, Blood 0.0.23), before slice 2, as it needs nothing of it. All parts together are [slice 3b](#slice-3b).

**`nav.PathCursor`** ([cursor.blood](../../packages/nav/src/cursor.blood)): `begin`, then `step(mesh, mut pool, quantum)` until `state()` is `.Ended(..)`, with what `find_corridor` answers. `way` is then a `NavCorridor`.

- **It is larger than ~64 bytes,** as it has the profile and the way in it.
- **Why the third change ends it.** We counted searches that take as long as the mean time from one change to the next: with 3 starts, 75 of 100 come to their end, and 94 when they take half as long. A fourth start would make 84 out of 75, for a third more waiting. In its last start the cursor notes the best way so far after each step, as nobody could work it out once the mesh has changed. It is cut to what still holds on the new mesh.
- **`NavVersion` is not enough** to know a mesh by. After a rewind, two different edits can have the same version. So `NavMesh` has `trail`, a hash of what it was made of and of each change since.
- **The pool changes how long a tick takes, and nothing else.** A search that lost its place in it is done again, and counts the same units. So searches should be under way one after another, or each step does the whole search again: `PoolStats.redone` counts this.
- **Only `NavMesh`.** `NavGrid`, `LayeredNavGrid` and `HpaGraph` have searches of their own.
- **What it costs:** about 4 µs a node. On a mesh of 5,710 polygons, with a search of 630 nodes, a step of 16 nodes took 0.06 ms (p95 0.07), of 64 0.25 ms (0.26), and of 256 0.82 ms (0.86). All of it in steps of 64 takes about 1 % longer than the 2.5 ms in one go. A step of 64 with a load before it, near the end of the search, took 1.35 ms (1.51). On one Linux desktop, with `-O3`.

**`scene_physics.SceneSpawnStepper`** ([spawn.blood](../../packages/scene_physics/src/spawn.blood)): `begin`, then `step(now, models, bodies)` until `is_ready()`, and `commit`, or `cancel` at any point. Also `forget_bodies`, for a state that is loaded into a world without its bodies.

- **Two limits and not one,** as the collider of a model costs far more than a body. Bodies go to physics in batches of 64.
- **`mask = 0` was not enough.** `Physics.cast` asks only for the layer of a body, so waiting bodies have `layer = 0` too. `overlap_sphere` looked at neither, and now skips bodies whose layer is 0 ([jolt_shim.cpp](../../packages/jolt/csrc/jolt_shim.cpp)).
- **`plan_pure` needs no service at all.** It notes which models are wanted, and they are read when their colliders are made. So `take` now tells what is wrong with a model after all that is wrong with the plan.
- **A loose body with a mass of 0 is refused in `begin`,** as physics would refuse it only at `commit`.
- **Areas are made at `commit`,** as tags may have been registered in between.
- **`commit` takes away what the `ScenePhysics` had,** and no speeds are carried over. For an edit of the scene that is played there is `take`.

**`Cadence.new()`** is new, for the default of a field: every tick.

**Tested:**

- The cursor against `find_corridor` in one go, for any quantum; with doors, zones, links and tiles that change, against a plain rule that keeps its search; with loads at random places by both formats, and pools of any size.
- The stepper against `take`, with loads in between, and taken back at any point: nothing is left, also through `JobQueue.close_scope`. With real physics, in the house of `examples/sandbox_scene`, a running world with a waiting house in it is the same to the last bit as one without. After `commit` it stays within 2 cm of what `take` makes, for 120 ticks.
- 200 bodies that think in turns and share one budget of nodes, and ground that is made in steps as somebody walks: with loads in between they are the same to the last bit. The tick of the bodies allocates nothing, also after a load.
- We broke the cursor on purpose in 14 ways, the stepper in 15, and the filter in physics, the bodies and the ground in one each. Each time at least one test failed.

**What a spawn costs** (measured with slice 3b), in ms, median and p99 of 40 scenes that each take the place of one of the same size. One body in ten is loose, and all are boxes.

| bodies | `take`, all in one go | `begin` | `step` of 64 bodies | `commit` |
|---|---|---|---|---|
| 100 | 0.26, 0.28 | 0.01, 0.02 | 0.15, 0.17 | 0.04, 0.06 |
| 224 | 0.58, 0.59 | 0.02, 0.03 | 0.13, 0.14 | 0.12, 0.13 |
| 500 | 1.26, 1.28 | 0.05, 0.08 | 0.10, 0.13 | 0.31, 0.33 |
| 1,000 | 2.18, 2.30 | 0.10, 0.16 | 0.05, 0.09 | 0.68, 0.82 |

So `commit` is not divided and grows with the scene, by about 0.7 µs a body.

**Fixed bodies that come over many ticks** do make physics put its tree in order in each of them, as `made >= 32` or a fixed body in a batch asks for `OptimizeBroadPhase`. It costs little: with 200, 800 and 1,600 bodies there and 8 fixed ones more in each tick, a step takes 0.04, 0.08 and 0.09 ms longer (0.17, 0.19 and 0.22 instead of 0.13, 0.11 and 0.13). Nothing was changed.

**Not checked:** macOS and Windows.

### Slice 3b

**Built** (2026-12-26). One game does all of it at once, and its state is the same whatever the clock does. **The 2.0 ms did not hold then, for no size of picture.** That became a row of its own, [3b-2](#slice-3b-2).

**The game** is the yard behind the house of `examples/sandbox_scene`. `sausage request yard 40` or a button opens it. While somebody plays in the house:

- **A scene in steps:** every 40 ticks a new lot of 224 things, all with bodies, 128 of them loose, and one model. `SceneSpawnStepper` makes 24 bodies a tick, and the lot takes the place of the one before.
- **200 walkers** think in turns, 20 in each tick, and share 24 nodes a tick for their ways. The `ScratchPool` is in the show.
- **Ground** in pieces of 16x16 heights from a `JobQueue`, 5 rows a tick, around a point that goes about the yard. What it leaves behind is cancelled.
- **The show** loads the 12 pictures, the bell and the meshes of each lot, and paints each new piece of ground as a picture of 16x16, all under one `EffortFrame`.

We chose these numbers. 12 pictures every two thirds of a second are more than most games load while they are played, and 224 bodies are few.

**What is heard goes by the state.** At first the bell of a lot rang when its file had come. `GameState` was the same then too, but `sausage dev` told that the first pass of a loop was not as live, since it compares what was played as well. Now it rings when the state says that the lot is there, and after a reload or a jump on the timeline the show calls `finish_loading` once.

**The hashes** are in [yard_tests.blood](../../examples/sandbox_scene/tests/src/yard_tests.blood): one of all of `GameState` and one of physics, after each of 260 ticks. Six made-up clocks play it: as `sausage dev` does, 144 pictures a second, 60, 20 with no time left in any, pictures of 2 to 120 ms at random, and no picture at all. The first is what the others are held against. Each of those has a reload in the middle, where the scene, a search and a piece of ground are all half done; at its end it goes back to that tick and plays on with the next clock. The first goes back there too. All hashes are the same. The test also fails when two of the six loaded at the same times. We broke the game on purpose in 6 ways, such as ground that goes by what the show has loaded, and a reload that forgets the search. The test failed each time.

[yard_proof.ts](../../examples/sandbox_scene/tools/yard_proof.ts) does it with the real `sausage dev`: three passes of a loop against live, three more under new code, the timeline there and back, and a take that is replayed with no window and no GPU. The replay compares 60 of its 180 ticks, the first 36 and then every sixth, as a state this large (2.5 MB as JSON) is not kept for all.

### Slice 3b-2

**Built** (2026-12-26). What is uploaded goes through one transfer buffer of 8 MiB that is kept, and the loader frees large pictures on its own threads. **The 2.0 ms now hold in the yard for pictures of up to 512x512. At 1024x1024 they hold only just:** the p99 was 1.6 to 2.1 ms in five runs, and above 2.0 in one of them. Larger ones were not played there. One of 2048x2048 still takes 6 ms by itself.

**The time** is that of `game.commit` in ms, with [yard_times.ts](../../examples/sandbox_scene/tools/yard_times.ts): the program as it ships, 10 s for each size, 60 pictures a second, in the frames in which it loaded or painted something. On an RTX 3070 and Linux, with the lock of the GPU held and 2 to 3 of the 32 threads busy, one run of each, three minutes apart.

| 12 pictures of | before: median | p99 | over 2 ms | now: median | p99 | over 2 ms |
|---|---|---|---|---|---|---|
| 64x64 | 3.3 | 9.8 | 140 of 196 | 0.09 | 1.2 | 0 of 123 |
| 128x128 | 3.3 | 10.0 | 130 of 188 | 0.10 | 1.3 | 0 of 124 |
| 256x256 | 3.3 | 9.7 | 145 of 194 | 0.10 | 1.3 | 1 of 124 |
| 512x512 | 3.5 | 7.1 | 146 of 213 | 0.22 | 1.6 | 1 of 166 |
| 1024x1024 | 1.9 | 12.0 | 80 of 177 | 0.15 | 1.6 | 1 of 149 |

Over all 600 frames the p99 was 6.7 to 9.1, and is 0.6 to 0.9. The longest frame of a run took 1.9 to 2.6. At 1024x1024 only 150 of the 201 files come before their lot is gone (141 before): one is 4 MiB, and a frame may copy 2.

One picture a frame and nothing else, with its mipmaps:

| Upload, ms | 16x16 | 64x64 | 256x256 | 512x512 | 1024x1024 | 2048x2048 |
|---|---|---|---|---|---|---|
| before: median, p99 | 0.74, 1.7 | 0.74, 1.0 | 0.84, 1.1 | 1.02, 2.8 | 1.57, 2.8 | 6.7, 13.2 |
| now: median, p99 | 0.04, 1.0 | 0.07, 0.1 | 0.08, 0.5 | 0.11, 2.0 | 0.19, 1.1 | 6.0, 10.0 |

**Why it was slow.** Each upload made a transfer buffer and released it. SDL's Vulkan driver asks the system for memory of its own for each of them, maps it and gives it back. (We first wrote here that this memory comes in blocks of 16 MiB. That was wrong: SDL does so for textures and other buffers.) Uploads in strips would have made this worse, as there would be more of them.

**The buffer is a ring.** An upload has its part until its fence says that the GPU has read it. What finds no room gets a buffer of its own, as all did before, and so does what is larger than 8 MiB. So nothing waits for the GPU. No call of our API changed. A submit that fails now fails the upload too (`gpu.failed` or `gpu.device_lost`); before, nobody heard of it.

**Why SDL does not swap the buffer for us.** SDL can do that when the buffer is in use (`cycle`), and it is safe while uploads are under way: we read that in its source, 3.4.23. But it keeps each copy until the buffer itself is released. With a window, it takes an upload for finished only when a frame is shown or something waits for the GPU. So `finish_loading` with 100 pictures would make up to 100 copies and keep them all. And when there is no memory for one more copy, SDL says nothing and gives out the buffer that is in use.

**Why 8 MiB.** Two pictures of 1024x1024 fit, so that one can be written while the GPU reads the other. The p99 at that size, by the size of the buffer:

| Buffer | p99 of each run, ms |
|---|---|
| 2 MiB (no such picture fits) | 5.1 |
| 4 MiB | 1.8, 2.4, 2.4, 2.8 |
| **8 MiB** | 1.6, 1.7, 1.8, 1.9, 2.1 |
| 16 MiB | 1.7, 1.8, 2.0, 2.4 |

At 512x512 all four are alike. With 16 MiB, one of 2048x2048 would take 0.7 ms and not 6.0 (p99 4.8 and not 10.0). But it is 16 MiB, eight times what a frame of `Gameplay` copies, so we do not keep twice the memory for it.

**Memory, at worst:**

- **Kept:** 8 MiB, from the first upload until the GPU is closed. It never grows, and there is no second copy.
- **Besides that,** the buffers of uploads that found no room, each as large as its upload. We let go of one as soon as it is sent. SDL frees it when the GPU has read it and the next frame is shown. In `Gameplay` that is one picture above 8 MiB for each frame under way, so about 8 + 3 x 16 = 56 MiB with a picture of 2048x2048 in every frame, where it was 48.
- **`finish_loading`** has no limit, as before. At worst all that it uploads in one call waits in buffers of its own, less the 8 MiB. We did not measure this. It should be less than before, as the ring finds out by itself that the GPU is done, also when no frame is shown.

**What else took so long at 1024x1024** was no upload. When a new lot comes, the show calls off the pictures that still load. The loader then freed those that were ready on the game's thread, and two of eight such frees took 2 to 3 ms each. That is when the C library gives memory back to the system. With the kept buffer alone the p99 was 5.4 to 5.7 ms in three runs. Now the loader's threads free what is 64 KiB or larger, when it is called off and after it was copied out. This is about 30 lines in `loader.c`.

**What is left** are one or two frames of 600 with 2 to 3 ms. By our timers that is SDL's memory for the textures: it takes a new block of 64 MiB now and then, and gives an empty one back (1 to 2.5 ms each). SDL has no setting for it. We could keep textures and use them again for pictures of the same size, or have smaller pictures, as in [ADR 0097](0097-gpu-compressed-pictures.md). We recommend to wait for the second.

**Other transfer buffers** stay as they are. That of the frame's own data was kept already and is swapped once a frame, so SDL has one copy for each frame under way, and one more. It does have SDL's silence when memory runs out. `sg_gpu_read`, for screenshots and tests, makes one for each call, and waits for the GPU anyway.

**Tested** by [uploads.c](../../packages/sdl3/tests/uploads.c), which has `gpu.c` in it. It keeps the GPU busy, sends hundreds of buffers and pictures of 4 bytes to 12 MiB, in one frame and over several, reads each back and compares it. Then each call that an upload makes fails once, alone and with all after it: nothing is left over, and the next upload works. At its end it closes the GPU with uploads under way. It runs with 8 MiB and with 1 MiB, and with the sanitizers for addresses and undefined behavior (`gpu-uploads` in `compat/checks.toml`). We broke `gpu.c` on purpose in 12 ways, such as a fence that nobody asks, and the test failed each time. `loader.c` has a test that no large picture is freed on the thread that asked for it.

The same test passes on Windows with an RTX 2080, with Vulkan and with Direct3D 12, and with Mesa's software driver.

**Not checked:** macOS, where we only read the source of SDL's driver, and a Steam Deck. Nobody has measured the times on Windows. The numbers of the profiles stay as they are until somebody measures there.

### Slice 4
