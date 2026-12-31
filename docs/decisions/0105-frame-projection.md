# ADR 0105: A frame as text without a GPU

- **Date:** 2026-12-26
- **Status:** Accepted
- **Accepted:** 2026-12-26, by the user, with all recommendations
- **Builds on:** [ADR 0013](0013-pictures-of-play.md), [ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md), [ADR 0060](0060-kept-meshes-values-of-a-frame-and-stretch.md), [ADR 0084](0084-headless-replay.md)

## Questions answered on 2026-12-26

1. Should `frame` report everything that **could** be seen, including things behind a wall? Yes. Label the bounds and tint as estimates of what the picture will show. Use a PNG to settle occlusion, lighting and final color.
2. Where should the first version run? Use a fresh game or a recorded take. Both work on a machine without a GPU. A live query can follow if replay costs too much.

## Context

An agent checking why a figure has disappeared can often stop at “in the right pane, two pixels tall”. It needs the camera, draw list and HUD together. The state alone may have none of them.

A headless window still uses a GPU. Only replay takes the `open_without_gpu` path with `gpu.Probe` in [runner/main.blood](../../packages/runner/src/main.blood). [Replay](../../packages/runner_core/src/replay.blood) loads the game and runs its ticks without calling `draw`. Meanwhile [Memory.render_frame](../../packages/runner_core/src/kept.blood) already copies the main submission and extras together before adding the runner's overlays. The game need supply nothing new.

## Decision

Add a one-shot Dev command in Ring 1 `cli` and Ring 2 `runner`. Ring 1 Optional `render` exposes pure bounds queries beside its [session queries](../../packages/render/src/session.blood). The probe and both formatters stay out of shipped apps. Reload tier is inapplicable. Each invocation starts with the current build and discards its data on exit. No new service, FFI, game schema, take format or change to `[targets] frame`.

```text
sausage frame
sausage frame --take build/takes/1 --at 420 --json
sausage frame build/takes/1 --at 420

tick 420  1280x720  possible visibility  bounds in pixels
pane 0  box[3]      [40,90,84,132)     8.5 m  rgba #ff8040ff
pane 1  mesh[5]     [964,345,966,347)  71 m   tint #ffffffff  sphere
ui      legacy.quad[0]     [0,0,1280,32)             fill #202020ff
```

- Accept a positional take or `--take TAKE`. `--at` is an absolute tick, defaulting to the last tick of the take. Without a take, draw the initial state by default or run idle ticks up to `--at` within replay's idle limit. Reject ticks outside the available interval including attempts to wrap a take. Report the actual tick, source, dimensions and pane rects. Use the selected recorded input's nonzero view size, falling back to the runner defaults at startup or without a size.
- Share the replay setup and tick loop, including pack checks, recorded edits, external observations, audio skips and error handling. Stop after the selected tick's edits, including edits at the starting checkpoint. A trap, refused edit or missing observation fails the command. The report describes a single draw by this build. [Game draw code](../../packages/cli/src/glue.blood) can mutate presentation state, so effects accumulated across earlier draws may differ from live play. Ordinary `loop run` still never draws.
- Call the game's `draw` once. Arm a collector **only during that call** at the main `render_frame` submission, before resources can be released. Validate the submission on the counting device and project its game data. Exclude `render_to` contents and runner chrome. Require exactly one successful main submission, even for an empty scene. Discard the report if draw subsequently fails. No readback, PNG, window or hardware device.
- One typed report drives text and `--json`. Use zero-based pane, kind and original submission index as the key within a frame, adding part and instance for kept draws. Order by pane, then fixed kind order below, then source indices, with UI once at the end. Distances are Euclidean metres from the camera eye to the world bound center. Report submitted sRGB RGBA or mesh tint (`#RRGGBBAA`), marking varying vertex colors as mixed. In probe mode summarize vertex colors on mesh creation and replacement, discarding that summary on release. Include mesh and material handles for diagnosis. Neither keys nor handles promise identity across frames.

For example, the first row above appears in the JSON report’s `rows` array as follows. UI rows omit pane and distance.

