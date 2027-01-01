# A Game for a Headset: xr

Both eyes are drawn in one pass, the head and the hands are in the input, and the whole game can be played at a desk, without a headset. A game names one package, `xr`, in game/package.blood:

  Dep { name: "xr", source: .Path { path: "../.sausage/packages/xr" } }

In this version nothing opens a real headset yet: app/ provides `xr.NullPulse` and `xr.NullShow`, and the simulator below stands in for one.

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
- A flat interface has no place between two eyes. set_ui_draws and glyph_quads before render_stereo are left out, with render.flat_ui. Draw the interface to a target with render_to, and show that on a mesh.
- For a picture that is none of the eyes, such as a mirror: render_to_keep, then keep_shared(), then render_stereo. Lamps, particles and kept meshes stay for the eyes; the look, the post effects and the flat interface are the picture's own, so give the eyes theirs after it.

## Your own shaders

Nothing to do. Of a game that names `xr`, each shader in assets/ is compiled once more for both eyes, and takes the camera and the scene's color and depth of the eye it draws. Do not write view_index. When something of your own is another for each eye, put @each_view before that member of a uniform's struct, or before that texture.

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
- Panels of xr.Show.set_panels are checked and listed there, and not drawn: a compositor does that.
- Nothing of it ships: `sausage check` refuses an app that reaches xr_dev. Without SAUSAGE_XR, `sausage dev` plays as on a machine without a headset.
