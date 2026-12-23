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

The first and third seat are blue. A fast ball knocks you over, and so does somebody who boosts into you. Yellow pads fill the tank, the big ones all of it. After three minutes the better side wins; a draw goes on until the next goal.

## Where things are
- `sim/`: the rules, the arena, the bots, and how a player holds itself. `sim/src/arena.blood` is all there is to the field, for physics and for the picture.
- `game/src/body.blood`: the forces. A player is a ragdoll that is held up at the pelvis and turned upright. When it is knocked over, those forces stop for a while.
- `assets/player.rig.toml`: the player's body. Try a bigger head while `sausage dev` runs.
- `tools/make_sounds.py` made the sounds. Any other `.wav` or `.ogg` by the same name will do.
- `blood run dev --release`: bots play whole matches in seconds, and a line for each says how it went.
