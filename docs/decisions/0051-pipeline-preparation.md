# ADR 0051: Pipelines Are Made Before They Are Drawn With

- **Date:** 2026-12-24
- **Status:** Accepted
- **Amended by:** [ADR 0114](0114-web-stack.md) (resumable non-blocking pipeline validation on `wasm32` where `wait: true` cannot block)
- **Builds on:** [ADR 0027](0027-scoped-assets-and-transitions.md), [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md), [ADR 0035](0035-wgsl-shaders.md), [ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md), [ADR 0041](0041-material-samplers-uniforms-and-transparent-surfaces.md), [ADR 0049](0049-custom-vertex-shaders.md)

## Context

A shader is compiled twice. `sausage cook` turns WGSL into SPIR-V, so no game carries a shader compiler ([ADR 0035](0035-wgsl-shaders.md)). The driver then turns SPIR-V into code for its GPU when a pipeline is made. That happens on the player's machine, and how long it takes depends on the shader, the driver and what the driver has cached.

What happens today:

| Pipelines | Made | Blocks |
|---|---|---|
| The engine's own, but for the next row | when the renderer opens | startup, before the first picture |
| A surface's solid one | in `add_surface` | the caller |
| A surface's other variants: see-through, additive, double-sided, and depth, shadow, ink and batch with its own vertex shader | in `add_material` | the caller |
| UI and text: triangles, blends other than `Alpha`, and masks | in the first frame that draws them | **that frame** |
| The two that take light from a panorama sky | in the first frame with one | **that frame** |
| All of the scene, for another number of samples | in `set_quality` | the caller, for all of them together |

So 3D materials never make a pipeline while a frame is drawn, but UI, text and a panorama sky can. There are four more gaps:

1. **Loading does not know about variants.** `AssetStore.pump` ([ADR 0027](0027-scoped-assets-and-transitions.md)) makes a surface and its solid pipeline. The rest come with `add_material`, after the batch says it is ready, outside its budget and its progress.
2. **Not all shaders can be in a scope.** The store takes one fragment shader. It has no vertex and fragment pairs, and no UI or text effects.
3. **Nothing measures it.** A slow pipeline looks like any other slow frame.
4. **There is no cache of our own.** SDL (3.4.22, and `f169bac94` that is pinned since) passes no `VkPipelineCache` to `vkCreateGraphicsPipelines` (its source says `TODO: enable pipeline caching`) and its API offers none. A second launch is only as fast as the driver's own cache makes it.

This ADR decides what is right at any speed, and sets the numbers that would justify the costly parts. The first measurements are under *As built: phase 1*, and what they led to is under *As built: phase 6*.

## Decision

**Once a scope is ready, drawing what it declared makes no pipeline.** Making one late still works, so the picture is never wrong, but it is counted and reported.

### 1. Measure every pipeline

`gpu.Device.pipeline` is the one place where `packages/render` makes pipelines, so it is timed there.

- `render.Stats` gains `pipelines_alive`, `pipelines_made`, `pipeline_ms` and `pipelines_late`. A pipeline is late when it is made between the start and the end of `render_frame` or `render_to`.
- A ring keeps the last 128, which is more than opening the renderer takes: what each was for, how long it took, and whether it was late. `Session.describe` shows it.
- The runner puts the counters on the `render` channel of [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md), so a hitch in the timeline or a tape can be put down to a pipeline.
- In `sausage dev`, a late pipeline gives one `render.pipeline_late` warning for each use. Its `fix` is the line to add to the manifest, once phase 3 lets a manifest say it.

### 2. One call that makes at most one pipeline

```blood
pub service Render {
    // ...
    /// Makes one pipeline that `use` still lacks. Call it until it says `.Done`.
    fn prepare_pipeline(use: PipelineUse) -> PrepareStep
}

pub enum PrepareStep { More, Pending, Done, Refused }
```

- **`More`:** one was made and another is missing. Call again, now or in a later frame.
- **`Pending`:** what is left is being made on another thread. Calling again in this frame gains nothing, so go on with other uses and ask again in the next one. Nothing gave this answer until phase 6 brought a worker, but it was there from the start, so that callers and the ABI did not change then.
- **`Done`:** all of them are there.
- **`Refused`:** one cannot be made, and the renderer has the reason. Calling again tries it again.

`PipelineUse` is a flat `@repr(C)` value that says one of:

