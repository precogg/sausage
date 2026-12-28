# ADR 0008: `sausage build`, `run` and `dev`

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0004](0004-consumer-dependencies-and-sync.md), [ADR 0005](0005-hot-reload-seam-as-built.md)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (`core.HotState` saves and loads the state, so a state no longer derives `bind.Pack`)
- **Extended by:** [ADR 0104](0104-releases-versioning-and-installation.md) (installed release toolchains, self-dispatching version resolution, and enforced engine-version reload boundary `hot.other_engine`)

## Context
ADR 0005 proved that a game library can be swapped, with a stand-in for the GPU and glue written by hand. A game also needs the real renderer, input and physics while it runs as a library, and one command to build, watch and reload it.

`examples/dev_proof` proves the result: it creates a game with `sausage new`, plays it under `sausage dev`, and edits it, all in one game process.

```sh
blood run examples/dev_proof                # headless; one JSON report, exit 1 when a check fails
blood run examples/dev_proof -- --window    # the same in real windows, one part at a time
blood run examples/dev_proof -- --code      # one part alone; examples/dev_proof/src/main.blood names them all
blood run examples/dev_proof -- --jobs 2    # two parts at a time instead of four
```

Since 2026-12-25 the parts run side by side, each in a process and a folder of its own under `build/dev_proof_parts`. Until then `--code` also ran most of the others, one after another, so running it beside them did that work twice. The folder of a part that failed stays, to look into.

| From a saved edit until the new code has run a tick | |
|---|---|
| Logic | about 0.3 s |
| New state field | 0.7-1.4 s |
| 50 reloads in a row | median 0.3 s, worst 0.4 s |

## The game's shape

`sausage.toml` names the packages. Everything has a default, so an older manifest still works:

```toml
[project]
name = "my_game"

[engine]
path = "../sausage"

[targets]
ship = "app"            # the package with `main`
game = "game"           # the package `sausage dev` reloads
state = "game.GameState" # default: <game>.GameState
```

The game package has these four things, and both `app/` and the reloadable library call only them:

```blood
@derive(std.Json, core.HotState) pub struct GameState { ... }
pub fn on_reload(mut s: GameState) needs { platform.Render }   // first start and every reload; safe to repeat
pub fn tick(mut s: GameState, input: platform.InputFrame)       // 60 per second; may also need platform.Physics
pub fn draw(s: GameState, view: core.Rect) needs { platform.Render } // once per shown frame; `view` is the window in pixels
```

The state derived `bind.Pack` too, ~~`@derive(std.Json, bind.Pack, core.HotState)`~~, until [ADR 0101](0101-hot-state-save-and-load.md).

`on_reload`, `tick` and `draw` may need any of `platform.Render` and `platform.Physics`. `on_reload` and `tick` may also need `platform.Audio` ([ADR 0016](0016-audio-as-built.md)) and `platform.Assets` ([ADR 0017](0017-asset-files.md)). Nothing else. With `[targets] show` each also gets the game's show, and there is `on_rewind`: [ADR 0043](0043-show-and-data-assets.md).

## Who owns what in `sausage dev`

```text
sausage dev (cli, Ring 1)         watches, builds, reports
  └─ runner (Ring 2, dev only)    window, GPU, renderer, physics world, input; never restarts
       └─ game library (cdylib)   GameState and code; replaced on every good build
```

- `packages/runner`: a generic program, the same for every game. It `@export`s one function per bridged service method. Each
  wires the live layers itself (`provide { sdl3.Gpu(h), render.Live(h), ... }`). `@c_symbol` in an `extern service` that `main`
  uses keeps the exports in the executable; without it they are dropped and the link fails.
- `packages/guest`: the other end, linked into the game library: C that holds the table, and the layers `guest.Render`,
  `guest.Input` and `guest.Physics` over it.
- `packages/host`: loads and swaps libraries. `HOT_ABI` becomes 2 for `sausage_game_draw`.
- **Both ends come from one Blood.** The state and the calls cross as Blood lays them out in memory, and no version promises to do
  it as another does. Blood puts nothing into a library that tells its version, so `sausage` asks `blood --version` right before
  each build, writes the answer (version and build) into the glue, which exports it as `sausage_game_blood`, and hands the
  runner its own with `--blood`. The host refuses a library that says another or nothing (`hot.other_blood`), and the game
  that runs goes on. A start builds both anew, so old files in `.sausage/dev` do no harm. `HOT_ABI` stays 3.
- The glue package is generated into `.sausage/dev/glue/`. It holds no logic.

A trap in the game ends that call only. A trap in the runner is an engine bug and ends the process.
Two bridged calls with 1,000 quads cost about 1.5 microseconds, measured before this was built.

