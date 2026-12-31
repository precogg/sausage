# ADR 0020: Live Timeline Overlay and Rolling DVR

- **Date:** 2026-12-23
- **Status:** Accepted
- **Extended by:** [ADR 0102](0102-external-history.md)
- **Refines:** [ADR 0010](0010-record-and-loop.md), [ADR 0011](0011-ask-the-player.md), [ADR 0013](0013-pictures-of-play.md)
- **Depends on:** [ADR 0018](0018-unified-time-timelines-and-feel.md), [ADR 0019](0019-areas-and-triggers.md)
- **Amended by:** [ADR 0107](0107-dev-deck.md) (the F8 strip becomes the tape of the deck)

## Context
[ADR 0010](0010-record-and-loop.md) (Record and Loop) and [ADR 0011](0011-ask-the-player.md) (Ask the Player) already let a player record a checkpoint + input stream and hand a reproducible take to an agent. However, both require pressing **F5 before the bug happens**. In real playtesting, the most valuable bugs—an unexpected explosion, a clipped hitbox, a desynced animation window, a strange physics impulse—happen *unexpectedly* during normal play.

At the same time, [ADR 0018](0018-unified-time-timelines-and-feel.md) and [ADR 0019](0019-areas-and-triggers.md) make every clock dilation, hitstop freeze, timeline window, cue, and area trigger explicit, structured data. Combining that stream with a rolling checkpoint ring buffer in `sausage dev` turns the running game into a **live visual timeline & instant-replay DVR**: you see time windows come and go in real time, pause when something goes wrong, click back to the exact moment the explosion started, and export a reproducible take straight to an agent.

## Decision

### 1. Strict Ship vs. Dev Isolation
- **Zero cost in shipped games (`app/`):** The rolling DVR, telemetry ring buffer, and live timeline HUD live strictly in dev-only packages (`packages/runner`, `packages/observe`, and the dev overlay in `sausage_ui`). Production binaries never link them and emit zero telemetry overhead.
- **Opt-in lightweight telemetry hook:** In dev builds, `ClockTree`, `Timeline`, `AreaSpace`, and game code (`observe.mark("explosion")`) write compact, zero-allocation trace entries into a per-tick dev telemetry ring buffer owned by the runner.

### 2. Rolling History Ring Buffer (Always-On DVR in `sausage dev`)
While running under `sausage dev`, the runner maintains a bounded rolling window (default: **30 seconds** at 60 Hz = 1,800 ticks, configurable via `sausage.toml` or CLI):
- **Periodic keyframes:** Every `K` ticks (default: `K = 60`, once per second), the runner captures a standard checkpoint (`GameState` + Jolt `SaveState`, reusing [ADR 0002](0002-hot-state-and-checkpoint-spine.md) and [ADR 0009](0009-physics-snapshots.md)).
- **Every tick's `InputFrame`:** Compact per-tick seat inputs stored in a circular buffer.
- **Every tick's Timeline Telemetry:**
  - Active `Clock` states (scale, `freeze_ticks` / hitstop bands).
  - Active `Timeline` tracks & open `Window` spans (`startup`, `active_hitbox`, `invuln`, etc.).
  - Fired `Cue` edges (`cue:explosion`, `cue:footstep`), `Area` `Enter`/`Exit` edges, audio cues, traps, and custom `observe.mark(label)` pins.
- **Memory bounded:** Oldest keyframes and tick records overwrite in place in a ring buffer—zero unbounded growth during multi-hour playtests.

### 3. Real-Time Live Timeline HUD Strip
Toggleable in `sausage dev` (e.g. `F8` or `sausage dev --timeline`), rendered at the bottom of the viewport using `sausage_ui`:

```text
  ── past history (clickable / scrubbable) ───────────────┬── scheduled ──
  Clocks   │         [hitstop 4f]                         │
  Attack   │  [start][ACTIVE][recov]                      │ [upcoming...]
  Events   │         ◆cue:explosion   ▲area:enter:zone_b  │
  ─────────┴──────────────────────────────────────────────┼───────
           ◄─── drag [in ... out] to slice take ──────────►NOW (tick 1420)
```

- **Left of the `NOW` playhead:** Scrolling game history from the rolling DVR—showing windows coming and going, hitstop freeze bands, cues, area triggers, and traps in real time.
- **Right of the `NOW` playhead:** Optional preview of scheduled upcoming windows/cues on currently-running `Timeline`s so developers can visually verify timing alignment before and as it fires.
- **Interactive inspection:** Hovering any bar or marker shows its exact tick, `SimTime`, owner handle, and payload (`window: "active_hitbox"`, `dwell: 0.08s`, `clock: LOCAL(7)`).

### 4. Pause → Scrub → Branch or Export to Agent
When something unexpected happens during live play:
1. **Pause & Scrub (`F8` or click the timeline):**
   - Freezes live simulation immediately.
   - Clicking or dragging anywhere left of `NOW` restores the nearest earlier keyframe checkpoint and fast-forwards `InputFrame`s to the selected tick `T`, rendering that exact frame in the viewport (with optional step `-1f` / `+1f` frame-stepping keys).
2. **Branch / Re-Record from History:**
   - From any scrubbed tick `T`, clicking **Record from here** (or pressing `F5`) resumes live control from `T`, recording a new input branch forward—ideal for retrying a tricky frame or reproducing a bug slightly differently without playing back to that spot.
