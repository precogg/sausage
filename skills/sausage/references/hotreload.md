# Live Reload: sausage dev

Every saved edit rebuilds sim/ and game/ and swaps them into the running game. The window, GPU and physics stay, and so do sockets (`sausage guide net`).

- Same GameState: it crosses bit for bit. Changed GameState: values cross by name, and new fields get their defaults.
- The bar along the lower edge of the window, the deck, says what the game is doing, and its buttons do what the keys beside them do. F1 collapses it to a line and brings it back; F9 opens the tape under it, with the last seconds. `sausage dev --deck line|bar|open|off` begins with that. The slashes at its left end are yellow while the game is held or repeats, blue while an agent asks or says something, and red when something is wrong.
- An agent's words stand in the bar: F3 or `Show me` goes to the moment they are about, `Reply` answers. `sausage guide say`.
- The deck lies over the game, and the window and the view stay as large as they are. What it covers is in platform.Host.facts().safe_insets.bottom, in pixels, as the edges of a television are: read it in draw and keep text and buttons above it. It is 0 in the game that ships on a desktop. Do not read it in a tick: a recording would not repeat on another machine.
- `Build failed`: the last edit did not build or load, and the game goes on without it. `Crashed`: the game trapped; fix the code, and it goes on from the last checkpoint, about a second back. A trap is undone as new code is taken: on_reload runs on the last good state, in a new show, and what it does to the state stays. The seconds before the trap are kept as a take in .sausage/dev/crashes; see `sausage guide dvr`.
- hot.other_blood: workspace.blood names another Blood than when `sausage dev` started. End it and start it again.
- GameState needs @derive(std.Json, core.HotState), a default for every field, and no fixed-size arrays.
- on_reload runs after every reload. Load assets there, always all of them: a new build that asks for the same gets the same ids, and nothing is loaded again; nor is what its ticks load again. Each load is its own, as in the shipped game: two loads of one picture are two, and releasing or replacing one leaves the other. One you replaced is loaded anew by the next build. An id kept in GameState across a reload and not asked for again counts as free, so ask again for every asset id you keep: also after a trap, the state has the ids that on_reload just got. A build that fails to take over changes nothing the running one has. Going back, in the timeline or a loop, hands nothing out twice: what later ticks loaded stays, and is loaded anew, until it passes a limit, and the next going back runs on_reload in a new show, which frees it.
- F4 opens the game's editor in its window, where it has one, and the game stands still meanwhile: `sausage guide edit`.
- To see what an edit changes, repeat a moment: F5 records, F5 again repeats it, F5 stops. `sausage loop record|play|stop` does it from another terminal, and `sausage loop wait` tells how the moment ends under your newest edit. Every reload starts the repeat again from the same state with the same input. While F8 holds the game that waits until it goes on, and `sausage loop wait` answers loop.held at once. The deck says `Recording` or `Looping`, and how far it is.
- Event loop: the recording started, repeats or stopped; with `deferred` true it starts again when the held game goes on. Event looped: a pass ended; `end` is the state there, left out when a later pass has `same` true. Event asked: how the player answered `sausage ask`. `same` is null for the first pass after an edit; false means the game reads something outside its state, such as a clock.
- .sausage/dev/state.json has the live state, and in memory what is kept for the next build: loaded, held, free for the next load, and undone, what ticks that the game went back from loaded. --jsonl prints events, one per line: building, build_failed, watching, started, reloaded, trap, loop, looped, asked, dvr.saved, diagnostic, failed, stopping, closed.
- `sausage dev --stop` from another terminal ends the `sausage dev` of the project you are in, as closing its window does. Do not use pkill: it ends those of other projects too. One that does not answer in 30 s (--timeout SECONDS), as it builds or is stuck, is named with its process and exit code 4; --force ends that too.
- A saved file in assets/ is in the game at once, without a build; see `sausage guide assets`. Events: assets, cook_failed and cook_warning. With --mods FOLDER so is a mod that is packed there; see `sausage guide mods`. --simulate-missing PACK plays without an optional pack; see `sausage guide delivery`.

Effects are not state: fx.Player, fx.Stage, vfx.World and sfx.Bank go in a show. Write show = "game.Show" under [targets] in sausage.toml, and in game/ (with { name: "fx" } among its deps):

  pub struct Show { pub player: fx.Player = fx.Player.new(), pub stage: fx.Stage = fx.Stage.new(1u64) }
  pub fn on_reload(mut s: sim.GameState, mut show: Show) ...
  pub fn tick(mut s: sim.GameState, mut show: Show, input: platform.InputFrame) ...
  pub fn draw(s: sim.GameState, mut show: Show, view: core.Rect) ...
  pub fn on_rewind(s: sim.GameState, mut show: Show) needs { platform.Audio, platform.Haptics } { show.player.clear(mut show.stage) }

- The show is in no checkpoint. Every on_reload gets a new one and fills it: after new code, a saved asset that only on_reload can take, after a trap, and where a loop or the timeline starts from what other code saved.
- on_rewind runs when the state went to another moment in the same show: in the timeline, and at each start of a loop. Past the limit of what going back keeps, a loop starts in a new show, which gets on_reload instead.
- Copy nothing from the show into the state, or the passes of a loop differ. Move effects on in tick: draw may run many times for one tick.
- app/ and tests/ make a Show {} beside the state and pass it on.
- A game made with `sausage new` has all of this in place: `sausage guide spine`.
