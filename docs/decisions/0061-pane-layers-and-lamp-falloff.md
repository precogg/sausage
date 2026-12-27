# ADR 0061: A Layer Over Each Pane's Finished Picture, and How Each Lamp Falls Off and Gleams

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md), [ADR 0045](0045-render-look-post-processing-and-quality.md)

## Context

A game asked for two things of the renderer.

1. **A layer over the finished 3D picture of a pane,** such as frost that grows in from the edges of the picture. The game drew it as a see-through mesh just before the camera, so it went through tone mapping, bloom, the grade and the vignette like the scene, and changed with every look. It wants a shader of its own that knows the size of its pane, that comes after all of that, and that lies under the interface.
2. **How each lamp fades with distance and how strongly it gleams.** All lamps fell with the square of the distance (ADR 0045). Torches, lasers and furnaces want to differ: a torch falls slowly (a power of about 0.65) and shows no highlight, a laser reaches 22 m (0.5), a furnace falls fast (1.35). The game hid the power and whether a lamp gleams in the fractions of the radius, and its own shader took them out again.

## Decision

### 1. The layer is a UI effect as large as the pane, first in it

*Found:* this already works. The 2D draw list (ADR 0036) is drawn after the post pass of every pane, into the picture that is shown, at the size of the screen or target and not of the render scale. A UI effect writes what the display shows (sRGB, alpha premultiplied), and the target holds exactly that. So a box as large as the pane, first in that pane, with the game's `ui_fx`:

```blood
v.pane("frost", pane_rect, .None) { mut v =>
    v.rect("r", ui.Box { w: .Fill, h: .Fill, style: ui.Style.plain().with_bg(ui.Color.white()).with_paint(ui.Paint.shader(frost, params)) })
    // ... the rest of the pane's interface, which lies on it
}
```

- comes after tone mapping, bloom, depth of field, the grade, grain, FXAA, the sharpening and the upscaling;
- has the colors its shader wrote, to the bit where it is opaque, and blends with the finished picture as the display has it (`Alpha`, `Additive` or `Multiply`);
- is in each pane apart, at every quality, render scale and number of samples, on the screen and in a target, and in what `bake_target` keeps;
- lies under everything that comes later in the list.

*Added,* the one thing that was missing: **`box_px(f)`** in `shaders/ui_fx.part.saus.wgsl`, how many pixels of the target the box is wide and high. In a stage a box has px of its own (`f.half_size`), and the frost wants crystals of a size on the screen; `box_px` finds the scale from the slope of `f.local`, as `covered` does for edges. For a box as large as a pane it is the pane's size.

A pass of its own was weighed: a `ui_fx` or surface per `Viewport`, drawn by the renderer between post and UI. It would add a field to `Viewport` that crosses the reload seam, a pipeline that ADR 0051 has to prepare, and a second way to do what the list does already. It would lie under the older `ui_quads` and `set_frame_extras` glyphs as well; the list's layer lies over those, which games that use `packages/ui` do not have.

A layer cannot read the scene under it. Frost, rain on the lens, a damage flash and a vignette of the game's own blend; a layer that bends the picture (heat haze, a refraction) waits until a game needs it, as ADR 0036 said of a blur behind panels.

### 2. `PointLight.falloff` and `PointLight.specular`

```blood
pub struct PointLight {
    // ... as before
    /// The power of the distance by which its light falls before `radius`: 2 as in nature, 1 slower, 0 not at all.
    pub falloff: f32 = 2.0f32
    /// How strongly it gleams on what is glossy, for a shader that draws highlights: 0 for none, 1 as the color says.
    pub specular: f32 = 1.0f32
}
```

- **The curve** is `(1 - (d/r)^4)^2 / (d^2 + 0.04)^(falloff/2)`: the same window to nothing at the radius, and the same ball of 20 cm that keeps a lamp from being endlessly bright at its middle. With `falloff = 2` the shader takes the old expression itself, not a `pow`, so **a scene whose lamps keep the defaults is the same to the bit**: all 36 pictures of `render_proof --look all` were compared byte for byte before and after.
- **`specular`** multiplies what `lamp_shine` gives for that lamp. The built-in light draws no highlights of lamps, so it does not change; a game's shader that draws its own reads `frame.lamps[i].shape.y`, and the power as `shape.x`.
- **Checked like the rest of a lamp:** `falloff` from 0 to 8 and `specular` from 0 to 100, else `render.bad_look` with the field (`lights[3].falloff`), the range and the fix, and the frame's lamps stay as they were.
- **On the GPU** a lamp is a fourth `vec4f`, `shape`: 64 bytes instead of 48. Only the lamps a pane picked go up, once per pass, so 32 lamps are 2 KB, below the 4096 bytes of a uniform; two of its four numbers are free for what lamps need next. Packing the two into the first three would have meant less precision for the spotlights' cones and directions, and so another picture.
- `platform.PointLight` grew, so `SAUSAGE_API_VERSION` is 23.
- **Not in `.look.toml`:** a look is the world and the camera of a frame, and lamps are not part of it; they come each frame from `set_frame_lights`. Nothing of a lamp belongs to a preset, and `lerp` has nothing to mix.

The game's venue can replace `reach_of` with `falloff: l.decay, specular: if l.gleams { 1.0f32 } else { 0.0f32 }`, give the radius as it is, and read `lamp.shape` in its own shader.

## Consequences

- A game puts any number of full-screen effects over a pane without them changing with the look, and moves its frost from the 3D list to its interface.
- Lamps of different kinds stand side by side in one frame; a frame that does not use the new fields looks as it did.

## Checks

- `examples/render_proof/src/layer_gpu_tests.blood`: two panes, one of them in a stage's own px a third of the screen's, each with a layer of squares 10 px wide by `box_px` and a white box of UI over it, under a strong look (ACES, exposure, saturation, vignette, bloom, grain). For the qualities Off, Low (75 % and FXAA), Medium (MSAA 2), High, 150 % and 50 % with FSR, and in a target that is baked and shown: every pixel of both panes is the layer's color exactly, or exactly what was there without it, or the two half and half within 1, and the white box is white.
- `examples/render_proof/src/lamps_gpu_tests.blood`: two lamps of falloff 2 and 0.5 in one frame, as bright at 1 m and 2.3 times as bright at 1.8 m, nothing beyond the radius; one of falloff 2 given is the default to the bit. Three lamps of specular 1, 0.5 and 0 in one frame over glossy balls (`shine.saus.wgsl`): the second gleams half as much in linear light, the third not at all.
- `packages/render/src/lamps_tests.blood`: the words of a lamp, 32 lamps in 712 words, no allocation with hundreds of lamps in two panes, and every falloff and specular out of range, also not a number, refused and named.
- `packages/ui/src/draws_tests.blood`: a layer in a pane and in a stage in another pane is the first command of each and covers its pane.
