# ADR 0077: Events That Every Reader Hears Once (`world.Events`)

- **Date:** 2026-12-25
- **Status:** Accepted
- **Builds on:** [ADR 0005](0005-hot-reload-seam-as-built.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0043](0043-show-and-data-assets.md)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (a fact is a `core.HotState` and no longer a `bind.Pack`; the hashes are the same)

## Context

Sound, effects, a HUD and a tape all want to know what happened in a tick. Without a shared list, each keeps a copy of the last tick and compares, and each comparison misses what came and went between two looks. A list that is cleared each tick loses facts for whoever reads less often. A cursor in the show is not in the checkpoint: when the DVR restores an old state, it points into the future.

## Decision

`world.Events<E>` is a ring in the game's state, and `world.EventCursor` is one reader's place in it.

```blood
s.events.begin_tick()                       // start of each tick
s.events.emit(.Landed { who, speed })       // any number of times
let news = s.events.read(mut show.ears)     // each reader, with its own cursor
for i in news.from..news.to { show.hear(s.events.at(i)) }
if news.problem("ears") is .Some(d) { }     // a core.Diagnostic, when it missed something
```

| Case | What happens |
|---|---|
| The ring is full | The newest fact replaces the oldest. `emit` never fails. |
| A reader falls behind | It gets all that is kept. `missed` in the batch is how many it did not get, and the cursor adds them up. |
| A reader joins late | `EventCursor.new()` begins with the facts of the tick of its first `read`, `Events.cursor()` with the next fact, `Events.cursor_from_oldest()` with all that is kept. |
| The state goes back, cursor in the state | It goes back too, and hears the repeat as it heard the first time. |
| The state goes back, cursor outside | Set it to `Events.cursor()` in `on_rewind`. Then it hears the repeat and nothing else. |
| The same, but `on_rewind` was forgotten | The next `read` sets `rewound`, counts it in the cursor, and gives the facts of the current tick alone. |
| A new log | As a state that went back. |
| New code, same layout | Log and cursors in the state stay. The show is new, so its cursors join. |
| New code that cannot read the old facts | The list is empty, its numbers go on, and readers are told what they missed. |

**How a cursor finds out.** Numbers alone do not do: after a rewind the log may pass the cursor's number again with other facts. So the log keeps a running hash of every fact and its tick, and the cursor has the hash of what it read. `read` reports another past when the log's tick or count is lower than the cursor's, or the hash at the cursor's place differs.

**What it cannot tell.** When the state went back, repeated exactly the same facts at the same ticks, and got as far as the cursor before anyone read, both pasts are equal bit for bit. The reader then goes on after what it has read: each fact of that past once, but no second sound for the repeat. `on_rewind` avoids this. A cursor so far behind that its place is overwritten cannot compare hashes; it is told that it `missed` facts, but not always that they were of another past.

`E` has to be `Copy` and ~~`bind.Pack`~~ `core.HotState`, since [ADR 0101](0101-hot-state-save-and-load.md); the hash is made from the ~~packed~~ saved bytes, which are the same. Nothing takes memory after `new`. A loaded state has no spare room, so call `reserve` in `on_reload`, or the list grows once more as it fills.

## Rejected

- **Two lists, for this tick and the last.** Smaller, but a reader that skips two ticks loses facts and cannot know it.
- **Callbacks.** They run in the middle of the tick, cannot be in the state, and make the order of readers matter.
- **Stopping `emit`, or growing, when full.** The slowest reader would decide what the simulation can do.
- **A number that rises with each rewind.** In the state it is restored too, and outside of it the simulation would depend on the host.
- **Only `on_rewind`.** Forgetting it would be silent.
- **`observe.event`.** That is text for the tools, and a replayed tick does not send it.
