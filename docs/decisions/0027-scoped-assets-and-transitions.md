# ADR 0027: Scoped Asset Unloading, Async Loading, and Transitions

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0002](0002-hot-state-and-checkpoint-spine.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0016](0016-audio-as-built.md), [ADR 0017](0017-asset-files.md), [ADR 0018](0018-unified-time-timelines-and-feel.md)

## Context

[ADR 0017](0017-asset-files.md) established content-addressed cooked assets (`packages/cook` + `packages/assets`), hot-swapping in `sausage dev`, and deterministic stand-ins, while explicitly deferring two capabilities:
1. **Unloading:** An asset loaded onto the GPU or audio mixer currently stays resident until the process exits.
2. **Background loading:** `platform.Assets.read` blocks the main thread on disk I/O and PNG/OGG decode.

Meanwhile, industry experience shows a sharp divide in how engines manage asset lifetimes: per-handle refcounting (Unity Addressables, stray `Arc`/resource refs) routinely leaks gigabytes of textures when one handle is forgotten, whereas **scope/arena ownership** (pin a scope, diff-retain shared assets, sweep the remainder on scope exit) makes memory lifecycles predictable and auditable.

## Decision

Extend **`packages/platform`**, **`packages/assets`**, **`packages/render`**, and **`packages/audio`** with **scoped ownership (diff-based retain-and-sweep)**, **3-stage poll-based async loading**, and a **first-class `REAL`-clocked `Transition` state machine**.

### 1. Platform Resource Release and Async Loader Contracts

