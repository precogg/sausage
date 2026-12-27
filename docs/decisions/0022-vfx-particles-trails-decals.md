# ADR 0022: VFX — Particles, Trails, Decals, and Budgeting

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0003](0003-two-tier-gpu-and-renderer.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0014](0014-game-options.md), [ADR 0017](0017-asset-files.md), [ADR 0018](0018-unified-time-timelines-and-feel.md)

## Context

Sausage's renderer (`packages/render`) draws lit boxes, skinned/static meshes, debug lines, and 2D UI quads. Games need visual effects—dust puffs, hit sparks, confetti, slash/dash ribbons, skid marks, scorch craters—that:

1. **Feel native to stylized 3D games:** Both camera-facing billboard/flipbook sprites *and* chunky 3D mesh particles (sparks, dust spheres, debris).
2. **Respect unified time ([ADR 0018](0018-unified-time-timelines-and-feel.md)):** Hitstop must freeze impact sparks and trails cleanly; slow-mo must stretch particle motion and trail decay; rewind/DVR ([ADR 0020](0020-live-timeline-and-rolling-dvr.md)) must reset cleanly.
3. **Never blow out frame budgets:** Unbounded particles and overlapping decals are the fastest way to tank fill rate and stutter frame times. Budgeting, priority eviction, and options-driven quality scaling must be built in from day one.
4. **Stay deterministic and observable:** Headless CI, Mesa software Vulkan, and AI agents inspecting `.sausage/dev/state.json` must see the exact same particle/trail/decal counts, positions, and budget drops as a live window.

## Decision

Introduce a Ring 1 **`packages/vfx`** package (`zero allow_ffi`, depends on `core`, `world`, `time`, `platform`) for CPU-simulated, fixed-pool VFX state, paired with three batched, GPU-instanced draw streams on `platform.Render` / `packages/render`.

### 1. Architecture: CPU-Simulated, GPU-Instanced

All v1 particle, trail, and decal simulation runs on the CPU in flat, fixed-capacity SOA/struct pools inside `packages/vfx`, stepped by `time.SimTime` (via `ClockId`), and emitted as flat `@repr(C)` instance slices to `platform.Render`:

- **Why CPU-sim + GPU-instanced for v1:**
  - Handles thousands of active particles/trails/decals in sub-millisecond native Blood with zero heap allocations (`@budget(max_heap_allocs: 0)`).
  - 100% deterministic across GPUs, drivers, and headless software Vulkan.
  - Zero GPU→CPU readback stalls and zero first-frame compute shader compilation hitches.
  - Full inspection of live emitter/particle/trail/decal telemetry in `state.json` and unit tests.
  - Leaves room for a future GPU-compute ambient tier if a game ever needs 50k+ weather/foliage particles.
- **Cosmetic invariant:** VFX state lives outside authoritative physics/gameplay rollback logic. Gameplay never queries particle positions.

### 2. Particles (`vfx.EmitterDef` / `*.vfx.toml`)

Dual-parity authoring (typed Blood struct ↔ hot-reloadable `.vfx.toml` asset via [ADR 0017](0017-asset-files.md)):

```toml
# assets/vfx/hit_sparks.vfx.toml
kind = "particles"
priority = "gameplay"      # critical | gameplay | ambient
clock = "world"            # world | real | owner's local clock
space = "world"            # world | local
render = "billboard"       # billboard | stretched_billboard | mesh
blend = "additive"         # alpha | premultiplied | additive
texture = "vfx/spark_atlas.png"
flipbook = [4, 2]          # cols, rows (optional)
mesh = ""                  # used when render = "mesh" (reuses DrawMesh)

burst = [12, 18]           # one-shot burst count range (or rate = 30.0 for continuous)
lifetime = ["120ms", "280ms"]
shape = { kind = "cone", angle_deg = 35.0, radius = 0.15 }
speed = [6.0, 14.0]
gravity = -18.0
drag = 3.5
size = { start = 0.22, end = 0.0, ease = "ease_out" }
color = [
  { t = 0.0, rgba = [1.0, 0.95, 0.6, 1.0] },
  { t = 0.4, rgba = [1.0, 0.45, 0.1, 1.0] },
  { t = 1.0, rgba = [0.2, 0.05, 0.0, 0.0] },
]
```

- **Render modes:**
  - `Billboard` & `StretchedBillboard` (velocity-aligned streaks, great for sparks/rain/impacts) emitted as batched `platform.DrawParticle` instances into a dedicated instanced quad pipeline in `packages/render` (with soft-depth fade against the scene depth buffer so dust/smoke never clips harshly into floors or walls).
  - `Mesh` (chunky stylized 3D dust clouds, debris, stars, confetti) emitted directly into the existing instanced `platform.DrawMesh` stream—zero new mesh pipelines needed, full lighting/shadows/outlines out of the box!
