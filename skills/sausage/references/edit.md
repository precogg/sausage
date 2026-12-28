# Look at a Scene: sausage edit look

The game that `sausage dev` plays draws its scene once more, from any place and with names and boxes over it, and you get a PNG. It is what the game shows: its lights, its materials, and things where they are now. The game does not change, and its window never shows it. What a scene has in it, and what is under a pixel, needs no game: `sausage guide scenes`.

  sausage dev --headless                                   # in the background, or without --headless where there is a screen
  sausage edit look                                        # what the game shows now, in .sausage/dev/edit.png
  sausage edit look after.png --cam 0,4,8,0,0,0 --fov 50   # from where, and at what
  sausage edit look --frame office.desk crate_1 --overlays bounds,labels
  sausage edit look --frame --overlays all                 # the whole scene

- --frame puts things into the picture, each with all that is on it, and stands where the least is in front of them. With --cam it looks the same way as that. The name of a scene in the scene, such as office, is all that is in it.
- --overlays: bounds (a box around each thing), markers (as large as their radius, with where they face), sockets, colliders (grey never moves, green moves by physics, violet by the game, yellow is an area or a sensor), labels (paths, in capitals). What --frame names is orange.
- Save a file and look at once: the look waits until the game has it. When the game cannot take the edit, the picture is of before, and the warning edit.old_game says why.
- The answer names its camera, as `sausage edit pick` takes it: what is at a pixel of the picture is one command away. Pick reads the files, so a thing that somebody has pushed is not where it finds it.
- Add --json for tools: ok, warnings, remaining (what the game could not take of the scene), and data with picture, cam, view_w, view_h, framed and tick. The exit code is 0 for a picture, 1 for none, 2 for wrong words, 4 when it took longer than --timeout.
- No `sausage dev` in this project: edit.no_game.

## Change it and see it

While `sausage dev` plays the scene, every change of `sausage guide scenes` can wait until the game has it:

  sausage edit batch yard --file changes.json --base-rev REV --look after.png --frame affected
  sausage edit move yard box --at 0,0,1 --base-rev REV --wait

- --look makes a picture of the game with the change in it. --frame affected puts all into it that the change made, moved or altered. When nothing of that is left, as after a delete, or when it is more than 200 things, that is the whole scene. --frame takes paths too, with commas between them, and without it you get the game's own picture. --wait makes no picture.
- The file is written first, and stays written whatever the game says. With --json, receipt says how far the change came: committed (it is in the file), cooked, applied (the game has the scene in just the state of doc_rev, shows it, and had no problem with it) and captured (the picture is of that). tick and build are those of the game when it answered, and game_problems is what it could not take.
- The exit code is 0 when the game showed it, 4 when the change was made and the game did not show it, and 1 when nothing was changed. After a 4, do not send the change again. A warning says why: edit.superseded (somebody changed the scene once more before the game had it, so the game and the picture are at a later state), edit.old_game (the game cannot take the newest files), edit.game_problems, or edit.waiting and edit.withdrawn (it took longer than --timeout).
- When no game can show it (edit.no_game, edit.no_binding), nothing is written.
- A loose thing that play has moved stays where play has it, also when the file gives it another place. affected has the place in the file.

## Change it by hand: the two panels

F4 in the window of `sausage dev` holds the game and lays two panels beside its picture, and `sausage editor` starts with them. After a click on a panel the arrows and Enter are its own, until you click the picture again; what is typed goes to the box that you click. What they change goes the way of the commands above: the same checks, the same file, the same undo. What is selected in the picture is selected in both panels, and the other way round.

- At the left are all things, as a tree by their paths. Behind each is its blueprint, the file of a whole scene in the scene, or (runtime) for what only the game has. The + and - fold, a click selects, and one more click brings the camera there. Ctrl selects several. Search takes words of the path, the tags, the files and the kind, and all of them have to be there.
- At the right is what the last selected thing is made of: each value with who says it, this level, a scene, a blueprint, $name for a parameter, or default. The bar is blue for this level, violet for a scene in it and green for a blueprint. Under the list are the files that say something about the value, the strongest last.
- Over the list is where a change goes. For a thing out of another scene there are two: this level, for this one alone, or its own file, with how many things here change with it. When a stronger file says the value too, it says so before you change it.
- Type as short as you like: 4, 1 0 2.5, night, cover, #ff8800, yes. What a file has is right as well. Enter sends it, Escape gives it up. What cannot be right stays in its box with the reason and what to write, and nothing is written. What is not sent yet outlives a reload.
- x takes back what the file above says of a value, or of a whole facet, so it is again as the next one says. The last row takes any field that has no row: light.range = 4, or the name of a facet alone.
- A whole scene in the scene has the three rows that `sausage edit move` can change: at, turn and scale. When another scene has put it there, its own file is that scene's, so the change is in each place where that scene is used, and the panel says how many those are here.
- Facets, the fields of your [data] and the parameters of a blueprint come of what the files can say, so a new one is there at once.

