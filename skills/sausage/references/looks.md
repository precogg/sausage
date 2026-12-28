# Looks: Sky, Fog, Shadows and the Camera's Effects

assets/day.look.toml. What is left out is off, and costs nothing:

  [sky]
  zenith = "#2f74c9"        # a gradient; or panorama = "sky.png", twice as wide as high
  horizon = "#b9d9ef"
  light = 0.6               # how much of the ambient light comes from the sky
  [fog]
  begin = 300               # metres; or density, base and falloff, for fog on the ground
  end = 1600
  [shadows]
  distance = 400            # up to four cascades reach so far
  [occlusion]
  amount = 2.2
  [camera]
  tonemap = "filmic"        # or neutral, agx, aces
  contrast = 1.08
  bloom = 0.5

game needs { name: "look" } among the deps in its package.blood. In the state or the show: day: look.Look = look.Look {}. In on_reload:

  let file = "day.look.toml"
  s.day = try { look.LookDef.from_toml(std.text.from_utf8_lossy(platform.Assets.read(file).view_of()), file)?.load() } catch { _ => s.day }

In draw, before each render_frame, as a look is for one frame:

  let now = look.lerp(s.day, look.night(), s.dusk)      // 0 is day, 1 is night
  now.world.seconds = s.time                            // the game's own time, for grain and shaders
  now.camera.flash_amount = s.hit                       // any field can change with the frame
  platform.Render.set_frame_look(now.world, [now.camera])
  platform.Render.set_frame_lights(lamps.view_of())     // platform.PointLight: falloff = 1.0 reaches far, specular = 0.0 never gleams, shadow = 1.0 throws shadows

- Shadows of lamps: 2 lamps at once with RenderQuality.shadows at Low, 4 at Medium, 8 at High, none at Off. Of those that ask, the ones that light the largest part of the view come first; shadow_priority = 3.0 makes one count three times, and the last ones fade. A still lamp among still things costs no drawing. What lies within shadow_near = 0.25 m throws none: the lamp's own bulb and shade; let a longer lampshade or post have cast_shadow = false or MAT_NO_SHADOW. dev/state.json has lamp_shadows: which lamps have one, and why the others do not.
- One camera look is for all viewports; or give one for each, such as a replay with depth of field beside live ones.
- All fields with their units: packages/platform/src/look.blood in the engine. The file has the same names.
- Presets: look.plain_look, clear_day, golden_hour, overcast, night, broadcast and noir. As files: packages/look/presets in the engine. to_toml writes any look as a file.
- The sun is not in it: platform.Render.set_frame_light. A sky's `light` takes the place of its ambient light.
- A far plane: platform.Camera { far: 2000.0f32 }.
- A saved file shows at once. A mistake names the line, and the look before it stays.
- What a machine can afford is apart from it: keep a platform.QualityChange.new(), and call quality.follow(session.live.video.quality()) once a frame, with packages/options. It makes what another quality needs a pipeline at a time, while the old picture stays, and says .Refused once when the renderer cannot have it. First session.fit_to(platform.Render.graphics_caps()), so that the menu offers only what works. An effect shows when the look asks for it and the quality allows it.
- Nothing to see? now.camera.view = .Occlusion shows what the renderer works with; also Depth, Normals, ContactShadows, Cascades, Bloom, Clipping and Fights, which marks surfaces that flicker. now.inspect_text() tells what is on and what is off.
