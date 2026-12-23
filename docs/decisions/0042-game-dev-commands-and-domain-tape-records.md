# ADR 0042: Game-Owned Dev Commands (`sausage x`) and Structured Domain Tape Records

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0008](0008-build-run-dev.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md)
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md)

## Context

[ARCHITECTURE.md §5.1](../ARCHITECTURE.md) specifies two complementary developer-ergonomics features that keep complex game workflows pure Blood while enforcing strict Ship vs. Dev isolation (Hard Invariant #7):

1. **Game-owned dev commands (`sausage x <verb> [args]`):** Complex games need domain-specific dev tools—UI component studios, procedural mesh turntable previews, balance sweeps, differential oracles, asset audits—without polluting the production `app/` binary or maintaining parallel ad-hoc Python/shell runners. Today `sausage x` is not yet wired in [main.blood](../../packages/cli/src/main.blood) or [project.blood](../../packages/cli/src/project.blood).
2. **Structured domain records in Game Tape / Rolling DVR:** [ADR 0020](0020-live-timeline-and-rolling-dvr.md) already streams `mark`, `cue`, `window`, `area`, `clock`, `audio`, and `trap` lines on telemetry channel `31` (`observe.CHAN_TIMELINE`) into `timeline.jsonl`. However, games also emit compact per-tick structured domain telemetry (AI decision states, phase/round transitions, actor flags, scoring/rule events) that should live in the **exact same take folder**, be queryable via `sausage tape inspect` / `sausage tape timeline`, and be readable in-process by an in-game replay viewer / Film Room—without inventing a second incompatible recording format.

## Decision

### 1. Game-Owned Dev Commands (`sausage x <verb>`)

#### A. Manifest Declaration (`sausage.toml`)
Extend `[dev]` in [project.blood](../../packages/cli/src/project.blood) with an optional `[dev.commands]` table mapping verb names to workspace package paths under `dev/`:

```toml
[dev.commands]
studio  = "dev/studio"          # builds & runs package dev/studio
preview = "dev/mesh_preview"    # builds & runs package dev/mesh_preview
oracle  = "dev/oracle"          # builds & runs package dev/oracle
```

- **Postel validation (`packages/cli/src/project.blood`):**
  - Verb names must be lowercase alphanumeric/hyphen/underscore (`[a-z0-9_-]+`); target paths must stay inside the project and must not point at `targets.ship` (`app/`).
  - Unknown verbs passed to `sausage x <bad>` emit a structured `core.Diagnostic` (`cli.unknown_dev_command`) with `did_you_mean` listing declared `[dev.commands]`.
  - Running `sausage x` with no verb (or `sausage x --list`) prints all declared commands (and JSON array under `--json`).

#### B. Execution & Build Caching (`packages/cli`)
When a user or agent runs `sausage x <verb> [args...]`:
1. Performs auto-sync (`maybe_auto_sync`) and incremental `sausage cook` (skippable with `--no-cook` for pure Ring 0 simulation tools).
2. Builds the declared `dev/` package with `blood build <pkg> -o .sausage/dev/bin/<verb>` (passing `--release` when requested).
3. Launches the compiled binary with:
   - All trailing arguments forwarded verbatim (`--json` forwarded if set before or after `<verb>`).
   - Environment variables `SAUSAGE_PROJECT_DIR`, `SAUSAGE_ASSETS_DIR` (`.sausage/assets`), and `SAUSAGE_ENGINE_DIR` so the dev tool can open cooked assets via `assets.Session.open_folder` without hardcoding paths.
4. Propagates the child process exit code directly (`0` ok, `1` tool failure, `2` usage/manifest error, `101` Blood trap).

#### C. Hard Invariant #7 Verification (`sausage check`)
- `sausage check` inspects the dependency graph of `targets.ship` (`app/`) and fails with `check.ship_imports_dev` if the production target transitively depends on `packages/runner`, `packages/host`, `packages/guest`, `packages/bridge`, or any package declared under `dev/` / `[dev.commands]`.

### 2. Structured Domain Tape Records (`packages/observe` + `packages/cli`)

Extend [ADR 0020](0020-live-timeline-and-rolling-dvr.md)'s `timeline.jsonl` and `platform.Telemetry` cleanly without breaking existing takes or adding steady-state heap allocations:

#### A. Zero-Alloc Emission API (`packages/observe/src/timeline.blood`)
Add **`TimelineKind.Event`** alongside `Mark | Cue | Window | Area | Clock | Audio | Trap`, plus a dedicated structured emission helper:

```blood
/// Emits a compact per-tick domain record on CHAN_TIMELINE (zero heap allocations).
/// `tag`: short domain category (e.g. "ai", "phase", "rule", "actor_flag").
/// `actor`: opaque numeric actor/entity id (0 for global/match-level events).
/// `detail`: compact structured payload (e.g. "state=pursue target=4 dist=3.2" or JSON fragment, truncated safely at 220 bytes).
pub fn event(tag: str, actor: u32, detail: str) needs { platform.Telemetry }
```

- Wire format on `CHAN_TIMELINE` (channel `31`): `event:<tag>@<actor>=<detail>` written into a stack-allocated fixed `[u8; 256]` buffer (widening `Line` from 128 to 256 bytes so compact structured key=value or JSON records fit without truncation or heap allocation).
- `TimelineRecord` adds `pub detail: str = ""` (default `""`, backwards-compatible with existing `timeline.jsonl` files) and `pub actor: u32 = 0u32` (populated when `owner` is numeric or from `event`).
- **Zero cost when disabled or in ship builds:** Guarded by `platform.Telemetry.channel_enabled(CHAN_TIMELINE)` and compiles to a no-op against `platform.NullTelemetry` in `app/` ship builds.

#### B. Unified Inspection, Filtering & In-Process Replay Reader
- **`sausage tape timeline <take_dir>`** (and `sausage tape inspect <take_dir>`) gains composable filters:
  - `--kind <event|window|cue|mark|area|clock>`
  - `--tag <name>` (matches `TimelineRecord.name`, e.g. `--tag ai`)
  - `--actor <id>` (matches `actor` / `owner`)
  - `--from <tick> --to <tick>`
  - `--json` emits filtered records as a clean JSON array for agent post-mortem scripts and differential oracles.
- **In-process Take Reader (`packages/observe`):**
  - Expose `observe.read_timeline(jsonl: str) -> Vec<TimelineRecord>` and `observe.TimelineIndex` (indexed by tick range and actor) in Ring 1 `packages/observe`, so a game's in-game replay viewer / Film Room and `dev/` analysis tools read the **exact same** `timeline.jsonl` format that `sausage dev` Rolling DVR and `sausage tape` produce.

## Consequences

- Every game-specific workflow (UI Component Studios, 3D generator turntables, simulation oracles, balance sweeps) lives cleanly in `dev/` in pure Blood, invoked uniformly via `sausage x <verb>`, with compile-checked zero leakage into `app/`.
- One unified Take format (`take.json` + `trace.jsonl` + `timeline.jsonl` + `perf.jsonl`) serves Rolling DVR scrubbing, `sausage tape` CLI queries, agent post-mortems, differential oracles, and in-game replay viewers.

## Checks

- `packages/cli` tests (`cli_tests`, `project_tests`):
  - Parse `[dev.commands]` in `sausage.toml`, verify valid verb dispatch, argument + `--json` forwarding, `SAUSAGE_ASSETS_DIR` injection, exit-code propagation, and `cli.unknown_dev_command` with `did_you_mean`.
  - Verify `sausage check` rejects a fixture where `app/` depends on a `dev/` package (`check.ship_imports_dev`).
- `packages/observe` & `packages/runner` tests (`timeline_tests`, `tape_tests`):
  - `observe.event` round-trip through `CHAN_TIMELINE` → Rolling DVR export → `timeline.jsonl` → `observe.read_timeline` and `sausage tape timeline --kind event --tag ai --actor 7 --json`.
  - Guard `observe.event` with `@budget(max_heap_allocs: 0)` in a private test wrapper.
  - Verify backwards compatibility reading existing ADR 0020 `timeline.jsonl` files that omit `detail`/`actor`.

## Limits

- **`sausage x` targets Blood packages only.** External scripts (Python/Node) are intentionally not managed by `[dev.commands]`; the goal is keeping game tooling inside the Blood workspace.
- **256-byte cap per `observe.event` record.** Large binary blobs or full world dumps belong in `trace.jsonl` snapshots or explicit artifact files, not per-tick telemetry lines.
- **Film Room playback in ship builds:** Reading takes in-game uses Ring 1 `packages/observe` parsers (`read_timeline`), which have zero dev-runner/bridge dependencies; recording live takes in ship builds (if a game wants player-facing replay saving) can pair `GameState` checkpoints + `InputFrame` ring buffers directly without linking `packages/runner`.
