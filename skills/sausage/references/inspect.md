# Look Around a Held Game: the Inspector

F8 holds the game that `sausage dev` plays. A game with an inspector can then be flown through, and its things clicked and read, at any tick of the tape. The game says what its things are. It needs no scene file, and nothing that you do here changes its state or its physics.

## Give the game an inspector

A package of its own, as a rule in inspector/. It is only for development: `sausage check` and `sausage build` refuse it in what app/ ships. In sausage.toml:

  [targets]
  inspect = "my_inspector"

In inspector/, with a package.blood that says caps: [] and has the Deps sim, game, core, platform and inspect, and a place among `members` in workspace.blood:

  pub fn world(s: sim.GameState, show: game.Show, view: core.Rect, selected: str) -> inspect.WorldInspect {
      let w = inspect.WorldInspect { kind: .ThreeD }
      for i in 0..s.actors.len() {
          let a = s.actors[i]
          let id = "actor:${a.id}"
          let one = inspect.Subject {
              id: id.clone(), label: a.name.clone(), group: "actors", anchor: a.pos,
              bounds: .Sphere { center: a.pos, radius: 0.6f32 },
              actor: .Some(a.id), state_path: "actors[${i}]",
          }
          if id == selected {
              one.fields.push(inspect.Field { key: "speed", value: "${a.vel.len()} m/s" })
              w.lines.push(inspect.Line { a: a.pos, b: a.pos.add(a.vel), color: one.color })
          }
          w.subjects.push(one)
      }
      w
  }

  pub fn draw(s: sim.GameState, mut show: game.Show, view: inspect.InspectView, lines: [platform.DebugLine]) needs { platform.Render, platform.Assets, platform.Host } {
      game.draw_scene(s, mut show, view.rect, view.cam, lines)
  }

- world only reads, and draws nothing. Fill in fields, and lines about one thing, only for the one whose id is `selected`: fields of others are dropped.
- draw is the game from another camera: view.cam, or view.view2d in a flat world. It calls render_frame once, with these lines. Usually that is the game's own draw, cut in two: draw(s, mut show, view) calls draw_scene with its own camera and lines. show is there for what a picture needs on the way; load, replace and release nothing.
- Neither has Physics: that is the running world. Keep in the state or the show what you want to tell of it.
- A game without a show has neither `show`.

## What there is to say

- WorldKind: ThreeD, TwoD, or Locked for a menu or a loading screen, where there is no free camera.
- Subject: id is the same from tick to tick and no other's, at most 128 bytes. anchor is what the camera goes to and follows. actor is the number that you give to observe.decide, so that its decisions belong to it, and state_path is where it is in the state, as `sausage dvr state` takes it.
- Bounds, what a click has to hit: Sphere, Capsule, Aabb and Point in 3D, Rect2D and Circle2D in 2D. A ragdoll is one capsule, not fifteen bodies.
- Field: key, value, and tone (Normal, Dim, Accent, Warn, Bad).
- Line in metres goes over the world, and Line2D in the units of a flat one. banner is a line of words for the whole world.
- InspectPane: where the game shows its world in the window. In 3D leave panes empty: the viewports of the frame are known. A flat world has to give one, with kind: .TwoD and world_to_px, or nothing in the game's own picture can be clicked.
- View2D: center, zoom in pixels for each unit, and y_up. default_2d and default_cam are where the free camera begins when no pane says it.
- At most 2048 subjects, 64 fields, 512 lines of each kind and 16 panes. What was left out is counted in `truncated`, and a subject with an id that is empty, too long or there twice in skipped_invalid.

## While it is held

F8 changes nothing in the picture: it is the game's own camera until you take it.

- Hold the right button to look around, and fly with W, A, S, D, Q and E, faster with Shift; the wheel then sets the speed. Hold the middle button to go around, with Shift to go sideways. The wheel goes nearer. The first of these takes the camera off the game, from where it is. In a flat world either button and W, A, S, D move the picture, and the wheel goes nearer to what is under the mouse.
- A click selects. More clicks in the same place go on to what is behind.
- F goes to what is selected and follows it, also through the tape. Flying or going sideways lets go of it.
- C changes between the game's camera and yours. Shift+C is where yours was the last time that the game was held.
- Escape lets go of what is selected, and then of the camera. It never lets the game go on.
- The keys of the tape work from wherever you are: Left and Right, Home and End, Space and the others of `sausage guide dvr`.
- F5, `Play from here`, goes on from the tick that is shown, and you need not have recorded anything before. F8 goes on from where the game was. Both give the camera back to the game.

## From a terminal

`sausage request --hold` holds the game too. What you ask is about the tick that the window shows, and the window keeps its camera, its selection and its picture.

- `sausage dvr world` lists the subjects; `--select ID` adds the fields of one, and `--json` has the whole WorldInspect.
- `sausage dvr look near.png --frame ID` puts one in the middle, and `--cam EX,EY,EZ,TX,TY,TZ` with `--fov DEGREES` looks from a place at another; both together look at the subject from that side. Alone it is the camera of the window. It prints the camera that it had, for the next look. A flat world takes only --frame. Without a name the picture is .sausage/dev/inspect.png.
- `sausage dvr branch` plays on from the shown tick, as F5 does.
- They refuse with inspect.no_binding (no inspector in sausage.toml), inspect.not_held (the game plays), inspect.locked (a menu is no place for a camera), inspect.not_found (no subject has that id at this tick) and inspect.failed (the inspector stopped, and waits for new code).

## When you edit the code

- The game stays held, with your camera and what is selected, and the new code draws the same tick.
- A loop starts again only when the game goes on. Until then `sausage loop wait` answers at once with loop.held: press F8, or run `sausage request --resume`, and wait again.
- A trap in the inspector is told, and the game's own picture comes back at the same tick. The next build that loads is tried anew.
- inspect.nothing_drawn: draw did not call render_frame.