- **Surface:** a `SurfaceId` and `MAT_` flags. It covers everything that `add_material` would make for those flags.
- **UI effect or text effect:** its id, 0 for the built-in one, with the shape, the blend, whether the draw list has masks, and whether it goes to the screen or to a target. One mask anywhere in a list gives all of the list a stencil, and so other pipelines, also for what is outside of the mask.
- **Mask:** a shape, and the screen or a target.
- **Panorama sky:** nothing more.

One pipeline is the smallest piece of work there is, since the driver cannot be interrupted. One use can take several, so the call returns after each and the caller decides whether there is time for another. The renderer keeps no queue.

`add_material` and `pipeline_for` stay as they are. They find the pipeline there, or make it.

### 3. Manifests say how shaders are used

```toml
scope = "scene:harbor"
surfaces = [
    "harbor/stone.saus.wgsl",
    { name = "harbor/water.saus.wgsl", uses = ["transparent", "transparent double_sided"] },
    { name = "harbor/flag.saus.wgsl", vertex = "harbor/wave.saus.wgsl" },
]
ui_effects = [{ name = "ui/glow.saus.wgsl", uses = ["quads additive", "triangles"] }]
text_effects = ["ui/title.saus.wgsl"]
sky = "panorama"
ui = ["mask quads", "quads multiply masks"]   # of the built-in look; `masks` is for a list that has one
```

In code: `.surface("harbor/water.saus.wgsl", [platform.MAT_TRANSPARENT])`, which makes the same `ScopeManifest`.

- **Without `uses`, a surface is solid** and an effect has the plain pipelines it has today. Order and capitals do not matter in a use. An unknown word gives a `core.Diagnostic` with `did_you_mean`, and costs that use only.
- **`uses` is not part of `AssetKey`.** Two scopes that use one surface differently share it, and it gets the variants of both. They go when the surface does.
- **`vertex` is part of the key,** because another pair is another surface.
- **Uses, not materials.** A material also holds textures and numbers that a game may only know later. Only its flags choose pipelines, so only they are declared.

`AssetStore.pump` prepares uses after the shader has arrived, under the same `budget_ms` and `max_uploads`; each pipeline counts as one upload. A batch is ready only when its uses are. In `progress`, each use weighs a fixed number of bytes, to be set from the measurements, so the bar does not stand still at the end. A use that the driver refuses is in the batch's diagnostics, and the batch ends as `ReadyWithStandIns`.

With `budget_ms` at 0 the order and the number of steps do not depend on time, so tests and tapes stay deterministic. Pipeline times never reach game state.

### 4. A change of quality can be prepared too

`prepare_quality(q) -> PrepareStep` makes the scene's pipelines for another number of samples one at a time, while the old ones keep drawing. `set_quality(q)` then only swaps them. It makes whatever is still missing, including for surfaces added since, so calling it alone works as it does now. Preparing for another quality drops the unfinished set. A refusal leaves the old set in place.

### 5. What waits for numbers

Measure on the weakest machine we support, with the driver's cache off and then on, and in the shipped build.

| If this is measured | Then |
|---|---|
| Opening the renderer takes over 500 ms with a cold cache | Open with only what the UI, text and the final picture need, show a boot screen, and prepare the other engine pipelines behind it. A game that draws a scene at once still gets them all first. |
| One pipeline takes over 4 ms at p95 with a cold cache | Make them on a worker in `packages/sdl3`, behind the same `prepare_pipeline`, which then starts to return `Pending`. One per frame would not be enough to preload during play. |
| A second launch still spends over 500 ms on pipelines | Add a `VkPipelineCache` to SDL, upstream if they take it. It is saved in the cache folder of [ADR 0028](0028-save-data-and-storage-paths.md) and dropped when the GPU, the driver or the file's hash does not match. |

A worker is not a small step. SDL locks its own layout caches, but its documentation does not promise that pipelines can be made from any thread, and our slot tables in `packages/sdl3/csrc/gpu.c` have no locks.

## Phases

| Phase | Deliverable |
|---|---|
| 1 | Timing, `Stats`, the `render` channel and `render.pipeline_late`. Then the measurements, added to this ADR. |
| 2 | `prepare_pipeline` in `platform`, `render`, the probe, `guest` and `runner`, with a new `SAUSAGE_API_VERSION`. |
| 3 | `uses`, `vertex`, `ui_effects`, `text_effects` and `ui` in `ScopeManifest`, in code and TOML, and in `pump`. Text effects first need a `release_text_fx`, which `platform.Render` lacks. |
| 4 | `prepare_quality`, and the options menu using it. |
| 5 | Ragball's change of venue with `preload`, a `pump` in each frame and `assets.Transition`, and no late pipeline in its smoke run. |
| 6 | Whatever section 5 calls for. |

