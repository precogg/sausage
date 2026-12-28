# ADR 0014: Game Options, Profiles, and Headless Presentation

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0002](0002-hot-state-and-checkpoint-spine.md), [ADR 0008](0008-build-run-dev.md)

## Context
Every real game needs user-configurable options—audio volumes, video/display settings, keybindings, accessibility, and game-specific settings—plus deterministic defaults for dev and headless test runs. Without an engine-level primitive, games either build stringly-typed CVar bags (losing type safety and hot-reload guarantees) or couple settings directly to one UI framework (making custom presentation, headless testing, and agent control painful).

Blood `0.0.19` already gives Sausage the exact tools to avoid both traps:
- `@deriver` reflection over `std.meta.Field` (`attrs`, `doc`, `refined` with compiler-generated `holds(v) -> bool`, `default`, and `born`).
- Algebraic `service` / `layer` / `provide` isolation across Ring 1 and Ring 2.
- Structured Postel diagnostics (`core.Diagnostic`) and `core.HotState` schema migration.

Note on Blood `0.0.19` `std.meta.AttrValue`: attributes support `Bool`, `Int`, `Str`, `Fn`, and `Variant`, with **no `Float` variant**. Built-in numeric sliders therefore use exact integer units (e.g. `u32` percent `0..100`, pixels, Hz, degrees), which also avoids float precision drift in diff-only TOML persistence; fractional float fields can still supply string bounds or refined `f32` types.

## Decision

### 1. Package Boundaries (Three-Ring Isolation)
- **`packages/options` (Ring 1; depends on `core`, `platform`, `toml`; zero `allow_ffi`, zero `ui` dep):**
  Owns `@derive(options.Schema)`, built-in engine option structs, `Bundle<G>` composition, layered resolution with provenance, Postel TOML/JSON codec, diff-only serialization, and the headless `options.Session<G>` controller.
- **`packages/options_ui` (Ring 1; depends on `options`, `ui`):**
  Ships a default, zero-allocation `sausage_ui` options panel over `options.Session<G>` with `ui.Style` theming, 1–4 seat couch focus navigation, and optional per-path widget overrides. Keeping it separate from `packages/options` and `packages/ui` keeps `options` 100% headless and `ui` free of `toml`.
- **`packages/platform` (Ring 1 service contracts):**
  Adds `service OptionStore` (`load() -> Option<str>`, `save(toml: str) -> bool`) with Ring 1 `MemoryStore` / `NullStore` for headless runs and tests. Display mode changes (`platform.Display`) and input binding-table / raw-input capture hooks extend `platform` + `packages/sdl3` (Ring 2) as those backends are wired.

### 2. Typed Structs + `@derive(options.Schema)`
Options are plain Blood structs with explicit defaults, deriving `options.Schema`, `std.Json`, and `core.HotState`:

```blood
@derive(options.Schema, std.Json, core.HotState)
pub struct AudioOptions {
    /// Overall volume across all buses.
    @options.Schema(label: "Master Volume", min: 0, max: 100, step: 5)
    pub master: u32 = 100u32
    @options.Schema(label: "SFX", min: 0, max: 100, step: 5)
    pub sfx: u32 = 85u32
    @options.Schema(label: "Music", min: 0, max: 100, step: 5)
    pub music: u32 = 70u32
    @options.Schema(label: "Mute All")
    pub muted: bool = false
}
```

- **Built-in sections:** `AudioOptions` (mapped to `platform.AudioBus`), `VideoOptions` (window mode, resolution, vsync, fps cap, msaa, shadow/render quality), `InputOptions` (bindings, deadzones, invert, rumble), and `AccessOptions` (UI scale %, screen shake, high contrast, captions).
- **Pluggable game section:** A game composes its own `G: options.Schema + std.Json + core.HotState` (or `options.Empty`) into one typed root:
  `options.Bundle<G> { audio, video, input, access, game: G }`.
  Gameplay reads `opts.game.<field>` directly with zero allocations and zero string lookups.
