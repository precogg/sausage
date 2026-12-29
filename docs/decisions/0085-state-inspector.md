# ADR 0085: The State of the Running Game, by Path (F10, `sausage dvr state`, `dvr diff`)

- **Date:** 2026-12-25
- **Status:** Accepted
- **Extends:** [ADR 0020](0020-live-timeline-and-rolling-dvr.md) (the timeline and the DVR), [ADR 0084](0084-headless-replay.md) (states compared by field)
- **Amended by:** [ADR 0107](0107-dev-deck.md) (the F10 panel becomes a part of the deck)

## Context

`sausage dev` keeps the last 30 seconds and can stand still at any tick of them. It showed the picture of that tick, and what the game had told of it. The state itself was in `.sausage/dev/state.json`, in one line, for the newest tick only. "What is `actors[3].pos.x` now?" and "what did this one tick change?" had no answer without a line of code in the game.

## Decision

### 1. F10 opens a panel with the state as a tree

It is at the right edge of the runner's window, over the game, and ends where the timeline begins.

- **The tree** has the names of the fields. A click on a part folds or unfolds it. A part that is folded shows its size and how its value begins.
- **The search** takes words, which all have to be in the path: `[1 pos.x`. A click on the field begins it, Escape empties and then leaves it. While somebody types, the game does not see the keyboard.
- **A star before a row watches its path.** Watched paths stay on top, also while the tree is scrolled or searched.
- **Large states.** Only the rows in sight are made. The last line says which these are and how many there are, and the wheel goes on. A search stops counting after 200,000 values and then says "or more".
- It only reads. To change the state is for `sausage request`, in the game's own words ([ADR 0057](0057-dev-request-and-reply.md)).

### 2. While the game stands still, it shows what differs from the tick before

The list `CHANGED` has the fields that differ, each with both values, in the notation of `sausage tape diff`. The comparison is `observe.diff_states`; there is no second one. In the tree and among the watched paths, what differs is gold.

**The reference is the tick before**, not the tick at which scrubbing began. It answers what a person steps through ticks for: what did this one do? It means the same at every tick, however one got there. It is also what `sausage dvr diff` takes without arguments. The tick at which scrubbing began is often seconds away, and nearly every field that moves differs from it. Whoever wants another reference clicks `[compare with this]`, which keeps the tick that is shown, and goes elsewhere on the timeline. `[tick before]` ends that, and so does letting the game go on.

While the game plays there is no comparison: every field that moves would be in it.

### 3. For agents: two more words of `sausage dvr`

```
sausage dvr state [PATH] [--at TICK] [--find WORDS] [--depth N] [--most N]
sausage dvr diff [FROM [TO]] [--last SECONDS] [--find WORDS] [--most N]
```

`dvr` is the verb for what the running game keeps of its past. `request` carries the game's own words, which the engine does not read, and `look` gives a picture. So this is neither of those.

- Without `--at` it is the tick that is shown now. Without ticks, `diff` compares that one with the one before it.
- For people there is a line for each value, 200 at most, and what was left out is said. A path to one value prints that value alone. With `--json` the value is whole and as the game wrote it, so a `u64` keeps its digits.
- **Paths are taken as they are meant:** `actors[3].pos`, `actors.3.pos`, `.actors[3]`, `state.actors[3]`, and other upper and lower case where only one field fits.
- A path that is not there is refused with `state.no_field`, `state.no_element` or `state.bad_path`, a tick that is not kept with `dvr.out_of_range`. Where one near it is there, `did_you_mean` has it.
- **Exit codes:** 0 also when fields differ, unlike `tape diff`. Two takes should be the same, and two ticks of a game that plays are not. 1 is a refusal, 2 wrong words, 4 no answer in time.
- The runner writes the states to files in `.sausage/dev/answers`, as one can be larger than a line should be. Paths, search and comparison are done by the CLI, with the functions of `packages/observe` that the panel uses.

### 4. Looking leaves no trace

The DVR has a state every 60 ticks. The state after another tick has to be run again. For that the runner takes a checkpoint of now, goes back, runs up to the tick, and puts the checkpoint back, all between two frames. The game goes on as if nothing had been: the tests compare the state, the physics, the mixer, what is loaded, the instance of the game and the number of checkpoints before and after, and a loop still ends where its recording did.

Where that is not possible, it is refused with `dvr.not_repeatable`, which names the nearest tick whose state is at hand:

- other code played that tick, before the last reload,
- the game has loaded assets since then, or keeps so many that it would start as a new instance. That runs `on_reload` ([ADR 0071](0071-each-load-its-own-across-reloads.md)), which may change the state,
- a tick on the way heard something over a link that the game did not keep. Run again without it, it would go another way. A session of `netcode` keeps all that it hears, so its ticks are read with guests connected. Until [ADR 0086](0086-online-play-under-sausage-dev.md) made the sockets silent in ticks that run again, any open connection was a reason, and it still is for a module that does not ask how a tick runs.

After a trap, only checkpoints can be read (`dvr.game_stopped`). When the timeline goes through the tick before the one it stops at, the panel takes that state on the way, and nothing runs twice.

### 5. What it costs

Closed: one comparison of a bool in a frame. No state is asked for, and none is kept.

Open, it looks at the state ten times a second at most. After a look it waits at least 20 times as long as the look took, so it has a twentieth of the time at most, however large the state is. The frames in between only draw the rows again.

Measured headless at 1280 x 720 on one machine (NVIDIA, Linux, development build), 240 frames each:

| State | Closed: overlay in a frame | Open: mean | Open: a frame with a look (p95) | Longest look standing still |
|---|---|---|---|---|
| 600 actors, 50 KB of JSON | 1 µs | 62 µs | 0.35 ms | 1.8 ms |
| 6,000 actors, 0.5 MB | 1 µs | 323 µs | 2.2 ms | 7.2 ms |

The game's own tick took the same time open and closed. The last column has the ticks that ran again, and the comparison; it comes once for each tick that is shown.

The time is part of `ui_overlay` in the channel `render` (F9). `state_panel` in `.sausage/dev/state.json` has the size of the state, the rows, the looks, and how long the last and the longest took.

### 6. Only for development

The panel is in `packages/runner`, the words in `packages/cli`, and neither links into a game that ships. `packages/observe` has what both use, as pure functions over text: `state_rows`, `state_at` and `path_has`.

## Rejected

- **To edit values in the panel.** The engine does not know which states are possible. A request does, and it is kept by a replay.
- **A `sausage inspect` of its own.** It would need the same ticks, refusals and answers as `dvr`.
- **To keep the state of every tick.** 30 seconds of 0.5 MB are 900 MB, for ticks that nobody looks at.
- **A tree of typed values from the game.** The glue would need a second description of the state beside the JSON that checkpoints and takes have.
- **The panel in `sausage look`.** An agent's picture is of the game alone, as with the other panels. The agent has the state as JSON.

## Limits

- The state is what the game's `std.json` writes. Fields that it leaves out are not there.
- The keys for the search are read as unshifted ASCII, with `_` from shift and `-`. The search does not mind upper and lower case, so that is enough for a path.
- A window under about 40 letters in width has no panel.
- In a tick that is shown right after new code was loaded, the panel says that it cannot compare with what the old code did.
