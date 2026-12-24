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

Options go to `options.toml` in this machine's folder for settings, and the career to its folder for saves. Two arguments change that for once: `ragball --opt game.minutes=1`, and `--save-dir FOLDER` for the saves alone. `ragball --smoke 260` plays without a window, reports, and saves the last picture.

## Where things are
- `sim/`: the rules, the arena, the bots, and how a player holds itself. `sim/src/arena.blood` is all there is to the field, for physics and for the picture.
- `game/src/body.blood`: the forces. A player is a ragdoll that is held up at the pelvis and turned upright. When it is knocked over, those forces stop for a while.
- `game/src/show.blood`: everything that is only seen, heard or felt: effects, camera, words, crowd. The rules never read it.
- `shell/`: around a match. Seats, menus, options, the career, and what the window does.
- `assets/fx/`: what happens at a kick, a goal and so on, as text. They name the particles in `assets/vfx/`, the sounds in `assets/sfx/`, and the rumble. `assets/cam/` has the cameras, and `assets/look/` the shadows, the fog and the colors of each arena. Try them while `sausage dev` runs.
- `assets/player.rig.toml` defines the collision bodies and joints. `game/src/people.blood` maps them to a human skeleton and builds the fans. `game/src/uniform.blood` makes the jumpsuit, inflatable pads and wrestling headgear.
- `tools/make_sounds.ts` made the sounds, and `tools/make_pictures.ts` what is behind the stands. Any other file by the same name will do. The big letters are Lato, made with `sausage font` (`licenses/Lato-OFL.txt`).
- `sausage x --release balance`: bots play whole matches in seconds. A line for each says how it went, and the last whether one side has better chances. `--matches N`, `--seconds N`, `--idle` and seeds choose what is played; it is in `dev/balance/`.
- `sausage x --release shots FOLDER`: pictures of every arena, a goal and the menus, without a window.