- **Metadata from Blood itself:** `///` doc comments supply descriptions/tooltips; `enum` variants supply choice labels; `refined` predicates validate ranges; `@options.Schema(...)` supplies UI/lifecycle hints (`label`, `min`, `max`, `step`, `scope: .User | .Dev`, `confirm_revert_sec`, `restart_required`).
- **Postel TOML & diff-only save:** Unknown keys emit `core.unknown_field` with `did_you_mean`; out-of-range or invalid values emit structured `core.Diagnostic` and never propagate `NaN`. Saving writes **only** fields that differ from resolved defaults so future default updates are never shadowed by stale user files.

### 3. Layered Resolution & Profiles
Options resolve through a strict precedence stack (lowest → highest), tracking per-field provenance (`.Default`, `.Profile`, `.ShipToml`, `.User`, `.Override`):

1. **Compiled struct defaults** (always valid).
2. **Profile preset** (`.Ship`, `.Dev`, `.Headless`, or game-defined):
   - `.Headless` sets `video.window_mode = .Offscreen`, `video.vsync = false`, `video.fps_cap = 0`, `audio.muted = true` (paired with `platform.AudioProbe`), and **skips user disk config** so a developer's local `options.toml` cannot flake tests.
   - `.Dev` enables `scope: .Dev` items and dev-friendly defaults.
3. **Shipped `defaults.toml`** (optional game overrides).
4. **Persisted user `options.toml`** (via `OptionStore`, skipped in `.Headless`).
5. **CLI / Env / Dev-Bridge overrides** (`--opt path=value`, `SAUSAGE_OPT_*`, live bridge RPC).

### 4. Two-Tier Keybindings (Preserving Tape Determinism)
- **Tier 1 (Engine-standard bindings):** Maps raw keyboard scancodes and gamepad buttons/axes onto `platform.SeatInput` (`BTN_*`, `UI_*`, sticks, deadzone) per seat—replacing the hardcoded tables in `packages/sdl3/csrc/sdl3_shim.c`. Games may supply display labels for each standard slot (e.g. `BTN_SOUTH` → `"Jump"`).
- **Tier 2 (Optional named game actions):** Games that exceed the standard pad layout may declare additional named actions in their `InputMap` (`"emote_1"`, `"quick_save"`) resolved through the same binding table.
- **Input-boundary translation:** Hardware-to-semantic mapping happens in the input layer *before* `InputFrame` reaches gameplay or `runner/tape.blood`. Recorded loop-tapes and Game Tapes therefore remain valid even after keys are rebound. Function keys `F1`–`F12` remain reserved for `sausage dev` tools when running under the runner.
- **Text format:** Bindings serialize as readable tokens (`"Key:Space"`, `"Pad:South"`) with Postel normalization (`"space"` → `"Key:Space"`).

### 5. Headless Presentation Model (`options.Session<G>`)
`options.Session<G>` is a pure Ring 1 state machine with zero UI or GPU dependencies:
- Holds live values, staged `draft` edits, dirty flags, category filtering (hiding `.Dev` options in `.Ship`), interactive rebind state (`begin_rebind(seat, target)` → `feed_raw_input(evt)` with conflict resolution), and a countdown timer for `confirm_revert_sec` display changes (auto-reverting unconfirmed mode switches).
- Exposes a flat queryable view (`categories()`, `items(cat)`) with widget kind (`Toggle`, `Slider`, `Choice`, `KeyBind`, `Action`), formatted value, normalized `0..1` position, and disabled/dirty state.
- Exposes semantic mutations (`toggle`, `step`, `set_normalized`, `apply`, `revert`, `reset_category`, `confirm_pending`).

Games choose their level of customization:
1. **Out of the box:** Call `options_ui.panel(mut v, mut session, style)` inside `sausage_ui`.
2. **Themed / slot-overridden:** Customize `ui.Style`, filter/reorder categories, or plug custom row renderers for specific paths.
3. **Fully bespoke:** Skip `options_ui` and drive `options.Session<G>` directly from any custom menu or 3D diegetic UI.

### 6. Lifetime Across Hot-Reload & Loop-Tape
- **Options live outside `GameState`.** The host (`app/` or `runner`) owns the live `Bundle<G>`, applies engine sections (`Audio`, `Video`, `Input`) on change, and passes the resolved options read-only into `tick` / `draw`.
- Rewinding a loop-tape ([ADR 0010](0010-record-and-loop.md)) or rolling back a trap ([ADR 0005](0005-hot-reload-seam-as-built.md)) therefore does **not** undo a player's volume, window size, or rebindings.
- Because `Bundle<G>` derives `core.HotState`, adding or editing fields in the game's `G` struct during `sausage dev` migrates cleanly across code reloads using the same Tier 2/3 path as `GameState`.

