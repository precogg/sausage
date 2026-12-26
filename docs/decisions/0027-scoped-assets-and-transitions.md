# ADR 0027: Scoped Asset Unloading, Async Loading, and Transitions

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0002](0002-hot-state-and-checkpoint-spine.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0016](0016-audio-as-built.md), [ADR 0017](0017-asset-files.md), [ADR 0018](0018-unified-time-timelines-and-feel.md)
- **Amended by:** [ADR 0100](0100-jobs-and-effort-budgeting.md) (replaces `AssetStore.pump(budget_ms, max_uploads)` with `PumpLimit`-bounded `pump` + explicit `finish_loading()`, and adds byte caps to `AssetLoader.poll`)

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
2. **Frame-Budgeted Upload Pump (Ring 1 main thread):** ~~`store.pump(budget_ms: f32, max_uploads: u32)` drains ready worker payloads within a per-frame budget (e.g., `2.0 ms` / `4 MB`)~~ *(amended by [ADR 0100](0100-jobs-and-effort-budgeting.md): replaced by `store.pump(limit: PumpLimit) -> PumpReport` and explicit blocking `store.finish_loading() -> PumpReport`)* and uploads via existing `platform.Render.load_rgba` / `load_mesh` / `add_surface` / `platform.Audio.load_samples`.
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

## As built: what the main thread still does while a scope loads

- **The worker decodes every sRGB picture,** with mipmaps or without. The GPU makes the mipmaps, as it does for `load_png`, and `examples/render_proof` compares the two pictures byte for byte.
- **`pump` takes from the loader only when nothing waits for its upload,** once in each call, and the time that takes counts in its budget. With a limit, one `poll` of `sdl3.AssetLoader` stops after 4 MB, so a frame copies one large picture and not eight.
- **An upload is not divided.** A picture of 4096x2048 is 32 MB, and one `pump` copies it twice, once out of the loader and once into the GPU's transfer buffer. That takes longer than a frame's budget.
- **Memory:** the loader starts on no further file while 256 MB wait to be taken. Two threads can be at work then, so up to two more files come on top. Of 20 pictures of 4096x2048, 302 MB waited, and not all 671 MB. While it decodes, each thread also holds the file and a second copy of the pixels.

`render_proof --scope-bench`, the longest `pump(2.0f32, 8u32)` in ms, three runs of each on an RTX 3070. The lock of the GPU was held, but other work kept the machine busy (load 38 to 46), so the lowest number is the best one.

| A scope with | before | after |
|---|---|---|
| one 4096x2048, mipmaps | 183, 122, 108 | 35, 23, 20 |
| one 4096x2048, no mipmaps | 56, 44, 30 | 28, 19, 16 |
| 20 of 4096x2048, mipmaps | 285, 201, 128 | 80, 35, 37 |
| the same, all read or decoded before the first `pump` | 588, 175, 152 | 391, 73, 50 |
| one 4096x2048, not sRGB | 188, 137, 98 | 114, 118, 105 |

What is still decoded or read on the main thread, on the same busy machine:

| | ms |
|---|---|
| A picture that is not sRGB: 2048x2048, 1024x1024, 256x16 | 51, 12, 0.6 |
| A mesh of 15 MB, 1.5 MB, 0.16 MB | 11, 2.3, 1.5 |
| A surface shader, without its pipelines | 0.07 |

Pictures that are not sRGB need a `load_rgba` that takes them. In `sausage dev` all is decoded on the main thread, for the reason in [ADR 0051](0051-pipeline-preparation.md).

## As built: sounds are decoded by the loader, with the mixer's decoder

The longest `pump(2.0f32, 8u32)` in ms while a scope loads one sound (stereo, 44100 Hz, pink noise), three runs of `render_proof --sound-bench` on a busy machine (load 27 to 28):

| | decoded by `load_sound` | decoded by the loader |
|---|---|---|
| 4 minutes, OGG, 2.3 MB | 178, 163, 179 | 0.5, 0.5, 0.7 |
| 1 minute, OGG, 0.6 MB | 52, 41, 44 | 0.3, 0.2, 0.2 |
| 1 minute, WAV, 10.6 MB | 10.5, 8.0, 8.8 | 2.4, 2.2, 3.4 |

What is left is copying the file out of the loader and hashing it, which is why the WAV costs most.

**How.** `packages/sdl3` has the threads and `packages/audio` the decoder, and neither depends on the other. So the program that has both hands the one to the other: `loader.decode_sounds_with(audio.sound_decoder())`. What it hands over is the address of a table with two C functions, `prepare` and `drop`, and the table's size, which the loader checks.