## What the game needs for it

Only the game knows how it draws. It says so in a package of its own, editor/, which never ships: `sausage build` refuses a program with it. Add the line editor = "editor" under [targets] in sausage.toml, "editor" to the members in workspace.blood, and Deps on core, edit, platform, scene and game in editor/package.blood, which also has the line caps: [], as `sausage dev` reloads it. Without all this a look is refused with edit.no_binding, and everything else goes on as it is. editor/src/main.blood has two functions, and `s` is only to be read:

  pub fn view(s: game.GameState, show: game.GameShow) -> edit.SceneSnapshot {
      edit.SceneSnapshot {
          scene_asset: "levels/house.scene.toml", entries: s.level.entries.clone(), worlds: [s.world_of(i) for i in 0..s.level.entries.len()],
          runtime_keys: [scene.InstanceKey.of(game.WATCHER)], problems: show.problems.clone(),
      }
  }

  pub fn draw(s: game.GameState, mut show: game.GameShow, view: core.Rect, cam: platform.Camera, lines: [platform.DebugLine]) needs { platform.Render } {
      game.draw_scene(s, mut show, view, cam, lines)
  }

- entries are the scene as the game read it, worlds is where each of them is now, runtime_keys are things that the game has put in itself, and problems is what it could not take: a change of the scene counts as applied only while there are none. Leave out what you do not have.
- draw calls render_frame once, with one viewport that has this camera, and with these lines. Usually that is the game's own draw, cut in two: draw(s, mut show, view) calls draw_scene(s, mut show, view, its own camera, its own lines).
- A game without a show has neither `show`.
- `sausage dev` builds it with the game, so an edit of it counts at once. A trap in it is told, and the game goes on where it was.
- examples/sandbox_scene has all of it.
- What the game draws has to be there after on_reload. While the editor is open no tick comes, so what only `tick` makes, such as a pose, is missing after a change until the game goes on.

## In the window: F4 and the handles

`sausage editor` is `sausage dev` with the editor open, and F4 in the game's window opens and shuts it. It is about the scene that the game shows. While it is open the game stands still: it has no ticks, F5 to F10 do nothing, `sausage request` and `sausage loop` are refused with edit.is_open, and no key that you press is for the game. While the game is online it does not open (edit.online_unsupported). It is for a mouse and a keyboard.

- A click takes what is under the mouse: the whole thing first, then the part that was hit, and then what is behind. With Ctrl or Shift it takes one more, or lets one go. A marker, a light, a figure with bones and all else without a mesh is taken by its dot.
- Pull an arrow to go along one axis, a square for two, and a ring to turn around one. Outlines show where it will be, and nothing moves before the button is up. Then it is one change, made as `sausage edit` makes it, with an undo of its own. Escape drops it, and so does a change that somebody else makes meanwhile.
- W is for moving and E for turning. X changes between the axes of the world and those of the thing. G takes the steps off and on, [ and ] make them smaller and larger, and while Ctrl is held it is the other way round.
- P goes from a part to the thing, and on to the scene that it is in: so a room is moved with all that is in it.
- F goes to what is selected, or to where the whole scene is seen. Hold the right button to look around, and fly with W, A, S, D, E and Q, faster with Shift or the wheel. Hold the middle button to go around, with Shift to go sideways. The wheel goes nearer.
- Ctrl+D copies, Delete deletes and Shift+Delete also what is on it. Ctrl+Z takes back what was changed in this window, and Ctrl+Y makes it again. Tab hides the panels. In a panel the arrows and Enter are its own.
- When a change stops the game, the window says so, and Ctrl+Z takes that change back whoever made it. The game goes on from its last checkpoint. From a terminal it is `sausage edit undo --tx last`.
- A trap in the editor's code shuts it, and the game goes on from where it was.