### 7. Observability & Agent Access
- `Session.dump_json()` emits current values, defaults, dirty flags, and provenance for every field.
- Game Tape headers record the resolved options snapshot so `sausage tape diff` can flag settings differences between runs.
- `sausage dev` / bridge exposes `options.schema`, `options.get`, `options.set`, and `options.reset` so tests and agents can toggle settings directly—or exercise `options_ui` through synthetic `Input` + `ui.dump_tree()`.

## Consequences
- **Zero-boilerplate game settings:** Adding a field to a game's `GameplayOptions` struct immediately gives it TOML persistence, CLI override support, Postel diagnostics, hot-reload migration, JSON inspection, and an out-of-the-box UI control.
- **Deterministic headless runs:** `.Headless` profile + `NullStore` guarantee local developer preferences never leak into CI or agent tests.
- **Incremental implementation path:** `packages/options` + `packages/options_ui` + `platform.OptionStore` + `AudioOptions` apply can land first on Ring 1; `sdl3` runtime display switching and input-map / rebind-capture hooks plug into the same contract afterward without changing the schema or UI layers.

## Limits & Open Items
- ~~**Audio & display live backends:** `platform.Audio` currently has `AudioProbe` (live `packages/audio` is not yet built), and `sdl3.Session` does not yet expose runtime window-mode/vsync changes or raw-key capture; those appliers remain no-ops or probe-only until the Ring 2 hooks land.~~ All three are there: sound in `packages/audio` ([ADR 0016](0016-audio-as-built.md)), `platform.Window.set_mode` and `set_present_mode` ([ADR 0029](0029-window-and-cursor.md)), and raw keys and pads, which `options.RawInput` takes ([ADR 0033](0033-sdl3-input-and-os-wrappers.md)). A game hands its `VideoOptions` to `platform.Window` itself, as `games/ragball/shell/src/options.blood` does.
- **Runner ABI bump:** Passing `Bundle<G>` outside `GameState` across `packages/host` / `packages/guest` requires extending `HOT_ABI` and the generated dev glue in `packages/cli` when `sausage dev` integration lands.
- **No float attributes in `std.meta.AttrValue`:** Float-typed options rely on integer-scaled units or string-parsed bounds until Blood adds float attribute values.

## As Built (Ring 1)
- **`options.Schema`** flattens a struct into numbered fields: `describe`, `read_field`, `write_field`, `field_count` and `defaults`. Its attribute also has `unit`, `listens`, `seat` and `context`. All but `unit`, together with `scope`, `restart_required` and `confirm_revert_sec`, hold for everything inside a nested struct. A number without `min` and `max` is refused when the code is checked. Fractions are written `min_text: "0.1"`.
- **`Bundle<G>`** implements `core.HotState` by hand: `game: G` has no default that could be written there, and the deriver asks for one.
- **Bindings** are a typed struct for each seat, `input.seat_0.keys.south`. A game's named actions are `options.Binding` fields in its own struct, so they take part in rebinding and conflicts. Swaps only happen inside one `context`, so a key may both jump and confirm in a menu. Pad letters (`"Pad:A"`) are refused with a suggestion, because they are not in the same place on every pad.
- **Applying them:** the shim's table is gone. A game binds the first seat's keys with `platform.Input.bind_keys` ([ADR 0058](0058-game-key-bindings-pad-makers-and-key-labels.md)); turning `options.Binding`s into `platform.KeyBinding`s is still the game's.
- **Unconfirmed changes are never saved.** `to_toml` has the last confirmed value until `confirm_pending`.
- **`.Dev` options in `.Ship`** are neither applied nor shown, but what the file says about them is written back.
- **`options_ui`** has its own message type, so a game draws the panel in a `ui.View<options_ui.Msg>` of its own. Blood 0.0.19 refuses a block that captures a local inside a view whose message type is generic. Rows that a game draws itself send `Msg.Custom`.
- **Open:** the precedence stack is strict, so a shipped `defaults.toml` that sets `video.window_mode` also covers the `.Headless` preset.