- **Resource release (`packages/platform/src/services.blood`):**
  - Add `release_mesh(id: MeshId)`, `release_texture(id: TextureId)`, `release_surface(id: SurfaceId)`, `release_material(id: MaterialId)` to `platform.Render`.
  - Add `unload_sound(id: SoundId)` to `platform.Audio`.
  - In `packages/render/src/renderer.blood`, convert append-only resource vecs to generational/tombstoned slots (matching `gpu.Device`'s non-reused ID invariant) so released IDs free VRAM immediately and stale IDs are rejected rather than aliased.
  - In `packages/audio/src/mixer.blood`, expose `Raw.unload` reusing the existing voice-refcount retirement path from [ADR 0017](0017-asset-files.md) so PCM buffers free as soon as active voices finish.
- **Background I/O & CPU decode (`platform.AssetLoader`, Ring 1 service):**
  ```blood
  pub service AssetLoader {
      fn enqueue(req: LoadReq) -> LoadToken
      fn poll(mut out: [LoadReady]) -> u32
      fn cancel(token: LoadToken)
  }
  ```
  - **Ring 2 native backend:** Fixed 1–2 thread worker pool reading cooked files from `.sausage/assets` or the appended EXE pack (`pack.blood`), verifying `assets.Content` hashes, and decoding PNG → RGBA8 and OGG/WAV → PCM **off the main thread** (zero changes to `packages/cook` or `pack.blood`; future GPU-compressed formats slot behind the same contract).
  - **Ring 1 deterministic backend (`assets.SyncLoader`):** Completes requests synchronously on `poll()` (optionally throttled to `N` items/tick) so headless tests, Loop-Tape, and CI stay 100% deterministic.

### 2. Scoped Ownership (`AssetScope` + Diff-Based Retain-and-Sweep)

Assets belong to explicit lifetime scopes rather than manual per-handle refcounts:

```blood
@derive(Copy, Eq, Hash, std.Json)
pub enum ScopeKind { Boot, Persistent, Menu, Scene, Transient }

@derive(Copy, Eq, Hash, std.Json)
pub struct ScopeId { pub kind: ScopeKind, pub tag: u64 }
```

- `assets.AssetStore` tracks every resident asset by canonical `(plain_name, load_flags)` → opaque host handle (`TextureId`/`MeshId`/`SurfaceId`/`SoundId`), decoded byte size, and owning `ScopeId` membership.
- **Diff-based scope switch (`switch_scope(old, new_manifest)`):**
  1. `to_load = new_manifest - currently_resident` → enqueued into a `LoadBatch`.
  2. `to_keep = old ∩ new_manifest` → membership transferred with **zero unload and zero reload**.
  3. On `commit_scope`, `to_evict = old - union(all_active_scopes)` → released in one deterministic sweep via `platform.Render.release_*` and `platform.Audio.unload_sound`.
- **Dual-parity `ScopeManifest`:** Constructed in Blood code (`ScopeManifest.new(scope).texture("arena/grass.png", srgb: true).sound("sfx/whistle.ogg")`) or loaded from hot-reloadable `.scope.toml` / `.scene.toml` files (Postel-validated with `core.Diagnostic`).
- **Handle ergonomics:** `AssetStore` returns standard opaque `platform.*Id` handles (matching [ADR 0002](0002-hot-state-and-checkpoint-spine.md) and [ADR 0017](0017-asset-files.md)), avoiding double-indirection on hot render loops while generational IDs guard against stale use.

### 3. Three-Stage Async Loading and Frame-Budgeted Upload

1. **Worker I/O + Decode (Ring 2):** Reads cooked bytes and decodes PNG/OGG off-thread.
2. **Frame-Budgeted Upload Pump (Ring 1 main thread):** `store.pump(budget_ms: f32, max_uploads: u32)` drains ready worker payloads within a per-frame budget (e.g., `2.0 ms` / `4 MB`) and uploads via existing `platform.Render.load_rgba` / `load_mesh` / `add_surface` / `platform.Audio.load_samples`.
3. **`LoadBatch` Polling:** Exposes `state: Loading | Ready | ReadyWithStandIns | Failed | Cancelled`, **byte-weighted** `progress() -> f32` (preventing "stuck at 99%" on large textures), and `diagnostics: Vec<core.Diagnostic>`. Missing/corrupt assets substitute [ADR 0017](0017-asset-files.md) stand-ins and emit `core.Diagnostic` (`did_you_mean`, `fix`).
- **Preloading:** `store.preload(next_scope, manifest)` streams the next scene's assets in the background during gameplay or lobbies so the eventual transition is instant.
- **Zero-alloc steady state:** Steady-state handle lookups by pre-interned `AssetKey` and idle `store.pump` calls are `@budget(max_heap_allocs: 0)`.

### 4. First-Class Scene / Scope Transitions (`assets.Transition`)

A pure, `HotState`-compatible Ring 1 state machine (kept in `packages/assets` as a decoupled submodule until `packages/scene` exists) driven by **`time.ClockTree`'s `Clock.REAL`** ([ADR 0018](0018-unified-time-timelines-and-feel.md)) so pausing `Clock.WORLD` or hitstop never freezes a transition:

```text
Idle ─(begin)─▶ FadeOut ─(t >= out_dur)─▶ Holding/Loading ─(batch.ready && t >= min_hold)─▶ FadeIn ─▶ Idle
                                                 │
                                    (1) commit_scope (diff sweep)
                                    (2) emit swap_now = true
```

- `Transition.step(real_dt, mut store) -> TransitionStep { phase, alpha, progress, swap_now, finished }` uses pure value returns (no hidden callbacks).
- `min_hold` prevents jarring 1-frame loading flashes when assets are preloaded.
- Built-in pluggable visuals (`Fade(Color)`, `Wipe(dir, softness)`, `Iris(center, color)`, `Crossfade(captured_target)` via `platform.Render.render_to`) plus full custom UI/shader control from `TransitionStep`.

### 5. Hot-Reload (`sausage dev`) and Observability

- On `commit_scope` eviction, `packages/runner`'s `Kept` table drops released `(Asset → id)` entries so hot-reload never targets dead IDs and freed VRAM drops live in `sausage dev`.
- `AssetStore.view()` (`@derive(std.Json)`) reports active scopes, resident GPU/audio bytes vs. budgets, in-flight `LoadBatch` progress/timings, and **orphan/leak checks** (verifying live `gpu.Device` / `audio.Mixer` counts return to baseline after a scope round-trip) into `.sausage/dev/state.json`.

## Consequences

- Games can swap levels/modes cleanly with zero VRAM/audio leaks and zero manual per-handle refcounting.
- Main-thread loading hitches disappear because I/O and PNG/OGG decoding move off-thread and uploads are frame-budgeted.
- Transitions, loading bars, and scope sweeps stay 100% deterministic and testable in headless mode via `assets.SyncLoader`.

## As built: release in `packages/render`

- An id is a place in a list. Releasing empties the place for good, so an old id names nothing and never something newer. Textures and targets use the ids of `gpu.Device`, which never repeat.
- Release frees the GPU's memory at once; SDL keeps what a frame on its way still needs. `release_texture` also takes a target.
- Releasing 0 does nothing. Releasing what is not there is told by `last_error` (`mesh.unknown` and so on), as is replacing or reloading it.
- What still refers to something released is left out of the frame and counted: a mesh whose material, surface or texture is gone is in `skipped_meshes`. Releasing a material leaves its surface and textures.
- `Stats.loaded_*` counts what is live, for meshes, textures, targets, surfaces, materials and text effects. After a scope round trip they are what they were before. Text effects have no release, as `platform.Render` offers none.
