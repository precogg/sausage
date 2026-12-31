# ADR 0030: In-Game Dev Perf HUD, Perf-Channel Tapes, and Crash Flight Recorder

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0008](0008-build-run-dev.md), [ADR 0010](0010-record-and-loop.md), [ADR 0011](0011-ask-the-player.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0028](0028-save-data-and-storage-paths.md)
- **Extended by:** [ADR 0100](0100-jobs-and-effort-budgeting.md) (adds engine telemetry channel `CHAN_JOBS = 8u16` and widens `PerfTick` counter/span capacity to 64)
- **Amended by:** [ADR 0107](0107-dev-deck.md) (the F9 HUD becomes a part of the deck's tape)

## Context

`packages/runner` already polls `render`, `sdl3`, `jolt`, `audio`, and `net` stats once per second into `state.json`, and [ADR 0020](0020-live-timeline-and-rolling-dvr.md) adds a 30-second Rolling DVR and `F8` Live Timeline HUD with `[in..out]` Take export. What is missing is a unified performance & structured-logging story that:
1. Lets developers toggle live **perf channels** in-game without observer-effect GC/heap spikes or external profiler apps.
2. **Binds perf channels and structured logs directly to the dev timeline and saved Takes**, so scrubbing to a frame spike shows *which span spiked*, *what gameplay event/log fired on that exact tick*, and exports an **agent-readable** bundle (`"why did tick 412 hitch?"`).
3. Preserves strict **Ship vs. Dev isolation** (Hard Invariant #7: zero dev HUD/DVR in `app/`) while keeping a tiny, zero-alloc **Crash / Panic Flight Recorder** always available in shipped builds.

## Decision

Introduce a lightweight Ring 1 **`platform.Telemetry`** service + zero-alloc **`FlightRecorder`** ring buffer in `packages/platform`, JSONL/summary/diff formatters in `packages/observe`, and the dev-only **`F9` Perf HUD + DVR Perf/Log Tracks + Auto-Crash Takes** in `packages/runner`.

### 1. Ring 1 `platform.Telemetry` Contract and Zero Per-Span FFI

```blood
pub service Telemetry {
    /// Fast single-bitmask check so disabled channels cost ~1 predicted branch.
    fn channel_enabled(channel_id: u16) -> bool
    /// Hierarchical per-tick CPU span (static/interned IDs, zero heap allocs).
    fn span_begin(channel_id: u16, span_id: u16)
    fn span_end(channel_id: u16, span_id: u16)
    /// Scalar gauge or per-tick counter (draw calls, bodies, particles, allocs).
    fn counter(channel_id: u16, metric_id: u16, value: f32)
    /// Structured log entry into the fixed-width ring buffer.
    fn log(level: LogLevel, channel_id: u16, code: u32, msg: [u8])
}
```

- **Ring 0 stays pure:** `core`, `world`, `time`, and pure `sim/` never depend on `platform.Telemetry`.
- **Zero-alloc steady state (`@budget(max_heap_allocs: 0)`):** Channel, span, and metric names are registered once (in `on_reload` or `sausage.toml`) into a static `id → name` table. Hot-path recording writes only fixed `Copy` structs (`SpanSample`, `CounterSample`, 128-byte fixed-width `LogEntry`).
- **Batched cdylib flush (`packages/guest`):** In `sausage dev`, `packages/guest` appends `Copy` records into a pre-allocated per-tick scratch buffer and flushes them to `packages/runner` in **one batched C-table call** at the end of `tick()` and `draw()` (with an immediate shared-pointer flush on trap/panic)—strictly honoring Hard Invariant #2 (no per-span FFI calls).
- **Zero-boilerplate engine tracks:** `packages/runner` automatically wraps `game.tick`, `game.draw`, `jolt.step`, `render.render_frame`, and `audio` phases and snapshots existing `render`/`sdl3`/`jolt`/`audio`/`net` stats every tick.

### 2. Toggleable Perf Channels (`u64` Bitmask)

Up to 64 named channels (`0..31` engine-reserved, `32..63` game-defined):

| ID | Channel | Built-in Spans | Built-in Counters / Gauges |
|---|---|---|---|
| 0 | `frame` | `frame_total`, `poll_input`, `present`, `sleep` | `fps`, `frame_ms`, `dt_ms`, `substeps` |
| 1 | `sim` | `game_tick`, `fixed_step`, `checkpoint` | `tick`, `entities_active` |
| 2 | `physics` | `jolt_step`, `jolt_capture`, `jolt_flush` | `bodies_active`, `contacts`, `joints`, `rejected` |
| 3 | `render` | `game_draw`, `gpu_submit`, `ui_overlay` | `draw_calls`, `meshes`, `boxes`, `ui_quads`, `gpu_ms`, `mesh_batches`, `mesh_neighbours`, `kept_meshes`, `pipelines_made`, `pipeline_ms`, `pipelines_late`, `pipeline_held_ms` |
| 4 | `audio` | `mixer_render` | `active_voices`, `bus_peak_master`, `refused` |
| 5 | `vfx` | `vfx_tick`, `vfx_emit` | `particles_active`, `trails`, `decals` |
| 6 | `allocs` | *(per-phase delta)* | `tick_heap_allocs`, `draw_heap_allocs`, `live_bytes` |
| 32..63 | *Custom* | Registered via `Telemetry.register_channel(...)` / `sausage.toml` | Game-defined spans & counters |

Toggled live via the `F9` HUD checkboxes, runner stdin (`{"cmd":"perf","enable":["sim","physics","allocs"]}`), CLI (`sausage perf enable ...` / `sausage dev --perf=frame,sim,physics`), or `sausage.toml` (`[dev.perf] channels = [...]`).

### 3. Live Timeline Integration and Agent-Readable Perf Tapes

- **Rolling DVR `PerfRing` & `LogRing` (`packages/runner`):** Alongside [ADR 0020](0020-live-timeline-and-rolling-dvr.md)'s 1,800-tick rolling input/timeline buffer, the runner keeps a parallel 1,800-tick circular `PerfRing` (recording only **enabled** channels) and `LogRing` (structured logs tagged with `tick`).
- **Synchronized `F8` Live Timeline Tracks:** Enabled perf channels render as sparkline/flame tracks directly below gameplay `Clocks / Timelines / Events` on the same tick X-axis:
  - Clicking a spike bar scrubs the DVR to that exact tick, renders that frame, expands the tick's nested span breakdown, and highlights co-occurring gameplay events and log entries.
- **Exported Take Sidecars (`packages/observe` formatters):** Exporting a Take (`F5`, `sausage ask`, or ADR 0020 `[in..out]` slice) writes three tick-keyed sidecars alongside `take.json`, `trace.jsonl`, and `timeline.jsonl` (keeping `timeline.jsonl` purely deterministic for gameplay-only diffing):
  - **`perf.jsonl`:** One compact JSON line per tick with enabled spans and counters.
  - **`logs.jsonl`:** Structured tick-tagged logs emitted during `[in..out]`.
  - **`perf_summary.json`:** Small (~2 KB) agent-first digest containing enabled channels, per-span/counter `p50 / p95 / p99 / max`, **top-5 hitch ticks** correlated with their dominant span + co-occurring `timeline.jsonl` events + `logs.jsonl` warnings, and frame/alloc budget violations (`frame_ms > 16.67` or `allocs.tick > 0`).
- **CLI & Loop integration:** `sausage tape perf <take_dir> [--json] [--tick N]` inspects summaries or single-tick slices; `sausage loop wait` reports perf regressions/improvements alongside state diffs after code edits.

### 4. In-Game Dev Perf HUD (`F9`, Dev-Only)

Rendered in `packages/runner/src/kept.blood` (`present`) via `packages/ui` (`platform.UiQuad`), cycling `Off → Compact → Expanded`:
- **Compact strip:** `60 FPS | 16.1ms (sim 2.4 | phys 1.8 | rnd 4.2) | 0 allocs | [perf: 4 ch]`, color-coded against the frame and zero-alloc budgets.
- **Expanded panel:** Rolling 120-frame stacked sparklines, live channel toggle checkboxes (immediately governing both HUD and DVR/tape capture), current-frame top-N span bars & scalar counters, and a live filterable log tail pinned to `tick`.

### 5. Ship vs. Dev Isolation and Crash / Panic Flight Recorder

- **Ship (`app/`):** Links **zero** dev HUD, DVR, `runner`, or `observe` code (enforced by `check.ship_imports_dev` in [ADR 0008](0008-build-run-dev.md)). Wires **`platform.FlightRecorder`** (~256 KB pre-allocated, zero-alloc ring of the last 512 structured 128-byte logs + last 300 coarse frame summaries = 5 seconds at 60 Hz). On fatal panic/abort, dumps `crash.json`, `logs.jsonl`, and `perf.jsonl` into `StorageLayout.log_dir` ([ADR 0028](0028-save-data-and-storage-paths.md)).
- **Dev (`sausage dev`):** On a guest trap, `packages/runner` writes `.sausage/dev/crashes/tick_<T>/` containing `crash.json`, `logs.jsonl`, `perf.jsonl`, **and** an automatic last-5-seconds ADR 0011 Take (`take.json` + `timeline.jsonl`) from the Rolling DVR so developers and agents can immediately replay the crash.
- **Unit tests:** `provide { platform.TelemetryNoop }` — inline no-ops verified under `@budget(max_heap_allocs: 0)`.

## Consequences

- Developers and AI agents get one unified perf + logging + timeline + tape workflow ("why did tick 412 hitch or crash?") with zero external profiler setup.
- Gameplay determinism diffs (`timeline.jsonl`, `trace.jsonl`) stay cleanly separated from machine-dependent timing (`perf.jsonl`, `perf_summary.json`).
- Ship builds pay ~256 KB static RAM and zero hot-path heap allocations for always-on crash flight recording, while never linking a byte of dev HUD or DVR code.

## As built
- **The table has version 3.** It also got what earlier decisions had left for one common step: `Physics.capture_overlaps`, `Audio.set_bus_lowpass` and `unload_sound`, `Render.release_*`, `add_text_fx`, `reload_text_fx` and `set_frame_extras`, all of `platform.Window`, and `Haptics`.
- **`FlightRecorder` is in `packages/observe`, not in `packages/platform`.** It needs `std.sys.Fs` and the formats of the sidecars. So `observe` does ship; it has no FFI and nothing of the HUD or the DVR. `runner`, `guest` and `host` do not ship (`check.ship_imports_dev`).
- **A log line has 256 bytes** since [ADR 0042](0042-game-dev-commands-and-domain-tape-records.md), so the flight recorder takes about 155 kB.
- **A shipped game wires it itself:** it provides `observe.Flight(box)` as its `platform.Telemetry`, tells it of each frame, and calls `dump(folder, why)` when it fails. The scaffold provides `platform.TelemetryNoop`. A trap ends a shipped program at once, so a dump after a trap would need a handler outside of Blood, and there is none yet.
- **What is measured.** The runner wraps `game.tick`, `game.draw`, the physics step, captures, flushes, the submit and the overlay. `dt_ms` is the time between frames; `frame_total` is the work in one, without the wait for the next. A tick that several frames show keeps the slowest.
- **Not recorded:** GPU time, network counters, and the peak of each bus.
- **Rumble is shown too:** what the game asked for is `haptics` in `state.json`. Since [ADR 0043](0043-show-and-data-assets.md) it also reaches the gamepads.
- **`window` in `state.json`** is now `{"state": ..., "waiting": ...}`: the window as the game sees it, and the counts that were there before.
- **Settings.** `sausage dev --perf=frame,sim,32=ai`, `[dev.perf] channels`, `sausage perf enable|disable CHANNELS`, `sausage perf hud off|compact|expanded`, or F9.
- **State file.** `std.sys.Fs.write` waits for the disk. The recorder showed this as 21 ms once a second, so the runner now writes `state.json` without that wait.
- **Not built:** performance differences in `sausage loop wait`.