3. **Slice & Save Take (`[in .. out]`):**
   - Mark an `In` tick (e.g. 1 second before `◆cue:explosion`) and `Out` tick, then click **Save Take** (or `sausage dvr export --from T0 --to T1 --name explosion_01`).
   - Materializes a standard **[ADR 0011](0011-ask-the-player.md) Take folder** under `.sausage/dev/takes/<name>/`:
     - `take.json` — exact checkpoint at `In` + `InputFrame`s for `In..Out` (replayable via `sausage loop play <folder>`).
     - `trace.jsonl` — periodic `GameState` snapshots.
     - `timeline.jsonl` — full per-tick `Clock`, `Timeline` window, `Cue`, `Area`, and `observe.mark` events for `In..Out`.
     - Optional [ADR 0013](0013-pictures-of-play.md) contact-sheet filmstrip (`before.png`) with tick numbers and active window labels burned in.
   - Prints/copies the take path and emits a `dvr.saved` dev event so the player can immediately tell an agent: *"Look at `.sausage/dev/takes/explosion_01`—why did this blow up?"*

### 5. Agent & CLI Integration
- `sausage tape timeline <take_dir>` prints an ASCII/JSON timeline view of `timeline.jsonl` so agents can inspect window alignment, hitstop overlaps, and trigger edges without opening a GUI.
- `sausage loop play <take_dir>` replays the exported take under new edits, and `sausage loop wait` reports both state diffs and timeline diffs (e.g. *"cue `explosion` shifted from tick 42 to tick 46; `active_hitbox` no longer overlaps `area:zone_b`"*).

## Checks
- `packages/runner` tests:
  - Rolling DVR captures keyframes on cadence, wraps cleanly at ring capacity, and restores any arbitrary historical tick `T` with identical `GameState` + physics hash to the original run.
  - Exporting `[T0..T1]` produces a valid ADR 0011 take folder whose `sausage loop play` reproduces the exact ending state and `timeline.jsonl`.
  - Branching from a scrubbed tick `T` cleanly forks history without corrupting earlier keyframes.
- `packages/observe` tests:
  - `timeline.jsonl` round-trip and ASCII/JSON formatter stability.
- Ship-build verification (`sausage check` / `sausage build`):
  - Confirms `app/` binaries link zero DVR or live-timeline symbols.

## Limits
- **Keyframe cost scales with `GameState` + Jolt `SaveState` size.** Default cadence (`K = 60` ticks, 30 s window = 30 keyframes) keeps memory modest; very heavy physics worlds can widen `K` or shorten the rolling window in `sausage.toml`.
- **Scrubbing latency:** Seeking to tick `T` replays at most `K - 1` ticks from the nearest prior keyframe (e.g. ≤59 headless ticks, typically a few milliseconds).
- **Non-state resources do not rewind:** As with [ADR 0010](0010-record-and-loop.md), external assets, render targets, and live audio buffers are not rolled back; audio mutes cleanly while paused/scrubbing.
- **Cross-version replay:** Exported takes inherit Jolt's snapshot compatibility rules ([ADR 0009](0009-physics-snapshots.md)).

## As built
- **Where it is.** `packages/runner`: `dvr.blood` (the ring), `scrub.blood` (stand still, go back, branch, export), `timeline_hud.blood` (the strip), `controls.blood` (keys and commands), `sidecars.blood` (the files next to a take). `packages/observe/src/timeline.blood` has the records, `timeline.jsonl`, the lanes as text and JSON, and `diff_timelines`.
- **How a game tells of things.** `observe.mark`, `cue`, `window`, `area` and `clock` need only `platform.Telemetry`. Each is one line on channel 31, which is always on. `packages/guest` collects them with the spans and hands all over in one call after a tick or a draw. The systems of `packages/time` do not call these by themselves, so a game that wants its clocks and windows on the strip says so.
- **Events of the game** came with [ADR 0042](0042-game-dev-commands-and-domain-tape-records.md): `observe.event`, a row of their own in the strip, and filters for `sausage tape timeline`.
- **A tick that is replayed tells nothing.** While the DVR goes to a tick, or runs through a part to export it, the runner drops cues, telemetry, rumble and desktop calls: they are kept from the first time. `loop` replays do record.
- **Ticks.** `timeline.jsonl`, `perf.jsonl` and `logs.jsonl` have the tick of the game; `at` in `trace.jsonl` counts from the start of the take. A window that began before a take is in its timeline with the tick it began at.
- **Export.** `sausage dvr export` also takes `--last SECONDS`, and is refused with `dvr.game_stopped` after a trap, as the export would have to run the game; the crash folder of [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md) has that moment. A name that is in use gets a number, and no take is overwritten.
- **A keyframe of older code** runs `on_reload` of the new code when the DVR goes back to it, as a reload does.
- **Settings.** `sausage dev --timeline --dvr SECONDS`, `[dev.dvr] seconds` (0 to 600) and `keyframe` (ticks) in `sausage.toml`. With 0 seconds the runner takes its checkpoint once a second as before.
- **Not built:** the preview to the right of `NOW`, `before.png` in an exported take, hover text with the payload of a bar beyond its name, owner and ticks, and timeline differences in `sausage loop wait` (use `sausage tape timeline DIR --diff DIR2`).
