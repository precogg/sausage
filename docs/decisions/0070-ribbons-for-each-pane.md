# ADR 0070: A Strip for Each Pane's Eye, From One Trail

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0022](0022-vfx-particles-trails-decals.md), [ADR 0041](0041-material-samplers-uniforms-and-transparent-surfaces.md)

## Context

A trail that faces the camera is widened on the CPU, toward one eye (`World.emit(eye, ..)`). A frame hands the renderer one
set of strips, and every pane of a split screen drew all of them. A second camera that looks at the trail from another side
sees the first camera's strip on edge: a ball's trail seen from the sideline and from behind the goal is a thin line in one
of the two panes. A locked strip, such as a slash along the ground, lies the same for everyone and was fine.

## Decision

### 1. A span says which panes draw it

`platform.DrawRibbonSpan` has `panes: u32`: bit `i` for `viewports[i]` of the frame, and 0 for all of them, which is what
every span was before. `platform.RIBBON_PANES` is 32.

- `place_ribbons` gives a pane only the spans for it. `draw_ribbons` joins spans that follow each other in the indices,
  but only among those of one pane, so two panes' strips never share a draw.
- The bits count the viewports the frame was given. One that the frame leaves out, as it is empty or off screen, is still
  counted: a strip for it is not seen, and that is no mistake.
- A span with a bit at or past the number of viewports is left out, counted in `skipped_vfx`, and the first of a frame is
  told: `render.ribbon_panes`, with `path` `ribbon_spans[i]`, `field` `panes`, what bits the frame has, and a fix.
  The masks are looked at first: also in a frame where no pane is drawn, and before the span's vertices and texture, so a
  span that is wrong in two ways is told for its mask and counted once.
- A frame of more than 32 viewports: those from the 33rd on draw only spans with 0. No such span is wrong, so nothing is
  told.
- `stats.ribbons` counts spans that at least one pane of the frame draws, so a trail that faces the camera counts once for
  each pane, and a span only for viewports that are left out does not count.
- `render_to`, and the frames that the runner keeps and draws again (`kept.blood`, `pictures.blood`), take the same
  viewports with the same spans, so the bits name the same panes.
- `SAUSAGE_API_VERSION` is 26: the span is a type that crosses the game library's table.

### 2. vfx makes a strip for each eye from one history

```blood
pub fn World.emit_panes(w: World, eyes: [core.V3], mut out: Batch) fails { core.Diagnostic }
pub fn World.emit_pane_ribbons(w: World, eyes: [core.V3], mut verts: Vec<platform.DrawRibbonVert>, mut spans: Vec<platform.DrawRibbonSpan>) fails { core.Diagnostic }
```

- `eyes[i]` is the eye of `viewports[i]`. A trail that faces the camera gets a strip for each eye, with only that pane's bit.
  A locked trail is made once, with 0, and is exactly what `emit` makes. Trails are not stepped or changed for a pane.
- One eye gives what `emit` and `emit_ribbons` give, bit for bit, with 0: a game of one pane changes nothing. With no eye
  only the locked strips are made.
- More than `RIBBON_PANES` eyes fail with `vfx.too_many_eyes`, and an eye that is not three finite numbers with
  `vfx.bad_place` (`field` `eyes[i]`). `out` is then empty: nothing half made is drawn.
- For each trail the strips follow each other, the first eye's first, so that each pane sees the trails in the order of one
  eye, as before.
- `Budget.panes` (1, at most `RIBBON_PANES`) gives `Batch.for_budget` room for a strip per trail and pane:
  `Budget.ribbon_verts()` and `Budget.ribbon_spans()` count them. A frame of that many panes takes no memory, which a test
  under `@budget(max_heap_allocs: 0)` with four eyes keeps true. More panes than the budget says still work, but grow the
  lists.

A split screen of up to four panes:

```blood
// In the show, once: room for four panes.
pub batch: vfx.Batch = vfx.Batch.for_budget(vfx.Budget { panes: 4u32 })

// In draw, with the viewports of this frame.
let eyes = [v.camera.eye() for v in viewports]
show.vfx.emit_panes(eyes.view_of(), mut show.batch)?
let b = show.batch
platform.Render.set_frame_extras(b.particles.view_of(), b.ribbons.view_of(), b.ribbon_spans.view_of(), b.decals.view_of(), [])
platform.Render.render_frame(viewports.view_of(), boxes, meshes, joints, lines, quads)
```

## Alternatives

- **Widen the strip in the vertex shader, per pane.** Each pane would face its own camera with no extra vertices. It needs
  the spine and the across of every point on the GPU, a new vertex layout and a shader for it, and ribbons that a game
  makes itself would change meaning. Few trails and few panes make the CPU copies cheap.
- **One `set_frame_extras` per pane.** The renderer draws all panes in one frame, and the other extras are for all of them.
- **The bits in `flags`.** No new field, and no new table version, but `flags` takes `PARTICLE_` bits, and a mask in its high
  bits would be easy to get wrong.

## Consequences

- A game with a split screen and trails that face the camera calls `emit_panes` with the eyes of its viewports, in their
  order, and sets `Budget.panes`. Nothing else changes, and a game of one pane changes nothing.
- A game that makes ribbons itself may set `panes`, and may keep 0.
- Particles face each pane's camera in the shader already, and decals do not face a camera, so neither changes.