- `prepare` runs on the loader's thread, with the same code as `load_sound`, and leaves the samples in `packages/audio` under the file's hash and length. `poll` gives the file as before, and `load_sound` with these bytes takes the samples by their pointer, with no copy. For a damaged file it gives the diagnostic that `prepare` left.
- Samples that no mixer took are freed at the next `poll`, or when the loader closes. `AssetStore` polls again only when all it took is uploaded, so it does not come too late. Whoever does come too late gets the same sound, decoded by `load_sound`.
- `MixerStats.decoded` counts the files that `load_sound` decoded itself. In a game whose sounds come from scopes it stays at 0, except for stand-ins and for what the game loads by hand.
- A program without that line works as before, with the old stops. The template and the games in this repository have the line. A game that was made earlier must add it to its `app/src/main.blood`.

**Why not `LoadReady.samples`,** which the contract has for this? The mixer keeps OGG, and WAV of up to 16 bits, as 16-bit numbers, and `samples` are `f32`. Four minutes would be 85 MB in the mixer instead of 42. And the main thread would copy 85 MB (40 to 73 ms), and hash and check 21 million numbers in `load_samples` (92 ms): the stop would only move. `samples` stays in the contract for loaders that have no mixer near them.

**Other ways that we did not take:**

- *A dependency of `sdl3` on `audio`, or a package for the decoder under both.* Every program with a window would link a decoder, and the two Ring 2 packages would no longer be apart.
- *A second copy of the decoder in `sdl3`, or `SDL_LoadWAV`.* Two decoders drift apart, and `SDL_LoadWAV` gives other samples and other errors.
- *A name from `audio` that `sdl3` links to.* It is the same dependency, but hidden.
- *A thread in the mixer.* `load_sound` would have to answer before it knows the sound, which changes the contract.

**Memory.** A sound of 4 minutes holds 45 MB while it waits: the file and 42 MB of samples. Both count in `ready_bytes`, so the bound of 256 MB holds for them too, with two more files on top as for pictures. Of 12 such sounds, 357 MB waited (8 sounds), and not all 535 MB. They count for `POLL_BYTES` as well, so a `poll` with a limit gives out one long sound and no more. When it was the last, and nobody loaded it (the scope was cancelled just then), its samples stay until the next `poll`.

## As built: long music stays in its file

A scope's manifest has a list `streams`, or in code `ScopeManifest.stream(name)`. The loader reads and checks such a file and does not decode it, and `store.open_stream(AssetKey.stream(name)?, desc, playback)` plays from it ([ADR 0050](0050-audio-bus-graph-dsp-and-streaming.md)). Four minutes take 2.3 MB in the scope, and not 42.

`render_proof --sound-bench`, in ms, three runs on a busy machine (load 35):

| | longest `pump` | `open_stream` | with the check at opening |
|---|---|---|---|
| 4 minutes, 2.3 MB | 0.4, 0.3, 0.2 | 0.8, 0.7, 0.8 | 6.0, 6.1, 6.2 |
| 1 minute, 0.6 MB | 0.1, 0.1, 0.1 | 0.5, 0.4, 0.4 | 1.7, 2.1, 1.8 |

- **The scope owns its file, and the mixer owns a copy of what plays.** So a scope can end in the middle of its music, and the music goes on; a transition needs no rule for it. The store ends no stream: a stream that repeats plays until the game closes it. Two scopes that both name the file share it, as with other assets. The price is that a file is there twice while it plays from its scope.
- **The check is done by the loader.** Opening a stream looked at the checksum of every page and made a key of every byte, which took 6 ms. The loader does both, with `check_stream`, a third function in the table of `audio.sound_decoder()`. `packages/audio` remembers the last 64 files that passed, by hash and length alone, so nothing has to be given back. A file that is not among them is checked when it is opened, as before.
- **A name that is no `.ogg`** is refused where the manifest is read, so also by `sausage cook`: `scope.no_stream`. A damaged file, or a WAV that is called `.ogg`, gives a diagnostic when the scope loads, and two beeps with a pause in the place of the music. `sausage dev` has no checking loader. There the cooker refuses damaged files when they are saved.
- **The same file in `sounds` and in `streams`** is allowed, with the warning `scope.sound_and_stream`. A game may want a part of its music as a sound. But mostly it is a mistake that costs the 40 MB which the stream would save.
- **Packs and `leave_out`** see the names, since the cooker notes them as it does the other lists ([ADR 0089](0089-content-packs-vfs-and-streaming.md)).
- **An edit in `sausage dev`** runs `on_reload`, as nothing with an id was made of the file. A new store then loads the new one. What plays keeps the old file until the game opens it again. If the file is also a sound, the sound changes in place, and `on_reload` does not run.
- **The view** counts the files in `audio_bytes`, and alone in `stream_bytes`. The mixer's copies are in `MixerStats.stream_bytes`.
- **No new API number.** `sausage dev` sends only a file's name across, and gives it undecoded.

`sausage check` warns with `check.sounds_on_main` when a game's program opens a loader and a mixer, and never calls `decode_sounds_with`.
