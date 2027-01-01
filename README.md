<div align="center">

<img src="site/img/icon.svg" alt="Sausage" width="88">

# Sausage

**A native game engine written in [Blood](https://github.com/anomalyco/blood), built for humans and coding agents.**

[Website](https://sausage-engine.org) · [Get started](#get-started) · [Set up your agent](#set-up-your-agent) · [Guides](skills/sausage/references/README.md) · [Examples](examples/README.md) · [Architecture](docs/ARCHITECTURE.md)

</div>

<p align="center">
  <a href="games/ragball/README.md"><img src="site/img/meadow.jpg" alt="Meadow Park in Ragball — four jetpack ragdolls contesting the ball" width="32%"></a>
  <a href="games/ragball/README.md"><img src="site/img/neon.jpg" alt="Neon Heights in Ragball — glowing night arena" width="32%"></a>
  <a href="games/ragball/README.md"><img src="site/img/frost.jpg" alt="Frostbite Bowl in Ragball — snowy pine stadium" width="32%"></a>
</p>
<p align="center">
  <em><a href="games/ragball/README.md">Ragball</a>: four active-ragdoll players with jetpacks — 4,456 lines of Blood, 12.5 MB ship binary, 0 MB dev tools linked.</em>
</p>

> [!WARNING]
> **Sausage is early pre-alpha (`0.0.1`) and will change a lot, with no backward compatibility before `1.0`.**
> It targets Blood `0.0.30` and currently supports **Linux x86-64**, **Windows x86-64** (both on Vulkan) and **macOS on Apple silicon** (Metal).

Sausage puts game rules, assets, rendering, physics, UI, audio, networking, and observability into one coherent Blood workspace — with thin, statically linked, batched C/C++ shims (`SDL3` / `SDL_GPU`, `JoltPhysics`, `ENet`, `libsodium`, `libopus`) isolated behind Blood's algebraic effect system (`service` / `layer` / `provide`).

- **Compiler-enforced three-ring isolation.** Pure Ring 0 `sim/` rules have zero FFI, zero clocks, and zero threads (`caps: []`); Ring 1 `game/` uses swappable algebraic services; only Ring 2 `app/` links native backends. Production builds refuse to link dev or editor code (`0 MB` shipped).
- **Sub-millisecond hot-reload & loop-tape.** Save a file and `sausage dev` swaps your code into the live window (~0.3 ms state handoff, automatic schema migration when `GameState` changes, and trap-firewall rollback if your edit crashes). Press **F5** to record a moment and watch it loop under each edit.
- **Built for human + agent collaboration.** Run `sausage ask "Jump late"` so a human records a moment once and your agent gets a filmstrip, inputs, and live loop; use `sausage say --arrow ...` to point at a tick in-game; or drive everything autonomously with `sausage dev --headless`, virtual gamepads, screenshots, z-fighting checks, a 30-second DVR, and per-actor decision traces.
- **Text-first with full code parity.** Blueprints (`.bp.toml`), scenes (`.scene.toml`), physics rigs (`.rig.toml`), cameras (`.cam.toml`), looks (`.look.toml`), effects (`.fx.toml`), and WGSL shaders (`.saus.wgsl`) live in plain text with Postel's Law diagnostics — or construct the exact same typed structs directly in Blood.
- **Zero-allocation hot paths.** Simulation, pools, transform graphs, navigation, animation blending, and 4-seat UI are guarded with `@budget(max_heap_allocs: 0)` and `sausage test --max-allocs 0`.
- **Batteries included.** Vulkan and Metal renderer, Jolt articulated physics, procedural humanoids, NavMesh/flow-field navigation, multi-bus DSP audio, host-authoritative netcode + deterministic chaos lab, Opus voice chat, Steamworks integration, `.patty` content packs, and mods.

## Get started

Install [Blood](https://github.com/anomalyco/blood#get-started) first (`0.0.30`; Sausage uses the version pinned by each project's `workspace.blood`).

**Linux (x86-64) and macOS 15+ (Apple silicon):**

```sh
curl -fsSL https://sausage-engine.org/install.sh | sh
export PATH="$HOME/.sausage/bin:$PATH"
```

**Windows (x86-64, PowerShell):**

```powershell
irm https://sausage-engine.org/install.ps1 | iex
```

Create and run a complete starter game (title screen, playable round, pause, options, saves, and hot-reload):

```sh
sausage new kitchen && cd kitchen
sausage doctor
sausage dev                 # play; every saved edit reloads live (F1 collapses the deck)
sausage test --max-allocs 0
sausage build --release     # build/kitchen + build/kitchen.packs/ + build/licenses/
```

| Platform | Requirements | Status |
|---|---|---|
| Linux x86-64 | glibc 2.31+, Clang 16+, Vulkan driver (Mesa `lavapipe` works headlessly) | Supported |
| Windows 10/11 x86-64 | Clang 16+, MSVC C++ Build Tools, Vulkan driver ([ADR 0034](docs/decisions/0034-windows-as-built.md)) | Supported |
| macOS 15+ on Apple silicon | Apple's command line tools (`xcode-select --install`); Metal comes with the system ([ADR 0110](docs/decisions/0110-metal-shaders-by-default.md)). Built games are not signed or notarized | Supported |

Shipped x86-64 binaries target `x86-64-v3` (AVX2). `sausage update` installs new releases on demand without touching existing games; `sausage toolchain use <ver>` moves a project between installed releases (`sausage guide releases`).

<details>
<summary><strong>Build from source</strong> (for engine development or local checkouts)</summary>

Requires [Blood](https://github.com/anomalyco/blood#get-started), `bun`, `cmake`, `ninja`, and a C++17 compiler (`clang`/`gcc` on Linux; Apple's command line tools on macOS; `clang-cl` + Visual Studio C++ tools on Windows).

```sh
git clone https://github.com/precogg/sausage && cd sausage

# Once: build pinned SDL3, JoltPhysics, ENet, and libsodium into vendor/
bun tools/build_deps.ts
# Optional: include libopus for voice chat
bun tools/build_deps.ts --with voice
# Optional: include the OpenXR loader for VR headsets on a PC
bun tools/build_deps.ts --with xr

# Once: fetch Blood's own stdlib packages
blood pkg fetch

# Build the `sausage` CLI and add it to PATH
blood build packages/cli -o build/sausage
export SAUSAGE_HOME="$PWD" PATH="$PWD/build:$PATH"
sausage doctor

# Play the included Ragball showcase game
(cd games/ragball && sausage run)
```

If Blood warns about a group-writable cache directory, run `chmod go-w ~/.cache/blood ~/.cache/blood/toolchain` ([ARCHITECTURE.md §3.1](docs/ARCHITECTURE.md#31-the-version-of-blood-and-how-to-raise-it)).

</details>

## Set up your agent

Paste this prompt into your coding agent:

```text
Set up Blood (https://github.com/anomalyco/blood) and Sausage (https://github.com/precogg/sausage), then read both skills (`skills/blood/SKILL.md` and `skills/sausage/SKILL.md`).
```

An agent can play, edit, inspect, and verify a Sausage game headlessly — no display, no audio hardware, no fragile GUI automation:

```sh
SDL_AUDIO_DRIVER=dummy sausage dev --headless &     # watches and hot-reloads in the background
sausage pad plug 1 && sausage pad tap 1 south       # drive virtual gamepads by seat
sausage look                                        # .sausage/dev/look.png + z-fighting check
sausage dvr state round.score                       # read live state by path (or --json)
sausage dvr export --last 5 --name jump             # export a deterministic take
sausage loop run .sausage/dev/takes/jump            # replay headlessly; pinpoints first diverging tick & field
sausage dev --stop                                  # stop only this project's runner
```

Every `sausage` verb supports `--json` (`dev` supports `--jsonl`) with deterministic exit codes (`0` ok, `1` failure, `2` usage/manifest, `3` toolchain drift, `4` crash/timeout, `101` Blood trap). Look up exact API signatures with `blood show --sig --docs <pkg>.<Symbol>`.

## What a Sausage game looks like

### Pure Ring 0 rules (`sim/src/round.blood`)

Game rules depend on zero engine services and zero FFI — they take inputs and `dt`, update plain structs, and emit typed `Fact` events:

```rust
@derive(Copy, Eq, std.Json, core.HotState)
pub enum Fact {
    Jumped { at: core.V3 }
    Landed { at: core.V3, speed: f32 }
    Took { at: core.V3, count: u32 }
    TimeUp { count: u32 }
}

pub fn Round.step(mut r: Round, wishes: [Wish], dt: time.SimTime, mut events: world.Events<Fact>) {
    if !dt.is_positive() || r.over() { return }
    let s = dt.to_secs()
    let wish = wishes[0]
    let on_ground = r.hero.y <= 0.0f32
    r.speed = core.V3.new(wish.x * SPEED, if on_ground { 0.0f32 } else { r.speed.y - GRAVITY * s }, wish.z * SPEED)
    if on_ground && wish.jump {
        r.speed.y = JUMP
        events.emit(.Jumped { at: r.hero })
    }
    // ...
}
```

### Hot-reloadable state vs. presentation (`game/src/state.blood`)

Everything a tick decides by lives in `GameState` (`@derive(std.Json, core.HotState)`), so `sausage dev` carries it across reloads, loops, and DVR rewinds — even when you add new fields. Presentation (`fx`, `ui`, `sfx`, `vfx`) lives in `GameShow` and rebuilds cleanly on reload:

```rust
@derive(std.Json, core.HotState)
pub struct GameState {
    pub clocks: time.ClockTree = time.ClockTree.new()
    pub seats: input.SeatManager = input.SeatManager.new(input.DisconnectPolicy {})
    pub phase: time.Machine<Phase> = time.Machine { current: .Title, previous: .Title }
    pub round: sim.Round = sim.Round {}
    pub events: world.Events<sim.Fact> = world.Events.new<sim.Fact>(EVENTS)
    pub rig: camera.CameraRig = camera.CameraRig.new()
    pub record: Record = Record {}
}
```

### Plain-text authoring (`assets/look/meadow.look.toml`, `assets/fx/goal.fx.toml`)

Looks, effects, rigs, blueprints, and scenes are plain TOML files that reload on save without recompiling (and map 1:1 to typed Blood structs):

```toml
[shadows]
distance = 80
softness = 2
contact = 0.25

[camera]
tonemap = "filmic"
exposure = 1.15
bloom = 0.35
bloom_blend = "soft_light"
```

### Live collaboration in the dev deck

<p align="center">
  <img src="docs/images/0107-dev-deck.jpg" alt="Sausage dev deck showing the live timeline, frame cost, state inspector, and agent controls overlaid at the bottom of a running game" width="760">
</p>

```sh
sausage ask "Run at the edge and jump late"          # player records once; loops live under your edits
sausage loop wait                                    # before/after filmstrip + new end state
sausage say "Clips here" --at 410 --arrow 0.6,0.4,0.5,0.5 --wait
sausage request --hold '{"go": "menu"}'              # steer the running game in its own schema
sausage editor                                       # in-game 3D scene editor (F4); writes canonical .scene.toml
```

## Batteries included

All 55 engine packages live in [`packages/`](packages/), organized by Blood's compile-time capability rings:

| Ring / Area | Packages |
|---|---|
| **Ring 0 — Pure Simulation** (`caps: []`, zero FFI) | [`core`](packages/core/) (math, rays, curves, RNG, diagnostics), [`world`](packages/world/) (`Handle`, `Pool`, `SparseMap`, `TransformGraph`, `Events`, `SpatialGrid2D`), [`time`](packages/time/) (`SimTime`, `ClockTree`, `Machine`), [`geo`](packages/geo/) (procedural meshes & 2D layout), [`nav`](packages/nav/) (NavMesh, grids, flow fields, steering), [`nav_bake`](packages/nav_bake/) (3D scene → NavMesh), [`jobs`](packages/jobs/) (multi-tick queues & budgets) |
| **Ring 1 — Rendering, Scenes & Figures** | [`platform`](packages/platform/) (algebraic service contracts), [`gpu`](packages/gpu/) (render graphs & cooked shaders), [`render`](packages/render/) (stylized Forward+ renderer), [`look`](packages/look/) (sky, fog, post-processing), [`camera`](packages/camera/) (camera rig), [`anim`](packages/anim/) (skeletons & pose blending), [`rig`](packages/rig/) (`.rig.toml` physics rigs), [`human`](packages/human/) (parametric humanoid figure), [`human_nav`](packages/human_nav/) (figure navigation), [`scene`](packages/scene/) (`.bp.toml` / `.scene.toml` & 3-way merge), [`scene_physics`](packages/scene_physics/) (scene colliders & stepper), [`effort`](packages/effort/) (frame-budget governor) |
| **Ring 1 — UI, Input, Audio, FX & Saves** | [`ui`](packages/ui/) (0-alloc declarative UI & 4-seat focus), [`ui_kit`](packages/ui_kit/) (optional: sortable tables & rich text to read), [`text`](packages/text/) (rich text, prompts, i18n, MSDF fonts), [`input`](packages/input/) (multi-seat pads & bindings), [`input_ui`](packages/input_ui/) (binding widgets), [`options`](packages/options/) (typed option schemas), [`options_ui`](packages/options_ui/) (auto-built options menu), [`sfx`](packages/sfx/) (cues, buses, synth, snapshots), [`vfx`](packages/vfx/) (particles, trails, decals), [`fx`](packages/fx/) (unified effect bundles & haptics), [`save`](packages/save/) (checksummed slots & cloud sync), [`awards`](packages/awards/) (achievements & stats ledger) |
| **Ring 1 — Assets, Netcode, Voice & CLI** | [`assets`](packages/assets/) (`.patty` packs & VFS), [`cook`](packages/cook/) (incremental asset/shader cooker), [`content`](packages/content/) (DLC & mod delivery), [`netcode`](packages/netcode/) (quantized snapshots, seats, prediction), [`voice`](packages/voice/) (spatial & radio voice routing), [`xr`](packages/xr/) (optional: what a game asks of a headset), [`observe`](packages/observe/) (Game Tape, filmstrips, diffs, video), [`cli`](packages/cli/) (`sausage` CLI & guides) |
| **Ring 2 — Native Backends** (`allow_ffi`) | [`sdl3`](packages/sdl3/) (window, input, `SDL_GPU`), [`jolt`](packages/jolt/) (batched JoltPhysics), [`audio`](packages/audio/) (48 kHz multi-bus SDL mixer), [`net`](packages/net/) (ENet UDP & libsodium), [`steam`](packages/steam/) (Steamworks lobbies, SDR, Cloud, Workshop), [`openxr`](packages/openxr/) (optional: a VR headset on a PC), [`voice_native`](packages/voice_native/) (SDL mic & libopus) |
| **Dev & Editor Only** (never ships in `app/`) | [`host`](packages/host/), [`runner`](packages/runner/), [`guest`](packages/guest/), [`deck`](packages/deck/), [`edit`](packages/edit/), [`inspect`](packages/inspect/), [`netlab`](packages/netlab/), [`net_dev`](packages/net_dev/), [`voice_dev`](packages/voice_dev/), [`content_dev`](packages/content_dev/), [`ui_probe`](packages/ui_probe/) |

## Explore further

| Goal | Start here |
|---|---|
| Learn to build a game | [Guides index](skills/sausage/references/README.md) (or `sausage guide spine`, `play`, `api`, `traps`) |
| Read a small complete game | [`examples/fireflies/`](examples/fireflies/README.md) (built on the `sausage new` spine) |
| Study a full showcase game | [`games/ragball/`](games/ragball/README.md) (active ragdolls, 3 venues, bots, Baku art pipeline) |
| Browse all 19 engine sandboxes | [`examples/README.md`](examples/README.md) |
| Configure a coding agent | [`skills/sausage/SKILL.md`](skills/sausage/SKILL.md) |
| Understand engine internals & ADRs | [`docs/README.md`](docs/README.md) · [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) · [`docs/decisions/`](docs/decisions/README.md) |
| Hack on the engine itself | [`AGENTS.md`](AGENTS.md) · [`docs/UPGRADE.md`](docs/UPGRADE.md) |

## Issues and license

Bug reports and ideas are welcome in [issues](https://github.com/precogg/sausage/issues). We're not taking outside pull requests. Report security problems [privately](.github/SECURITY.md).

Sausage is dual-licensed under either of:

- Apache License, Version 2.0 ([LICENSE-APACHE](LICENSE-APACHE))
- MIT License ([LICENSE-MIT](LICENSE-MIT))

at your option.

Third-party libraries, shaders, and fonts carry their own licenses; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
