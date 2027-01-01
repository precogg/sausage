# A Game for a Headset: xr

Both eyes are drawn in one pass, the head and the hands are in the input, and the whole game can be played at a desk, without a headset. A game names one package, `xr`, in game/package.blood:

  Dep { name: "xr", source: .Path { path: "../.sausage/packages/xr" } }

An app for a screen provides `xr.NullPulse` and `xr.NullShow`. An app for a headset on a PC has `openxr`, as below. Headsets that are a computer of their own, such as Quest, are not there yet, and `openxr` itself was so far played with simulated devices only, and with no real headset.

## The smallest wiring

  /// Where the head and the hands are, sampled for this tick. A take keeps it, and plays it again.
  pub fn tick(mut s: sim.GameState, input: platform.InputFrame) needs { xr.Pulse } {
      let right = input.xr.hands[platform.XR_RIGHT]
      if right.flags & platform.XR_GRIP_TRACKED != 0u32 && right.trigger > 0.5f32 { xr.Pulse.pulse(.Right, 0.5f32, 0.0f32, 0.05f32) }
  }

  pub fn draw(s: sim.GameState, view: core.Rect) needs { platform.Render, xr.Show } {
      // Where the play space lies in the world. Move this to move the player.
      let rig = platform.Pose { pos: s.player }
      let _ = platform.Render.render_stereo(xr.Show.eyes(rig), boxes, meshes, joints, [])
  }

- `tick` gets `xr.Pulse` and `draw` gets `xr.Show`, and neither gets the other. What the eyes see now is live and in no take, so a rule cannot read it.
- Poses are in metres in the play space: put `rig` in front of them to have them in the world. `grip` is where the palm is, and `aim` is where it points.
- `xr.Show.state().session` is `.None` without a headset: draw with render_frame then.
- set_frame_look, set_frame_lights, set_frame_extras and the kept meshes work as with render_frame, and both eyes count as one pane.
- A flat interface has no place between two eyes. set_ui_draws and glyph_quads before render_stereo are left out, with render.flat_ui. Draw the interface to a target with render_to, and show that as a panel, as below.
- For a picture that is none of the eyes, such as a mirror: render_to_keep, then keep_shared(), then render_stereo. Lamps, particles and kept meshes stay for the eyes; the look, the post effects and the flat interface are the picture's own, so give the eyes theirs after it.

## Interfaces: panels of two kinds

Draw the interface to a target in `draw`, before the eyes, as for any screen in the world:

  let screen = platform.Render.add_target(640u32, 400u32)          // once, in on_reload
  view.ctx.draws.submit()                                          // after view.finish_draws
  let _ = platform.Render.render_to(screen, [platform.Viewport { rect: core.Rect.new(0.0f32, 0.0f32, 640.0f32, 400.0f32) }], [], [], [], [], [])

- A computer on the wrist or a sign belongs to the world: a flat mesh with platform.MaterialDesc.unlit(screen). Hands and walls hide it, and it is as sharp as the picture is.
- A pause menu belongs over the world: the headset's compositor lays it over the finished picture, sharper than the eyes are, and nothing hides it.

  let eyes = xr.Show.eyes(rig)
  xr.Show.set_panels([xr.XrPanel { texture: screen, pose: s.menu_at, space: .World, size_m: core.V2 { x: 0.8f32, y: 0.5f32 } }])
  let _ = platform.Render.render_stereo(eyes, boxes, meshes, joints, [])

- pose is the middle of a panel, seen from its +z side with +x right and +y up. From behind there is nothing. space says what it is told from: .World goes through the rig of this frame's eyes, .Play is the room that the player stands in, and .Head goes wherever they look.
- The last panel lies on top. They stay until the next set_panels, and `[]` takes them away. At most 15, and a headset with fewer layers leaves out the first ones, with xr.panels_over_limit.
- see_through: true lets the texture's alpha count. Otherwise the whole panel is solid.
- Set them without one before its texture is released: a panel without a texture is left out, with xr.panel_gone.

A hand presses a button of either kind by its ray, in `tick`:

  let hand = rig.mul(input.xr.hands[platform.XR_RIGHT].aim).ray()
  let pulls = input.xr.buttons & platform.XR_RIGHT_TRIGGER != 0u32
  let nav = match ui.ray_on_panel(hand, s.menu_at, core.V2 { x: 0.8f32, y: 0.5f32 }, 640.0f32, 400.0f32) {
      .Some(hit) => ui.SeatNav { active: true, mouse_x: hit.x, mouse_y: hit.y, mouse_clicked: pulls && !s.pulled, mouse_down: pulls },
      .None => ui.SeatNav { active: true },
  }

- The ray and the pose are of one space: put the same rig before both, and `rig.mul(input.xr.head)` before the pose of a .Head panel. The sizes are those of the panel and of its ui.View.
- None means past it, or from behind. Of several panels the one with the least hit.distance gets the press. A wall between is for a cast of your own.

## Your own shaders

Nothing to do. Of a game that names `xr`, each shader in assets/ is compiled once more for both eyes, and takes the camera and the scene's color and depth of the eye it draws. Do not write view_index. When something of your own is another for each eye, put @each_view before that member of a uniform's struct, or before that texture.

## An app for a headset on a PC: openxr

It talks to whatever OpenXR runtime the player has: SteamVR, Monado, or the one of the headset's maker. In a checkout build its library once, in the engine's folder:

  bun tools/build_deps.ts --with xr

