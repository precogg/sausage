---
name: sausage
description: Make, play, test, inspect and ship a game with the Sausage engine, in Blood. Use when a task touches a folder with a `sausage.toml`, names the `sausage` command, or asks to build a game with Sausage.
---

# Sausage

A native game engine written in [Blood](https://github.com/anomalyco/blood), built to be driven by humans and coding agents: every game can be played, seen, scrubbed, diffed and verified with or without a window.

> **Prerequisite:** Sausage games are written in Blood (`0.0.30`). Also load Blood's own skill (`blood guide std`, `blood guide traps`, or `skills/blood/SKILL.md` from `anomalyco/blood`).

## Begin

1. `sausage --version` reports which Sausage and Blood versions are active, and what the current project pins. A project's `[engine]` pin dispatches automatically.
2. `sausage doctor` checks Blood, Clang, Vulkan (or Mesa software fallback), and required tools.
3. `sausage new <folder>` scaffolds a complete three-ring game (title, round, pause, results, options, save). In an existing game, read `sausage.toml`, `sim/`, and `game/src/state.blood` first.
4. Read [references/spine.md](references/spine.md), then [references/play.md](references/play.md), [references/api.md](references/api.md), and [references/traps.md](references/traps.md). All 38 topics live in [references/README.md](references/README.md) and offline via `sausage guide <topic>`.

## The two dev loops

### 1. Autonomous headless loop (no display needed)

```sh
SDL_AUDIO_DRIVER=dummy sausage dev --headless &     # watches, hot-reloads, keeps state
sausage pad plug 1                                  # virtual gamepad on seat 1
sausage pad tap 1 south                             # press and release (sleep 0.2 after)
sausage pad hold 1 move-up move-right               # hold until next `pad hold 1`
sausage touch down 1 200 300                        # a finger without a touch screen: says whose it is (pad, view, world)
sausage look                                        # .sausage/dev/look.png + z-fight check
sausage dvr state round.score                       # inspect live state by path
sausage dvr export --last 5 --name jump             # save a deterministic take
sausage loop run .sausage/dev/takes/jump            # replay headlessly and diff every tick
sausage dev --stop                                  # stop THIS project's runner (never pkill)
```

### 2. Human-in-the-loop playtest (when a player has a window open)

```sh
sausage ask "Run at the edge and jump late"         # player records once; you get filmstrip + trace + live loop
# edit sim/ or game/ — reloads automatically into the looping take
sausage loop wait                                   # before/after filmstrip + new end state (or compile/trap error)
sausage say "Clips the wall here" --at 410 --arrow 0.6,0.4,0.5,0.5 --wait
sausage loop stop                                   # hand control back to the player
```

Always inspect generated PNGs (`look.png`, `filmstrip.png`, `smoke.png`) before claiming something looks right. At the end of any change, run `sausage check` and `sausage test`.

## Already exists — do not hand-roll

Add any engine package in `package.blood` via `Dep { name: "<pkg>", source: .Path { path: "../.sausage/packages/<pkg>" } }` and run `sausage sync`. Look up exact signatures with `blood show --sig --docs <pkg>.<Symbol>` or `blood map .sausage/packages/<pkg> --kind fn --sig` — never guess.

| Job | Engine package(s) | Guide |
|---|---|---|
| Math, rays, curves, RNG, fixed step, diagnostics | `core`, `time` (`SimTime`, `ClockTree`, `Machine`) | [api](references/api.md) |
| Entities, handles, pools, hierarchy, events, 2D grid | `world` (`Handle<T>`, `Pool<T>`, `SparseMap`, `TransformGraph`, `Events`, `SpatialGrid2D`) | [world](references/world.md) |
| Procedural 3D meshes, 2D paths, scatter & placement | `geo` (boxes, lathes, sweeps, tubes → GSM2) | [geo](references/geo.md) |
| Navigation meshes, grids, flow fields, steering, baking | `nav`, `nav_bake`, `human_nav` | [jobs](references/jobs.md) |
| Multi-tick work queues, budgets, frame effort governor | `jobs` (`JobQueue`, `WorkBudget`, `Cadence`), `effort` | [jobs](references/jobs.md) |
| Blueprints, scenes, live 3-way merge, scene physics | `scene` (`.bp.toml`, `.scene.toml`), `scene_physics`, `edit` | [scenes](references/scenes.md), [edit](references/edit.md) |
| Rendering, custom surface/UI/text shaders, sky/fog/post | `render`, `gpu`, `look` (`.look.toml`), `camera` (`.cam.toml`) | [looks](references/looks.md), [assets](references/assets.md) |
| Rigid & articulated physics, text rigs, skeletal animation | `jolt` (via `platform.Physics`), `rig` (`.rig.toml`), `anim`, `human` (`.human.toml`) | [figures](references/figures.md) |
| Declarative 0-alloc UI, 4-seat focus, rich text, fonts | `ui`, `ui_kit` (optional: tables, rich text to read), `text`, `input_ui`, `options_ui`, `ui_probe` (dev only) | [ui](references/ui.md) |
| Multi-seat input, keybindings, options, saves, awards | `input`, `options`, `save`, `awards` | [input](references/input.md), [options](references/options.md) |
| Audio mixer, bus racks, synth cues, particles, haptics | `audio` (via `platform.Audio`), `sfx`, `vfx`, `fx` (`.fx.toml`) | [audio](references/audio.md) |
| Networking, chaos lab, host-authoritative netcode, voice | `net`, `netcode`, `netlab`, `voice`, `voice_native`, `steam` | [net](references/net.md), [online](references/online.md), [voice](references/voice.md), [steam](references/steam.md) |
| VR: both eyes, hands, pulses, a simulator at the desk, a headset on a PC | `xr` (via `platform.Render.render_stereo`), `openxr`, `xr_dev` (dev only) | [headset](references/headset.md) |
| Asset cooking, `.patty` content packs, DLC, modding | `assets`, `cook`, `content`, `content_dev` | [assets](references/assets.md), [packs](references/packs.md), [mods](references/mods.md) |
| Game Tape, filmstrips, turntables, diffs, video export | `observe` | [observe](references/observe.md), [dvr](references/dvr.md) |

## The CLI

Every verb except streaming `dev` accepts `--json` (single JSON object on stdout; `dev` takes `--jsonl`).
Exit codes: `0` ok · `1` check/test/game failure · `2` usage/manifest error · `3` missing/drifted toolchain · `4` crash/timeout · `101` Blood trap.

| Task | Command |
|---|---|
| Start, sync, diagnose | `sausage new <dir>` · `sausage doctor` · `sausage sync` · `sausage --version` |
| Develop & hot-reload | `sausage dev [--headless] [--size WxH] [--jsonl]` · `sausage dev --stop` · `sausage editor` |
| Play, steer & inspect | `sausage pad plug\|tap\|hold\|unplug ...` · `sausage look [--fights]` · `sausage request [--hold] [--step N] JSON` · `sausage host <preset>` |
| Record, loop & ask | `sausage loop record\|play\|stop\|wait\|run` · `sausage ask "PROMPT"` · `sausage say "MSG" [--arrow ...] [--wait]` |
| Time travel & tapes | `sausage dvr state\|diff\|timeline\|export` · `sausage tape timeline\|perf\|diff\|video` · `sausage perf enable\|disable` |
| Scenes & assets | `sausage cook [--fix\|--show]` · `sausage edit discover\|inspect\|query\|pick\|look\|place\|move\|set\|batch\|undo` · `sausage font` · `sausage pack` |
| Verify & ship | `sausage check` · `sausage test [-k PAT] [--max-allocs 0]` · `sausage build --release [--single-file]` · `sausage run [-- --smoke 200]` · `sausage x <tool>` |
| Toolchains & guides | `sausage toolchain install\|list\|use\|default\|uninstall` · `sausage update [--check]` · `sausage guide [topic]` |

## Rules that are easy to break

- **Three rings:** `sim/` (Ring 0) has pure rules only — no clock, files, threads, or engine services (`caps: []`). `game/` (Ring 1) uses algebraic services only, never FFI, and `caps: []` for reloadable packages. Only `app/` (Ring 2) links native backends (`sdl3`, `jolt`, `audio`, `net`, `steam`, `voice_native`). Never link `dev/` or `editor/` into `app/`.
- **State vs. show:** Everything a tick decides by goes in `GameState` (`@derive(std.Json, core.HotState)`, defaults on every field, no fixed-size `[T; N]` arrays). Presentation (`fx.Player`, `fx.Stage`, `ui.View`, `sfx.Bank`, `assets.AssetStore`) lives in `GameShow`.
- **Never edit `.sausage/`:** `sausage sync` overwrites it. Edit your game or the engine repository.
- **Follow diagnostics first:** Errors emit structured `core.Diagnostic` (`code`, `path`, `expected`, `actual`, `did_you_mean`, `fix`). Apply `fix` before guessing.
- **Use `sausage check` / `sausage test`**, not bare `blood check` / `blood test` (which skip `sausage sync`, `sausage cook`, and Ring 0 / ship-isolation rules).

## Common traps → exact fix

| Symptom | Exact fix |
|---|---|
| `let p = v[i]; p.x = 1` doesn't persist | `Copy` structs copy on bind — write `v[i].x = 1` or `for p in mut v` |
| Physics body never collides or raycasts | Layers are bitmasks starting at `1u32`, never `0u32` |
| `platform.Assets.read("level.json")` is empty | Plain `.json`/`.toml` are skipped by `cook` — name game data `*.data.json` / `*.data.toml` |
| `Render.set_frame_*` or UI disappears | `render_frame` clears per-frame state every frame; set it in `draw` before `render_frame`, load meshes/textures in `on_reload` |
| `trait_impl: no impl of core.HotState` | Replace `[T; N]` with `Vec<T>`, `std.SlotMap` with `world.Pool<T>`, move show objects to `GameShow` |
| `service_wiring` in `.sausage/dev/glue` | `draw` only receives `Render`, `Physics`, `Assets`, `Host`, `Telemetry`; move `Audio`/`Input`/`Window` calls to `tick`/`on_reload` |
| `gpu.no_device` on a shared machine | Check GPU VRAM (`nvidia-smi`) before debugging drivers — full VRAM produces the same error |

Full list: [references/traps.md](references/traps.md).

## Install

Linux x86-64 (`glibc 2.31+`, Clang 16+, Vulkan or Mesa `lavapipe`), and macOS 15+ on Apple silicon (`xcode-select --install`; it draws with Metal):

```sh
curl -fsSL https://sausage-engine.org/install.sh | sh
export PATH="$HOME/.sausage/bin:$PATH"
```

Windows 10/11 x86-64 (PowerShell):

```powershell
irm https://sausage-engine.org/install.ps1 | iex
```

From a local checkout (engine development): `bun tools/build_deps.ts && blood pkg fetch && blood build packages/cli -o build/sausage`.

## Where to read next

| Need | Read |
|---|---|
| All 38 topic guides (offline or on GitHub) | [references/README.md](references/README.md) or `sausage guide <topic>` |
| Exact function or struct signature | `blood show --sig --docs <pkg>.<Name>` · `blood map .sausage/packages/<pkg> --kind fn --sig` |
| Small complete reference game on the starter spine | `examples/fireflies/README.md` |
| Full showcase game (active ragdolls, venues, art, bots) | `games/ragball/README.md` |
| Engine internals & contributor rules | `docs/ARCHITECTURE.md` · `AGENTS.md` |
