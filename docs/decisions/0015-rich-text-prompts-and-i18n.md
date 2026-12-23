# ADR 0015: Rich Text, Seat-Bound Input Prompts, Text Effects, and i18n

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0014](0014-game-options.md)

## Context
Expressive game text—Ace Attorney-style dialogue timelines with audio blips and mid-sentence events, Mario & Luigi-style per-glyph wave/bounce/squash motion and stylized shaders, seat-aware controller/keyboard prompt icons that flip live when a player switches devices or rebinds keys, and real localization—is routinely fragmented across separate plugins in traditional engines. When markup, bindings, typewriter reveal, icons, and shaders do not share one pipeline, words jump lines mid-reveal, prompt icons break baseline alignment, and translations drift out of sync with code.

Sausage already has the right primitives to unify all five layers:
- `shaders/surface.part.saus.wgsl` + `Render.add_surface` / `reload_surface` ([ADR 0007](0007-gpu-and-render-as-built.md)) establish the pluggable fragment-shader pattern.
- `packages/ui` already tracks per-seat panes (`v.pane(..., seat, ...)`) and emits batched quads.
- [ADR 0014](0014-game-options.md) owns live per-seat input bindings and locale selection.

## Decision

### 1. Package Boundary: `packages/text` (Ring 1)
- Create a dedicated Ring 1 package **`packages/text`** (depends on `core`, `platform`, `toml`; zero `allow_ffi`, zero `ui` dep).
- `packages/ui` consumes `packages/text` to lay out and emit glyph/icon quads; `packages/cli` and `packages/observe` consume `packages/text` directly to validate locales/markup and inspect resolved text without pulling in UI or GPU code.

### 2. Unified Curly-Brace Markup & Inline Tokens
Rich text, formatting, prompt icons, custom icons, typewriter cues, motion effects, and GPU text shaders share one curly-brace syntax (`{{` and `}}` escape literal braces):

```toml
# locales/en.toml
[dialogue]
objection = "{speed:0.6}{slam}HOLD IT!{/slam}{/speed}{pause:0.25}{event:desk_slam} Press {bind:confirm} to present {color:gold}{wave}{item}{/wave}{/color}."
coins     = "You found {n, plural, one {# {icon:coin} coin} other {# {icon:coin} coins}}!"
```

- **Styling & effects (nestable):** `{color:...}`, `{scale:...}`, `{wave}`, `{bounce}`, `{shake}`, `{tremble}`, `{pop}`, `{slam}`, `{wobble}`, `{rainbow}`, `{fade}`, `{fx:<shader_id>}`.
- **Timeline cues (zero-width markers):** `{speed:<mult>}`, `{pause:<sec>}`, `{blip:<voice>}`, `{event:<name>}`, `{noskip}...{/noskip}`.
- **Inline visual tokens:** `{bind:<action>}` (or `{bind:<action>, seat:<n>}`) and `{icon:<name>}`.
- **Postel diagnostics:** Unclosed tags, unknown tag/icon/action/shader names, and mismatched variable placeholders emit structured `core.Diagnostic` with `did_you_mean`—both at runtime and in `sausage check`.

### 3. Seat-Aware Input Prompt Icons & Pluggable Icon Atlases
- `platform.SeatInput` / `sdl3` reports each seat's **last active device family** (`KeyboardMouse`, `Xbox`, `PlayStation`, `Nintendo`, `SteamDeck`, `GenericPad`).
- Resolving `{bind:action}` for seat `s` looks up seat `s`'s live binding from [ADR 0014](0014-game-options.md) and its active device family, then resolves the matching icon glyph from the active `IconRegistry`. Switching from keyboard to a DualSense mid-sentence updates prompts immediately; in split-screen, each seat's pane shows its own device prompts from the same string.
- Sausage ships a default MSDF/vector prompt icon atlas covering standard keyboard keys, mouse buttons, and Xbox/PlayStation/Nintendo/Generic pads. Games can register custom inline icons (`icons.register("coin", ...)`) or override built-in prompt glyphs (`"pad.south"`) with custom art. Inline icons carry real ascent/descent/advance metrics so they align cleanly on the text baseline.

### 4. Pre-Wrapped Layout & Deterministic Typewriter
Layout and reveal are strictly separated:
1. **Parse → Format (`i18n` + seat bindings) → Shape & Word-Wrap** into a flat, zero-allocation steady-state `TextLayout` (positioned glyphs, inline icons, active effect spans, and timeline markers). Because wrapping happens before reveal, words never jump lines mid-typewriter.
2. **`text.Typewriter` (pure Ring 1 state machine)** advances deterministically on `dt`, revealing glyphs, honoring `{speed}` and `{pause}`, supporting fast-forward / instant-skip (respecting `{noskip}`), and emitting typed events per tick (`Blip { voice, ch }`, `Event(name)`, `Paused`, `Finished`).
3. Headless tests and Game Tape can assert exact reveal ticks and emitted dialogue events without rendering a frame.