In app/package.blood, with gpu_bgpu and render, and with bgpu, which comes with the toolchain:

  Dep { name: "openxr", source: .Path { path: "../.sausage/packages/openxr" }, caps: [.Env], allow_ffi: true }
  Dep { name: "bgpu", caps: [.Env], allow_ffi: true }

There is no window. The runtime makes the GPU's device, has the images, and says when a frame begins:

  let headset = openxr.Session.open("My Game")?
  let gpu = provide { openxr.Lend(headset.handle()) } { gpu_bgpu.Session.adopt(gpu_bgpu.Views { count: 2u32 })? }
  provide { gpu_bgpu.Live(gpu) } {
      let view = render.Session.open(render.Look {})?
      provide { render.Live(view.handle), openxr.Show(headset.handle()), openxr.Pulse(headset.handle()) } {
          let clock = core.FixedStep.hz(60u32)
          loop {
              let f = headset.begin(gpu, view)
              if f.step == .Leave { break }
              if f.step == .Idle { std.sys.Clock.sleep(std.time.Duration { ns: f.wait_ms.to_i64() * 1_000_000i64 }); continue }
              let n = if f.plays { clock.advance(f.dt) } else { 0u32 }
              headset.sample(n, clock.dt)
              for i in 0u32..n { game.tick(mut state, headset.input(i, platform.InputFrame {})) }
              if headset.open_picture(view) { game.draw(state) }
              headset.end(gpu, view)
          }
      }
      headset.detach(gpu, view)
      view.close()
  }
  gpu.close()
  headset.close()

- Each tick of a frame gets the poses of its own moment, and the last tick those of when the frame is seen. Call `sample` also with 0 ticks: a press in such a frame is heard by the next tick.
- `input` also fills the pad of the first seat from the controllers, so menus for a pad work.
- While the system's menu is open `facts().overlay_open` is true, the game goes on, and no button is pressed. With the headset off `facts().suspended` is true and there are no frames.
- A session that is lost is made again by itself. `.Leave` means to save and go: the player has closed the game, or the runtime has ended. `take_fault` says what went wrong, and `request_exit` is for a Quit of your own.
- Panels are shown in the frames in which the eyes were drawn. `describe().panels` says of each what became of it. There is no window that shows the eyes.
- `describe()` is all of it as text and JSON, with the milliseconds of each step. `lines` are the hands and the boundary, for the last argument of render_stereo.
- On an NVIDIA GPU it is refused with gpu.unproven_views, as the driver was seen to lose the device. xr.no_runtime and xr.no_headset say what to start or connect.

## For the chip of a headset: RenderPath.Quest

  let _ = platform.Render.set_quality(platform.RenderQuality.quest())

render_stereo then draws the shadow maps, one pass for the scene and one for the finished picture, as each further pass is dear on such a chip. Without it, both eyes are drawn as a flat picture is. Flat pictures never change.

- anti_aliasing is .Msaa4, or .Msaa2. A GPU without it refuses the quality, and the one before stays.
- Not there: occlusion, contact shadows, bloom, depth of field, sun shafts, sharpening, a render_scale above 100, or below it with .Fsr1. set_quality refuses them with render.quest_path and the name of the field.
- What a frame asks for and cannot have is left out, and render.quest_path names it: creases, decals, and soft particles and ribbons. Soft is the default, so give them flags: 0u32.
- Fog works. A solid surface shader of your own has to end with fogged_solid(color, s.world) for it, as shaders/surface.part.saus.wgsl in the engine tells.
- A post_fx costs one pass more, and one more if it reads depth. at: .Half in its PostFxDraw works it out for a quarter of the pixels and puts it back along the edges of things. It is for what is smooth, such as fog or glow: detail finer than two pixels is lost.

## At a desk: SAUSAGE_XR=sim

  SAUSAGE_XR=sim sausage dev

The window shows both eyes side by side, with the angles of a real headset, and the hands, where they point and the boundary as lines.

  the mouse        points the hand that moves        left button      its trigger
  middle, or F     its squeeze                       the wheel        nearer and further
  Tab              the other hand                    right button     held, turns the head
  W A S D, Q E     walk, down and up; Shift faster   arrows, C        the stick, and its button
  Z, X             A and B, or X and Y on the left   M                the menu button
  R                recenter                          H                hides the lines

- The game hears these keys and the mouse too, as it would with a headset on.
- The session is in the program around the game, so a new build goes on with the same head and hands.
- It draws with bgpu, which takes an app with window_bgpu or gpu_bgpu, as `sausage new` makes. With SDL it is refused with gpu.no_views.
- On an NVIDIA GPU it is refused with gpu.unproven_views, as the driver was seen to lose the device. VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json has Mesa draw on the processor instead: slow, and right.
- `modules.xr` in .sausage/dev/state.json has the poses, the buttons, the rig, the refresh rate, the pulses and the panels. `sausage look --window` is a picture of both eyes, and `sausage look` one flat view that holds what the two see.
- Panels of xr.Show.set_panels are drawn over both eyes, after the post effects, and as sharp as the window is. Set them before render_stereo, or they come a picture later. The one flat view of `sausage look` has none.
- Nothing of it ships: `sausage check` refuses an app that reaches xr_dev. Without SAUSAGE_XR, `sausage dev` plays as on a machine without a headset.