- **Flipbook animation:** Optional `[cols, rows]` UV grid animated over normalized particle age (or fixed random frame per particle).
- **Deterministic PRNG:** Seeded per spawn so visual replays match frame-for-frame.

### 3. Trails / Ribbons (`vfx.TrailDef`)

Continuous ribbons for melee swings, dashes, projectiles, and skids:

- **Fixed ring buffer per active trail:** Each trail holds up to `max_points` (e.g., 32–64) world-space samples `(pos, up_or_vel, age, width_mul)`.
- **Distance & time sampling:** Appends a new sample only when moved past `min_distance` (prevents zero-length degeneracy and wastes no points while stationary) and expires points older than `lifetime`.
- **Clean detach-and-fade:** Calling `vfx.detach_trail(handle)` (or ending a `time.Timeline` window) stops adding points while keeping the ribbon alive until its remaining points age out—no jarring pop-out when a projectile or slash ends.
- **Rendering:** CPU builds a compact triangle-strip vertex slice (`platform.DrawRibbonVert`) from live trails—either camera-facing or locked to an explicit `up` vector (e.g., sword blade normal or ground skid)—with width `Curve`, color gradient, and UV scrolling over trail length.

### 4. Decals (`vfx.DecalDef`) — Depth-Buffer Projected Boxes

Scorch marks, impact cracks, skid marks, footprints, and ground indicators:

- **Depth-buffer projected boxes in `packages/render`:**
  - After the opaque scene pass writes the HDR color + `Depth32` depth buffer (and before transparent particles/ribbons), a dedicated **decal pass** draws instanced unit cubes (`platform.DrawDecal`: transform, half-extents, atlas UV rect, tint/alpha, normal-angle fade threshold, blend mode).
  - The decal fragment shader samples the scene depth buffer, reconstructs world/decal-local position, discards fragments outside `[-0.5, 0.5]^3`, projects `(x, z)` into atlas UVs, and fades smoothly at grazing angles (using `ddx`/`ddy` surface normal) and box edges.
  - **Why depth-buffer projected boxes:** Decals wrap cleanly onto slopes, stairs, curbs, and rounded props with zero geometry clipping or Z-fighting, and stay 100% compatible with Sausage's forward HDR renderer.
- **Lifecycle & eviction:** Fixed-capacity `DecalPool` with `fade_in`, `hold`, and `fade_out` `Duration`s. When full, evicts the lowest-priority oldest (or farthest from active camera) decal by accelerating its fade-out rather than snapping it away.

### 5. Budgeting, Priority Tiers, and Options Integration

Every VFX resource has explicit, configurable ceilings in `vfx.Budget`:

| Pool | Default Cap | Eviction Policy When Full |
|---|---|---|
| Particles (Billboard + Mesh) | `2_048` | Drop new `Ambient`; `Gameplay`/`Critical` steals oldest `Ambient`, then oldest lower-priority |
| Active Emitters | `128` | Priority steal |
| Active Trails | `64` (max `64` pts each) | Priority steal / drop `Ambient` |
| Active Decals | `256` | Accelerate fade-out on lowest-priority oldest/farthest |

- **Priority tiers:** `Critical` (gameplay-readable telegraphs/impacts), `Gameplay` (hits, dashes, footprints), `Ambient` (dust motes, leaves, weather).
- **Distance LOD:** Beyond `lod_far`, emission rates scale down smoothly and `Ambient` emitters cull completely.
- **Options hooks ([ADR 0014](0014-game-options.md)):**
  - `vfx_density` (`Low` / `Medium` / `High` or `0.25..1.0` scalar) scales non-`Critical` burst/rate counts and decal lifetimes automatically.
  - `reduce_flashes` clamps additive peak luminance and disables strobe/full-screen flash entries in `EffectDef` ([ADR 0023](0023-haptics-and-effect-bundles.md)).

### 6. Renderer Seam (`platform.Render`)

Extend `platform.Render` with batched, optional slices (empty slices cost zero GPU work):
- `particles: [DrawParticle]` (billboards & stretched billboards; 3D mesh particles append to existing `meshes: [DrawMesh]`)
- `ribbons: [DrawRibbonVert]` + `ribbon_spans: [DrawRibbonSpan]`
- `decals: [DrawDecal]`

Render order inside `packages/render`:
1. Shadow map pass (boxes, meshes—including 3D mesh particles if shadow-casting is enabled)
2. Opaque HDR pass (sky, boxes, meshes, outlines) → writes HDR color + `Depth32`
3. **Decal pass** (reads resolved `Depth32`, blends into HDR color, depth-write off)
4. **Transparent VFX pass** (ribbons + billboard particles, depth-test on, depth-write off, soft depth fade; see-through meshes are sorted in among them, see [ADR 0041](0041-material-samplers-uniforms-and-transparent-surfaces.md))
5. Debug lines → Tone-map/present → 2D UI quads

