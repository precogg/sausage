# Ragball

Ragdolls with jetpacks push a ball almost as big as they are into the other side's goal, and get flattened by it. Two against two, for one to four people on one screen; bots play for whoever is missing.

```sh
cd games/ragball
../../build/sausage run      # or `dev`, to change it while it plays
```

| | Keyboard | Pad |
|---|---|---|
| Run | WASD or arrows | left stick |
| Jump; hold it for the jetpack | space | A |
| Boost: fast on the ground, a cape in the air | shift | RT, RB or B |
| Flop | F | X |
| Stop: options, career, new match | Escape | Start |

The first and third seat are blue. A fast ball knocks you over, and so does somebody who boosts into you. Yellow pads fill the tank, the big ones all of it. After three minutes the better side wins; a draw goes on until the next goal. Then everybody moves on to the next arena:

- **Meadow Park**: grass, and nothing odd about it.
- **Neon Heights**: the walls and the ball bounce more.
- **Frostbite Bowl**: ice, so nobody stops where they meant to.

Whoever presses something plays; a bot had the seat until then. A pad that is unplugged stops the match until it is back.

Options go to `options.toml` in this machine's folder for settings, and the career to its folder for saves. Two arguments change that for once: `ragball --opt game.minutes=1`, and `--save-dir FOLDER` for the saves alone. A second copy that uses the same saves warns its player, unless it is started with `--allow-second-copy`. `ragball --smoke 260` plays without a window, reports, and saves the last picture.

## Art sessions

From this folder, run `../../build/sausage editor`. It starts at Meadow Park with the match paused. Press **F4** to play or pause for editing. The editor follows the current match into Neon Heights and Frostbite Bowl.

- Select `clubhouse` and press **F** to frame the pavilion. Hold the right mouse button and fly with WASD and E/Q. Tab hides the panels.
- Use **W** to move a selected prop and **E** to turn it. Releasing the handle writes the change to the scene. Ctrl+Z undoes it.
- The ball and both goals follow the match. You can frame them and inspect their geometry. The surrounding trees, buildings, pennants, canopies and planters are editable.
- The three layouts live in `assets/venue/*.scene.toml`. Their blueprints in `assets/models/` point at vertex-colored GLBs. The game draws these as static scenery. The pitch, boards, pads and match physics still come from the game.

From another terminal in this folder, take a picture without moving the editor camera. The query and shots commands also work with the game closed. The --art option saves a wide shot, a pitch-level view and a ball close-up for every venue.

```sh
../../build/sausage edit look build/ball.png --frame match_ball
../../build/sausage edit look build/park.png --cam 12,8,24,0,3,-5 --fov 55
../../build/sausage edit look build/tree.png --frame west_gate --overlays bounds,labels
../../build/sausage edit query venue/meadow
../../build/sausage x --release shots build/art --art
```

### Rebuild art with Baku

The checked-in models work without Blender. To change a model, edit its Baku recipe under `tools/models/` and run Bun with `ba` on PATH. A recipe rebuild replaces its outputs, so keep hand-made alternatives under separate names.

```sh
bun tools/make_models.ts --review ball
bun tools/make_models.ts kit grove
bun tools/make_models.ts --review
../../build/sausage cook
```

| Recipe | Assets |
|---|---|
| ball | Unit-radius match ball with 32 curved panels. The game scales it to the collision radius. |
| kit | Goals, four boards, boost pad, charge token, jetpack, flower bed, flags and canopy |
| grove | Elm and ash |
| stand | Meadow Park clock pavilion |
| night | Broadcast tower and ORBIT monorail station |
| winter | Lodge and snow-covered pine |

Baku saves Blender sources and optional review sheets in `build/<recipe>/`. Bun stages GLBs there and publishes only changed models to `assets/models/`. A running editor cooks the changes automatically. For a new prop, export in metres with +Y up, +Z forward and linear colors in COLOR_0. Put its origin at ground level. Copy a mesh blueprint and place it in a scene. Neon Heights treats bright vertex colors as lights.

## Where things are
- `sim/`: the rules, the arena, the bots, and how a player holds itself. `sim/src/arena.blood` defines the playing dimensions, colliders, team colors and venue lights.
- `game/src/body.blood`: the forces. A player is a ragdoll that is held up at the pelvis and turned upright. When it is knocked over, those forces stop for a while.
- `game/src/show.blood`: everything that is only seen, heard or felt: effects, camera, words, crowd. The rules never read it.
- `shell/`: around a match. Seats, menus, options, the career, and what the window does.
- `assets/fx/`: what happens at a kick, a goal and so on, as text. They name the particles in `assets/vfx/`, the sounds in `assets/sfx/`, and the rumble. `assets/cam/` has the cameras, and `assets/look/` the shadows, the fog and the colors of each arena. Try them while `sausage dev` runs.
- `assets/player.rig.toml` defines the collision bodies and joints. `game/src/people.blood` maps them to a human skeleton and builds the fans. `game/src/uniform.blood` makes the jumpsuit, inflatable pads and wrestling headgear.
- `tools/make_sounds.ts` made the sounds, and `tools/make_pictures.ts` what is behind the stands. Any other file by the same name will do. The big letters are Lato, made with `sausage font` (`licenses/Lato-OFL.txt`).
- `sausage x --release balance`: bots play whole matches in seconds. A line for each says how it went, and the last whether one side has better chances. `--matches N`, `--seconds N`, `--idle` and seeds choose what is played; it is in `dev/balance/`.
- `sausage x --release shots FOLDER`: pictures of every arena, a goal and the menus, without a window.