```json
{"pane":0,"kind":"box","index":3,"bbox":[40,90,84,132],"distance":8.5,"rgba":"#ff8040ff"}
```

### What can be seen

1. Follow the [renderer’s pane selection](../../packages/render/src/renderer.blood). Keep the original viewport index for pane bits even if earlier panes were skipped. Use the aspect of the [scaled scene rectangle](../../packages/render/src/lamp_shadows.blood) in [camera_view_proj](../../packages/render/src/view.blood) and preserve camera roll. Clip a box's edges to the near and far planes **before** perspective division, retaining inside corners and intersections. Enclose spheres in camera-aligned boxes. Map extrema to top-left target pixels, intersect with pane and target, skip empty intersections and round out to half-open `[left,top,right,bottom)`. A box surrounding the eye can fill the pane even when no corner projects inside it.
2. List boxes, ordinary meshes, then kept instances. Use oriented box extents and the renderer's mesh spheres with joint transforms, stretch, shape growth and material padding. Share the math in [batches](../../packages/render/src/batches.blood) and [cascades](../../packages/render/src/cascades.blood) for every material, even with shadows off. Mark conservative bounds.
3. [Kept sets](../../packages/render/src/kept.blood) retain a buffer and part bounds. In this mode alone, copy instance descriptors on successful `keep_meshes` from game load onward and retire them on release before handle reuse. Follow the renderer's part range, rest-center distance test and material override. Apply live moves per instance and bound animation over the pose table. Never report a whole crowd as one figure.
4. Include particles by billboard extent including stretch, ribbons by span respecting pane bits, decals by box and debug lines by clipped segment with stroke width. Mark depth-dependent effects as candidates. Use the bounds' midpoint for spans and lines.
5. Report legacy UI quads and glyphs and the [ordered UI list](../../packages/platform/src/ui_draw.blood) in target coordinates. Bound each transformed quad including border and shadow, each rotated/skewed glyph and each indexed triangle run. Key each occurrence by list (legacy or ordered), kind, command ordinal where applicable and element index. Two commands may draw the same range under different clips. Apply the current clip, skip mask geometry and intersect with enclosing mask bounds, marking masked rows approximate. These are draw rectangles. Widget IDs and hit targets cannot be inferred from them.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | Bounds in `render`, collector and typed report in `runner` | — | CPU fixtures cover a box behind the eye, a crossing edge, a camera inside a box, odd split panes with roll at fractional scale after a skipped pane, mirrored/skinned meshes, kept moves and handle reuse, pane-specific ribbons, clipped glyphs, repeated UI ranges under distinct clips, mesh color replacement and nested masks. Compare exact rows and check unchanged zero-allocation budgets with collection off. | planned |
| 2 | `cli` command, help and formats, runner mode, `dev_proof` and `compat/checks.toml` | 1 | With no GPU available, inspect startup and a take starting at a nonzero tick, including an edit on the last tick. Assert one draw, no readback, identical text/JSON values, failure on missing submission, trap and out-of-range tick, and zero draws for normal replay. | planned |

## Alternatives considered

- Reading a live frame is quicker for a long session, but requires a running renderer. A software rasterizer would still have to interpret the game's shaders to tell which pixels survive.

## Limits & risks

- A tiny object crossing the near plane can yield huge or nonfinite numbers. Clip first, check all inputs and results for finiteness and fail on invalid geometry. Return a `core.Diagnostic` with code, path, expected, actual, did_you_mean and fix for invalid arguments, bad data or missing bounds. Never reuse an earlier frame.
- Four panes over a large crowd can swamp the CLI. Stream rows from the runner in bounded batches, draining them incrementally in the CLI. Spool to a temporary file until draw succeeds and remove it on exit. Exit 0 for a complete report, 2 for invalid arguments and 1 for replay, projection or I/O failures. Send diagnostics on stderr if output breaks. Let `--pane N` narrow 3D rows while retaining global UI. Test 100,000 rows for complete counts and order and measure replay time, projection time and peak memory separately.

## As built

### Slice 1

### Slice 2