Phase 5 is also the first real use of ADR 0027's background loading. It needs `sdl3.AssetLoader` in the shipped program, and its counterpart in `packages/guest` and `packages/runner`; neither is there yet.

## As built: phase 1

- `packages/gpu/src/pipeline_log.blood` has the log. `Device.pipeline` takes a name for what is made, such as `ui effect 0, triangles, additive, to the screen`. Only making the pipeline is timed, not making its shaders.
- `Session.describe` lists the last 128, `Session.pipelines` has the totals, and `Session.take_late_pipelines` gives the warnings, which the runner passes on once for each name.
- The `render` channel has `pipelines_made`, `pipeline_ms` and `pipelines_late` for each tick. What is made before the first tick counts to that one, and a tick shown in several frames has those of all of them.
- The `fix` of `render.pipeline_late` says to draw one while the screen is covered, as there is no manifest line to give yet.
- `blood run --release examples/render_proof -- --pipelines` measures a machine: the time to open the renderer, and each pipeline of that and of the proof's two pictures.

On an RTX 3070 with driver 580.178.04, a Ryzen 9 7950X and Linux, five runs each:

| | Driver's cache off | On, from the second launch |
|---|---|---|
| Opening the renderer, 64 pipelines | 621-630 ms | 7.8-8.6 ms |
| One pipeline, median | 4.4-4.6 ms | 0.05 ms |
| One pipeline, p95 | 29 ms | 0.3 ms |
| The slowest: the built-in surface | 97 ms | 0.5 ms |
| The slowest that was late: a mask of quads | 15 ms | 0.1 ms |

The proof's page of UI makes 8 late pipelines, all for masks. With the cache off, three of them take 19 ms together; the other five take next to nothing. A few seconds of Ragball make 78 pipelines in 1.03 s with the cache off, none of them late.

So on this machine, for section 5:

- **A boot screen is called for:** opening takes over 500 ms with a cold cache.
- **A worker is called for:** p95 is seven times the limit, so one pipeline for each frame is not enough to preload during play. Shaders that include `lighting` are the slowest, and those are what a scene brings.
- **A cache of our own is not:** the driver's does the work on a second launch.

This is a fast machine. The weakest one we support, and drivers other than NVIDIA's, have not been measured. They are likely to make the first two more needed, and could change the third.

## As built: phase 2

- `packages/platform/src/pipelines.blood` has the types. A use is made by what it is for, and what differs from plain is added: `PipelineUse.ui(fx).shaped(.Triangles).blended(.Additive).with_masks().to_target()`, `PipelineUse.surface(id, flags)`, `.text(fx)`, `.mask(shape)` and `.panorama_sky()`.
- `packages/render/src/prepare.blood` makes them. `add_material` goes through the same code until nothing is missing, so the two cannot disagree on what a material needs.
- A UI effect asked to draw glyphs is refused as `pipeline.bad_shape`. Gone ids and unknown flags are refused as they are when drawing.
- `SAUSAGE_API_VERSION` is 17. A step that a game's library does not know is read as `Refused`, so a loop over `More` always ends.
- The `fix` of `render.pipeline_late` named `platform.Render.prepare_pipeline`, until phase 3.
- No game calls it. `AssetStore.pump` does since phase 3.

A caller must treat `Pending` as a reason to leave the loop, not to spin. `PrepareStep.settled` tells whether there is nothing to come back for.

## As built: phase 3

- **Manifests:** `packages/assets/src/scope_uses.blood` reads the words, and `PipelineUse.words` in `platform` writes them, for `to_toml` and for the warnings. Words that make no difference are dropped, so `transparent no_shadow` and `transparent` are one use. Two words that exclude each other, such as `quads triangles`, are refused as `scope.bad_use`.
- **Built-in glyphs** are `glyphs` in `ui`, and a panorama is `sky = "panorama"`.
- **Keys:** an `AssetKey` has a role, which is a surface, a UI effect or a text effect, and the file of its vertex shader. Look a pair up with `AssetKey.surface(name, vertex)`, and effects with `AssetStore.ui_effect` and `AssetStore.text_effect`.
- **A surface with a vertex shader** and no `uses` still gets the pipelines of a solid material, since `add_surface_pair` makes only the first. The pair loads as one asset. When one of its files cannot be used, that file is named and the other one is used.
- **`pump`** uploads first and then prepares. A call that says `Pending` costs nothing of `max_uploads`, and the use is asked for again in the next `pump`. A refused one is `assets.no_pipeline`.
- **Progress:** a use weighs as much as an asset of unknown size, 256 KB. No fixed number can be right: with the driver's cache on a pipeline takes a hundredth of the time. `LoadBatch` has `uses_done` and `uses`.
- **`release_text_fx`** is there, so `SAUSAGE_API_VERSION` is 18.
- **The `fix` of `render.pipeline_late`** is the line to add, for all that the engine makes late. A test puts those lines into a manifest and sees no late pipeline. For an effect of the game it cannot name the file, only the use.
- A pair names both files. A vertex shader with the engine's own look still needs `add_surface_pair` with an empty fragment shader.