### 5. Two-Stage Text Effects: CPU Blood Motion + Fragment-Only `text_fx.part.saus.wgsl`
- **Stage 1 — Per-glyph CPU motion (pure Blood, 0-alloc):**
  Each visible glyph and inline icon passes through its active effect stack with `GlyphCtx { index, span_index, line, time, age_since_reveal }`, mutating `GlyphState { x, y, scale_x, scale_y, rot_rad, skew_x, color, outline }`. Built-in effects cover classic dialogue and RPG motion; games register custom pure-Blood `fn(mut g: GlyphState, ctx: GlyphCtx, args: FxArgs)` handlers that hot-reload live in `sausage dev`.
- **Stage 2 — Fragment-only per-glyph MSDF shaders (`text_fx.part.saus.wgsl`):**
  Upgrades text rendering from the prototype 5×7 bitmap quads in `packages/ui/src/font.blood` to **MSDF (Multi-channel Signed Distance Field) glyph quads** with per-glyph transform (scale/rotation/skew) and attributes (`glyph_uv`, `atlas_uv`, `color`, `outline`, `time`, `age`, `glyph_index`, `p0..p3`).
  - The built-in MSDF fragment shader provides crisp scaling, outline, drop shadow, glow, and vertical gradients in one pass.
  - Custom pixel effects mirror `shaders/surface.part.saus.wgsl`: games include `text_fx.part.saus.wgsl`, implement `@fragment fn main(g: TextGlyph) -> @location(0) vec4f` (foil shimmer, fire, chromatic glitch, halftone, frost, dissolve), and register/hot-reload via `Render.add_text_fx` / `Render.reload_text_fx`. Vertex geometry stays engine-owned so CPU Blood motion and GPU fragment effects compose cleanly without custom vertex-shader boilerplate.

### 6. Internationalization (`i18n`) & Shaping Seam
- **Locale bundles:** Keyed TOML files (`locales/en.toml`, `locales/es.toml`, `locales/ja.toml`) with BCP-47 fallback chains (`fr-CA` → `fr` → `en`), typed variable interpolation, and CLDR plural categories (`zero`, `one`, `two`, `few`, `many`, `other`).
- **Built-in pseudo-localization (`locale = "pseudo"`):** Expands text ~30% with accented characters and brackets while keeping `{bind:...}` / `{icon:...}` intact, catching hardcoded strings and clipped boxes automatically in dev and tests.
- **Validation in `sausage check`:** Verifies all locales against the base locale for missing/extra keys, placeholder mismatches, invalid bindings/icons, and malformed markup.
- **Shaping seam (`platform.TextShaper`):**
  - *Phase 1 (Ring 1, pure Blood):* UTF-8 decoding, kerning pairs, fallback font chains (main font → CJK fallback → icon atlas), and Latin + CJK line-breaking.
  - *Phase 2 (optional Ring 2):* Static-linked HarfBuzz + BiDi shaper behind the same `TextShaper` contract for Arabic/Hebrew RTL and complex Indic/Thai scripts—without changing markup, typewriter, motion effects, prompts, or `text_fx.part.saus.wgsl`.

### 7. Observability
- `ui.dump_tree()` records the i18n key, resolved plain text, resolved prompt tokens (e.g. `"Press [Pad:South] to present Evidence."`), and typewriter reveal count, allowing deterministic assertions on localized copy and device switching without OCR.

## Consequences
- **One coherent text pipeline:** Localization, live seat prompts, custom icons, Ace Attorney timelines, Mario & Luigi motion, and custom MSDF shaders all operate on the same `TextLayout` rather than competing subsystems.
- **Hot-reload native:** Locale TOML files, pure-Blood glyph motion effects, and `text_fx.part.saus.wgsl` fragment shaders all reload live during `sausage dev`.
- **Clean incremental path:** `packages/text` (parser, i18n, pluralization, pseudo-locale, typewriter, CPU motion, headless tests) can ship first against the existing bitmap/quad path, followed by MSDF atlas cooking + `text_fx.part.saus.wgsl` in `packages/render` and device-family reporting in `packages/sdl3`.

## Limits & Open Items
- **MSDF font & icon cooking:** Requires adding MSDF atlas generation to `sausage cook` (and a fallback strategy or dynamic glyph cache for large CJK character sets).
- **Glyph quad ABI:** `platform.UiQuad` will either extend with glyph/effect fields or pair with a dedicated `platform.GlyphQuad` batch in `Render.render_frame` so non-text UI quads stay compact.
- **Complex RTL/Indic shaping:** Deferred behind `platform.TextShaper` until a game requires it; Phase 1 covers Latin, Cyrillic, Greek, and CJK.