## Runner protocol

One JSON object per line. The runner's arguments are in `packages/runner/src/options.blood`.

- stdin: `{"cmd":"reload","path":"..."}`, `{"cmd":"error","message":"..."}` (the build failed: show it), `{"cmd":"record"}`, `{"cmd":"play"}`, `{"cmd":"stop"}` (see [ADR 0010](0010-record-and-loop.md)), `ask`, `unask` and `key` (see [ADR 0011](0011-ask-the-player.md)), `look` (see [ADR 0013](0013-pictures-of-play.md)), `assets` (see [ADR 0017](0017-asset-files.md)), `export`, `dvr` and `timeline` (see [ADR 0020](0020-live-timeline-and-rolling-dvr.md)), `perf` (see [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md)), `request` (see [ADR 0057](0057-dev-request-and-reply.md)), `pad` (see [ADR 0072](0072-a-game-seats-its-own-pads.md)), `{"cmd":"quit"}`. End of input quits.
- stdout: `started`, `reloaded` (with a `host.ReloadReport`), `loop`, `looped`, `asked`, `looked`, `assets`, `dvr.saved`, `dvr`, `perf`, `replied`, `closed`, and three with a `diagnostic`: `trap` (the game stopped), `diagnostic` (the renderer or physics refused something) and `failed` (the runner cannot go on).

`sausage dev --jsonl` passes these on and adds its own `building`, `build_failed` (with the compiler's words) and `watching`. `failed` also reports why `sausage dev` itself ends early.

About once a second, and before the event of any change, the runner writes `.sausage/dev/state.json`: the tick, whether the game is halted, renderer, GPU and physics counts, the tape, and the whole state.

Exit codes: 0 when the window closes, 2 for a project that cannot be played, 4 when the runner crashed.

## Ship isolation

`sausage build` refuses when the ship target reaches `host`, `guest`, `runner`, `.sausage/dev` or the project's own `dev/`: `check.ship_imports_dev` (`build.dev_in_ship` before [ADR 0042](0042-game-dev-commands-and-domain-tape-records.md)). `sausage check` refuses it too. So they do for what is only for the visual editor: the engine's `edit`, the project's `editor/`, and the package that `[targets] editor` names ([ADR 0093](0093-visual-editor.md)).

## Choices
1. **Assets are remembered by content.** `on_reload` loads everything again after each edit, and the same bytes give the same id, so nothing piles up on the GPU. Since [ADR 0071](0071-each-load-its-own-across-reloads.md), the nth load of a content in a build that takes over gets the nth thing loaded with it, so two loads in one build are two, as in the shipped game; a target, which is drawn into, is new for each build.
2. **An amber bar means the last edit did not load; a red one means the game stopped.** The last frame stays on the screen under the red one. After a trap, a good build goes on from the last checkpoint, at most about a second old.
3. **Only the manifests and the packages the game library reaches are watched,** so a log or a saved game elsewhere in the project does not reload it. Files are polled, every 50 ms: Blood's `watch` package needs an FFI grant, which Ring 1 may not have.
4. **Native archives stay in the engine.** Each staged package that links them has a symlink to the engine's `vendor/`. This replaces the `~/.cache/sausage` plan of ADR 0004: one engine folder already is once per machine. Since Blood 0.0.23, which refuses a library folder that is a link, `vendor/` is a real folder with a link for each file.
5. **Sync leaves the engine's tests out** and lists the packages in `sausage.lock`. It takes 3 ms when nothing changed. Since [ADR 0074](0074-core-and-optional-modules.md) it stages only the packages that the game's manifests reach.
6. **`sausage new` copies `packages/cli/templates/game`,** real files that are easy to read and change. Since [ADR 0083](0083-the-spine-of-a-game.md) that is a small whole game.
7. **`sausage build` asks Blood for the dependency graph** (`blood pkg info`) instead of reading manifests.

## Limits
- **Call `add_target` in `on_reload` without a condition.** Behind "only if I have none", a second target of the same size can get the first one's id.
- **An asset whose bytes are in the code stays on the GPU** after they change, until `sausage dev` ends. One from a file in `assets/` is replaced in place, without a build: see [ADR 0017](0017-asset-files.md).
- **A network only through `platform.Sockets`.** Its links stay open across a reload since [ADR 0074](0074-core-and-optional-modules.md). Steam's relay is not there.
- **Edits to the engine need a restart** of `sausage dev`.
- **The state type must fit ADR 0005's bounds,** or the glue does not compile.
- **Not tried on macOS.** Windows came with [ADR 0034](0034-windows-as-built.md). AddressSanitizer covers the runner, not the game library: Blood links the runtime statically, and the library would need a shared one.