## As built: phase 4

- `packages/render/src/quality.blood` makes the second set next to the first, in the order of opening the renderer. Only pipelines that draw into the scene depend on the number of samples: 13 of the engine's own, the coats of each surface, and the batch and ink passes of one with a vertex shader. `set_quality` now remakes only those too; shadows, depth, the UI and the final picture keep theirs.
- What a surface lacks is worked out anew in each call, so a material added halfway is not left out. Reloading or releasing a surface drops what was made for it.
- Qualities with the same number of samples share a set. A render scale or FXAA in place of no smoothing has nothing to prepare.
- A refusal of `prepare_quality` keeps what was made, so that it can be tried again. A refusal of `set_quality` drops it.
- `Stats.samples_next` is the number of samples being prepared, or 0.
- `platform.QualityChange` does both calls for a game: `follow(wanted)` once a frame says `Same`, `Preparing`, `Changed` or `Refused`, the last of these once. The first quality is set at once, as there is no picture to keep. Ragball uses it.
- `SAUSAGE_API_VERSION` is 19.

Until phase 6 one slow pipeline could still hold up a frame. The lit surfaces are the slowest, at up to 97 ms in the measurements above.

## As built: phase 5

- **The program that ships** opens a `sdl3.Loader` next to its `assets.Session` and provides `sdl3.AssetLoader`. So does the program that `sausage new` writes.
- **`sausage dev`** gives the game's library a `guest.AssetLoader`, in `on_reload` and in `tick`. The runner has no threads for it: it reads a file when the game polls, in the order of the requests, so a tape gets each file in the same tick on every disk. It hands the file out undecoded, whatever the request says, because the runner finds a file's textures and sounds by its bytes, and only so can an edit change them in place. What this costs is a hitch in development, where decoding stays on the main thread.
- `SAUSAGE_API_VERSION` is 20, for `load_ask`, `load_next`, `load_take` and `load_cancel`.
- **Ragball** asks for the next arena with `switch_scope` when a match is over, a few seconds before the curtain shuts, and pumps one file in each tick. It does not preload during play, since nothing is gained before the match has ended. `assets.Transition` begins with the curtain shut, as the curtain belongs to the match and is in its state. When the arena is there it swaps in the same tick, and nobody sees the second curtain. When it is not, that one stays shut.
- **State does not wait for a disk.** What was loaded is not in `GameState`, so in `sausage dev` the match goes on behind the curtain. The program that ships leaves out the match's ticks until the arena is there, so that nobody misses a kickoff.
- **The first arena, a reload and a jump in time** load at once with `assets.SyncLoader`, without a curtain. Otherwise each edit in `sausage dev` would be followed by one.
- `assets.Transition` had no way to be made outside its package. `Transition.new()` is that.
- **No late pipeline:** Ragball's `--smoke` lists them in `late` and fails if there is one, and `sausage x shots` fails too, which also draws the menus. A run of 16,000 ticks through a change of arena had none, and never waited for the disk. Ragball declares no uses, as nothing it draws needs one that the engine or `add_material` does not make ahead.

## As built: phase 6

