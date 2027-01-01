# ADR 0042: Game-Owned Dev Commands (`sausage x`) and Structured Domain Tape Records

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0008](0008-build-run-dev.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md)
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md)

## Context

[ARCHITECTURE.md §5.1](../ARCHITECTURE.md) specifies two complementary developer-ergonomics features that keep complex game workflows pure Blood while enforcing strict Ship vs. Dev isolation (Hard Invariant #7):

1. **Game-owned dev commands (`sausage x <verb> [args]`):** Complex games need domain-specific dev tools—UI component studios, procedural mesh turntable previews, balance sweeps, differential oracles, asset audits—without polluting the production `app/` binary or maintaining parallel ad-hoc Python/shell runners. `sausage x` was not wired before this decision.
2. **Structured domain records in Game Tape / Rolling DVR:** [ADR 0020](0020-live-timeline-and-rolling-dvr.md) already streams `mark`, `cue`, `window`, `area`, `clock`, `audio`, and `trap` lines on telemetry channel `31` (`observe.CHAN_TIMELINE`) into `timeline.jsonl`. However, games also emit compact per-tick structured domain telemetry (AI decision states, phase/round transitions, actor flags, scoring/rule events) that should live in the **exact same take folder**, be queryable via `sausage tape inspect` / `sausage tape timeline`, and be readable in-process by an in-game replay viewer / Film Room—without inventing a second incompatible recording format.

## Decision

### 1. Game-Owned Dev Commands (`sausage x <verb>`)

#### A. Manifest declaration (`sausage.toml`)
`[dev.commands]` names packages of the workspace:

```toml
[dev.commands]
studio  = "dev/studio"          # `sausage x studio` builds and runs package dev/studio
oracle  = "dev/oracle"
```

- A name has `a-z`, `0-9`, `-` and `_`, does not begin with `-`, and is **not one of `sausage`'s own verbs**. A path may be written with `\` or `./`, and must be a folder inside the project that is neither the ship nor the game package. Anything else is `project.bad_command`, with the field. `dev/` is where they belong, but another folder works, and is then as forbidden to the ship target as `dev/` is.
- `sausage x`, `sausage x --list` and `sausage x --help` list the commands (`--json`: an array of `{name, package}`).
- `cli.unknown_dev_command` names the nearest one and lists them all. `sausage studio` without the `x` says `sausage x studio`.

#### B. Execution (`packages/cli/src/command.blood`)
`sausage [--json] x [--release] [--no-cook] [--engine PATH] NAME [ARGS]`:

1. Syncs, and cooks unless `--no-cook`.
2. `blood build <pkg> -o .sausage/dev/bin/{dev,release}/NAME` (`.exe` on Windows). Two folders, so that neither build is linked again for the other. A second run with nothing changed starts in about 35 ms.
3. Runs it in the project's folder, in the same terminal, with `SAUSAGE_PROJECT_DIR`, `SAUSAGE_ASSETS_DIR` and `SAUSAGE_ENGINE_DIR` as whole paths with `/` on every system.
4. Returns its exit code; `128 + N` when signal N ended it, and 101 for a trap. A tool that does not build, or assets that do not cook, are 1; a wrong manifest or argument is 2.

**What goes to whom.** Options for `sausage` stand before the name, and all after it is the tool's, unchanged. Two exceptions: a `--` right after the name is only a border and is left out, and `--json` counts for both wherever it stands before a `--`. The tool gets it once.

**Signals.** Ctrl-C reaches both programs, as they share the terminal. `sausage` waits, so a tool that cleans up is not cut off from its shell. `SIGTERM`, `SIGHUP`, and a `SIGINT` without a terminal go to `sausage` alone, and it passes them on. `execve` would be simpler but needs FFI, which Ring 1 does not have. On Windows there is only Ctrl-C.

#### C. Hard Invariant #7 (`sausage check`)
`sausage check` runs `blood check` and then the check that `sausage build` had already: the packages of `targets.ship`, as Blood resolves them, must not reach `runner`, `host`, `guest`, `bridge`, `.sausage/dev/`, `dev/` or a package of `[dev.commands]`. There is one check and one code, `check.ship_imports_dev`, which was `build.dev_in_ship`. It shows the whole chain, `app -> rules -> tool`.

### 2. Structured Domain Tape Records (`packages/observe`, `packages/cli`)

#### A. Telling (`packages/observe/src/timeline.blood`)

```blood
pub fn event(tag: str, actor: u32, detail: str) needs { platform.Telemetry }
```

- **On the wire:** `event:<tag>@<actor>=<detail>` on `CHAN_TIMELINE`, in 256 bytes on the stack. In the tag `%`, `@` and `=` are written `%25`, `%40` and `%3D`. The detail is last and as it is, so quotes, line breaks and text that looks like another event come back unchanged and never become a second record. A listing writes control characters out (`\n`), so there too one record is one line.
- **Too long:** a tag keeps 48 bytes. A tag of 18 bytes leaves at least 220 for the detail. More is cut between two characters, and `TimelineRecord.cut` says how many bytes are gone.
- `TimelineKind.Event`; `TimelineRecord` has also `actor` (of an event, or of an owner that is a number), `detail` and `cut`. Files from before have none of them and are read as ever.
- No heap, and nothing at all against `platform.TelemetryNoop`. `observe.Flight` of a shipped game keeps no events, as they would push its 512 last lines out within seconds.

#### B. Reading
- `sausage tape timeline DIR` (`inspect` is the same) with `--kind`, `--tag`, `--actor` (a number, or an owner's name), `--from` and `--to`, all together. With any of them it prints the records, one a line, or with `--json` **one array of them**; without, the lanes as before, with one lane for each tag that counts its events. With `--diff` only the chosen part is compared.
- `observe.read_timeline(jsonl)`, which fails with a diagnostic, `observe.TimelineFilter`, and `observe.TimelineIndex` with `between` and `latest`, which use no heap, and `of_actor`. They need neither `runner` nor `sausage dev`, so they may ship.
- **The F8 strip** has a row `ev/tick`: how many events each tick had, against the most in sight. A tick that is shown lists its own in a panel. They are no points among the marks.

## Rates and bounds

| | |
|---|---|
| One tick, in memory shared with the game | 128 lines (64 before), of which events and logs below `Info` get at most 96, so that marks and warnings always have room. The table is 39 kB. |
| What does not fit | counted: `perf.dropped` in `state.json`, and a mark `lost N lines, more than fit in this tick` in the timeline |
| The past | 32 events for each tick of the DVR, at most 131 072 (36 MB, used only when filled), in a ring apart from the 8192 marks, windows and clocks, so events never push those out |
| What is pushed out | counted: `perf.lost_events`, and a take that begins before the oldest one says so in its first record |

22 actors with an event each in every tick at 60 Hz for the default 30 s, which are 39 600 events and as many marks as ticks, arrive whole; a test in `packages/runner` proves it. A tick of them costs 5 microseconds in a release build and 27 in a dev build. Saving and reading all of it (6 MB) takes 40 and 160 ms. The strip takes 7 microseconds more for each frame (30 in a dev build). At 22 events a tick the DVR can be 99 seconds long before the bound is met.

## Consequences

- Every game-specific workflow (UI Component Studios, 3D generator turntables, simulation oracles, balance sweeps) lives cleanly in `dev/` in pure Blood, invoked uniformly via `sausage x <verb>`, with compile-checked zero leakage into `app/`.
- One unified Take format (`take.json` + `trace.jsonl` + `timeline.jsonl` + `perf.jsonl`) serves Rolling DVR scrubbing, `sausage tape` CLI queries, agent post-mortems, differential oracles, and in-game replay viewers.

## Checks

- `packages/cli`: names and paths that are refused, what goes to whom, and a small project that is really built with `blood`: arguments with quotes, spaces and nothing in them, the paths, exit codes 0, 7 and 101, a tool that does not compile, and a ship package that reaches it through another. The filters of `sausage tape`.
- `packages/observe`: every pair of awkward tags and details comes back as it was, cuts, files from before, filters and the index, and `event` under `@budget(max_heap_allocs: 0)`.
- `packages/runner`: the rate above through the real table, a flood, the rings, and the strip.
- `examples/dev_proof -- --commands`: a new game's `sausage x jump`, `sausage check` with a forbidden dependency, and signals.
- `games/ragball`: `sausage x --release balance` plays matches between bots and ends with 1 when one side has better chances. `sausage test` tests it, with a short match of the real game.

## Limits

- **`sausage x` targets Blood packages only.** External scripts are not managed by `[dev.commands]`.
- **256 bytes for a record.** Large blobs belong in `trace.jsonl` or files of the tool.
- **The rows of one tick:** in the timeline, the marks and windows of a tick come before its events, not in the order they were told in.
- **A log line of any kind is 256 bytes now,** which raised `SAUSAGE_API_VERSION` to 7 and the flight recorder to about 155 kB.
- **Environment variables that are not UTF-8** do not reach a tool.
- **A tool outlives a `sausage x` that is killed with `SIGKILL`.** Nobody can pass that on.
- **On Windows** it was neither built nor run yet. Paths, `.exe` and the terminal are treated as [ADR 0034](0034-windows-as-built.md) says.
- **Takes in shipped games:** reading them needs only `packages/observe`. Recording them there is the game's own affair, with checkpoints of its state and its input.