### 7. Observability & Dev Overlays

- `vfx.World.view()` returns a `@derive(std.Json)` struct (`active_particles`, `peak_particles`, `active_trails`, `active_decals`, `budget_drops_by_priority`, `steals_by_priority`) written into `.sausage/dev/state.json`.
- Debug overlay hook (`vfx.debug_lines(mut out)`): draws emitter origins/cones, decal projection boxes (color-coded by remaining lifetime), and trail spine vertices—gated behind dev overlays, never linked into `app/`.
- Postel's Law: scalar shorthands (`lifetime = "200ms"` → `["200ms", "200ms"]`, `burst = 10` → `[10, 10]`) normalize canonically; invalid ranges, `NaN`, or unknown blend/render modes emit structured `core.Diagnostic`.

## Consequences

- Stylized 3D games get billboards, flipbooks, 3D mesh particles, smooth detaching ribbons, and slope-wrapping decals with hard memory and frame budgets.
- `packages/render` needs one depth-resolve copy (when MSAA > 1) so the decal and soft-particle passes can sample scene depth cleanly.
- Extreme particle counts (50k+ ambient GPU particles) are intentionally deferred to a future compute tier; CPU-sim + GPU-instanced covers 99% of gameplay VFX with superior determinism and debuggability.

## As built: `packages/vfx`

Where the text above left a choice:

- `vfx.World` keeps the definitions. A game loads the assets a definition names and hands over their ids as a `Look`; `spawn`, `start_trail` and `place_decal` then take only ids and places.
- A particle is never moved. It keeps where it began, its push and its age, and its place follows from those, so its path is the same at any tick rate and in slow motion.
- `Critical` effects are left alone by distance as well as by `vfx_density`. `Gameplay` gives off `lod_far / distance` of its count beyond `lod_far`.
- When the 256 decals are all there, a new one comes at once and the one it replaces fades out in 150 ms beside it. Up to an eighth more (at least 4) may be fading like that; past that, the faintest goes.
- `steals_by_priority` counts by the priority of what was lost, `budget_drops_by_priority` by that of what found no room.
- A trail's width and color follow the age of its points, not their place in its length, so that nothing jumps when it is detached.
- `reduce_flashes` holds additive light (Rec. 709 weights, times alpha) to 0.35.
- `vfx.World` is not `core.HotState`: after a reload or a rewind the effects begin anew. It lives in the game's show ([ADR 0043](0043-show-and-data-assets.md)): new code makes that anew, and `on_rewind` is where to call `World.clear`.
- `.vfx.toml` files are read by `vfx.Def.parse`. They are assets since [ADR 0043](0043-show-and-data-assets.md).

## As built: the passes in `packages/render`

`set_frame_extras` keeps a copy for the next `render_frame` or `render_to`, which draws and then forgets it, also when it fails. `pass_vfx.blood` has the passes; `Stats` counts what was drawn and what was left out (`skipped_vfx`: an unknown texture, a value that is no number, no size, a ribbon past its vertices or for a viewport the frame does not have).

- **Scene depth is drawn again, not resolved.** SDL_GPU can neither resolve nor sample multisampled depth. When there is a decal or a soft particle, a `depth` pass draws the boxes and meshes once more with one sample per pixel. Without either there is no such pass.
- **Order in a pane:** `shadow`, `scene`, `depth`, `decals`, `vfx` (ribbons, particles, debug lines). Lines stay in `scene` when no effect follows it. The last of them for the last pane resolves the image.
- **One blend state for all three modes.** The shader's result is premultiplied, with alpha 0 for light that is added, so `platform.Gpu` needed no new blend mode and a draw call may mix them.
- **Particles are sorted here**, for each pane: those of one texture together from far to near, and the textures by their farthest particle. That is a draw call per texture. Particles of two textures that mingle can cover each other wrongly.
- Ribbon strips become triangles through an index buffer. Their textures repeat, for `uv_scroll`. A span fades near surfaces when its `flags` have `PARTICLE_SOFT_DEPTH`.
- A span's `panes` names the viewports that draw it, 0 for all. In a split screen `World.emit_panes(eyes, ..)` gives a trail that faces the camera a strip for each pane's eye, and a locked one a single strip for all ([ADR 0070](0070-ribbons-for-each-pane.md)).
- A stretched particle is as long as its way in 50 ms, between 1 and 12 times its width. Soft ones fade over 35 cm.
- A decal is unlit, and its picture lies on the box's xz plane with the top toward -z. It paints everything in its box, moving figures too.