- **The worker** is in `packages/sdl3/csrc/gpu.c`: one to four threads, half of the machine's cores. `create_pipeline` checks what it is given, queues a copy and returns a live id. `platform.Gpu.pipeline_state(id, wait)` says `Pending`, `Made` or `Refused`. Only the thread that owns the GPU touches the slot tables, so they still have no locks. A shader released while a queued pipeline needs it is kept until then.
- **SDL** (3.4.22, and `f169bac94` that is pinned since) allows it: its counts of shader references are atomic, its layout caches have locks, and the call to the driver is outside of them. Its documentation does not promise that. `SAUSAGE_PIPELINE_THREADS=0` turns the threads off.
- **Drawing with one that is not there waits**, so no picture is ever wrong. If no thread has begun it, the waiting thread makes it. A pipeline is now late when a frame had to wait for it, not when it was made during one.
- **`add_surface`, `add_ui_fx` and `add_text_fx`** start their first pipelines and return. A driver that refuses one is told by `add_material`, `prepare_pipeline` or the frame. `add_material`, `set_quality` and the `reload_*` calls still wait, as their answer depends on it.
- **Opening the renderer** waits only for plain boxes, text and the final picture. The rest is made while the game loads. The first frame with a scene waits for all of it, and that is not late, since there was no time before. A quality set meanwhile replaces what is not made yet.
- **The boot screen** is `render.Boot`: a bar that shows once it has taken 150 ms, so that a second launch does not flash it. `PipelineUse.started()` is what it asks for. Ragball and the program that `sausage new` writes show one, before and after `on_reload`.
- **A scope is ready** only when the first pipelines of its shaders are there too. They are not in `uses`. `AssetStore.pump` without any limit waits for the threads, as whoever calls it wants all of it now; with a limit it never does.
- **`Render.finish_pipelines()`** waits for all that was started, for tools and tests. With it `SAUSAGE_API_VERSION` is 21.
- **Tapes:** in `sausage dev` the runner turns on `Session.set_at_once`. `prepare_*` then waits and never says `Pending`, so a game's state cannot depend on the driver. It costs a hitch in development.
- **Numbers:** `pipeline_held_ms`, in `Stats` and on the `render` channel, is how long the game's own thread stood still. `pipeline_ms` is the driver's time on all threads, which no longer means a hitch.

The same machine as in phase 1, the middle of five runs of `render_proof -- --pipelines`:

| | Cache off, no threads | Cache off | Cache on, no threads | Cache on |
|---|---|---|---|---|
| Until the renderer is open and can show a boot screen | 618 ms | 23 ms | 7.9 ms | 2.0 ms |
| Until all that it opened with is there | 618 ms | 208 ms | 7.9 ms | 7.6 ms |
| The longest frame of the boot screen | - | 1.2 ms | - | 1.0 ms |

A second of Ragball without a boot screen or a cache holds up its thread for 346-382 ms in place of 1007-1024 ms. The driver takes 30% to 50% longer in all when several are made at once. The weakest machine we support, and other drivers, are still not measured.

## Consequences

- Making pipelines becomes part of loading: it has a budget, shows in the progress bar and hides behind the transition.
- A hitch from a pipeline has a name, and the warning says how to remove it.
- Authors declare variants. What they forget costs a hitch and a warning, never a wrong picture.
- The driver works on other threads, so a preload during play no longer holds up a frame. What is drawn before it is ready still does.
- We rely on something that SDL does but does not promise. Each update of SDL needs a look at its Vulkan backend.

## Alternatives Considered

- **Make every variant with every shader.** Simple, but a UI effect alone has 24 places for pipelines, and a game uses few.
- **Record what was drawn and replay it at the next launch.** It misses the first launch, which is the slowest, and whatever nobody has reached. The late warnings give the same list to the author, where it helps every player.
- **Draw something else until the pipeline is there.** It hides the hitch behind a wrong picture, and makes pictures depend on timing.
- **Ship compiled GPU code.** It only fits one GPU and driver version, which works for consoles but not for PCs.
- **Start with threads or a cache.** Either may be needed. Neither finds the pipelines that nobody asked for in time, and both cost more than declaring them.

## Verification Plan

1. **Timing:** with the GPU probe, a masked additive triangle that was not declared counts as one late pipeline the first time and none the second. The same one, prepared, counts as none. The warning's `fix`, pasted into a manifest, removes it.
2. **Prepare:** each call makes at most one pipeline. For every set of `MAT_` flags, with and without a vertex shader, `add_material` makes none after `.Done`. A refusal leaks nothing and leaves the surface usable.
3. **Manifests:** code and TOML give equal manifests. Two scopes with different uses share one surface, and pipeline counts return to where they were after a round trip.
4. **Pump:** with `max_uploads` at 1, a use of several pipelines takes that many calls, progress never goes back, and the batch is not ready before the last. Cancelling halfway leaks nothing.
5. **Quality:** pictures are identical whether or not a change was prepared. Adding a material halfway through does not leave one out.
6. **Allocation:** a frame without new pipelines, and an idle `pump`, stay at `@budget(max_heap_allocs: 0)`.
7. **On a real GPU:** report median, p95 and worst time for each pipeline, and the total for opening the renderer, with the driver's cache off and on. Name the GPU and the driver.

## Limits

- Graphics pipelines only; the engine has no compute pipelines.
- Vulkan only, as in ADR 0035.
- Some drivers finish compiling at the first draw rather than when the pipeline is made. That shows as a slow frame with no late pipeline. If it is measured, a prepared pipeline also needs a small draw out of sight.
