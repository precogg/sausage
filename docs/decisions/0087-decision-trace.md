# ADR 0087: Who Chose What, and Why (`observe.decide`, `dvr timeline`, `--at`)

- **Date:** 2026-12-25
- **Status:** Accepted
- **Extends:** [ADR 0042](0042-game-dev-commands-and-domain-tape-records.md) (`observe.event`), [ADR 0020](0020-live-timeline-and-rolling-dvr.md) (the timeline)
- **Builds on:** [ADR 0078](0078-a-state-machine-and-a-grid-for-neighbours.md) (`time.Machine`), [ADR 0084](0084-headless-replay.md) (takes compared), [ADR 0085](0085-state-inspector.md) (`sausage dvr`)

## Context

"Why did actor 7 do that at tick 412?" had half an answer. `observe.event("ai", 7u32, "state=pursue target=4")` already brings a line of text from a tick to the F8 timeline, to `timeline.jsonl` and to a shipped `FlightRecorder`'s door, without heap, bounded and counted. `sausage tape timeline --tag ai --actor 7` finds it, and `TimelineIndex.latest` finds the last one before a tick.

What was missing:

- **A form.** Each game wrote its own `state=... target=...`, so no tool could say what was chosen, about whom, or why. To put a name and a number into the text took `"${...}"`, which uses the heap, and does so when nobody listens too.
- **What is in force.** A decision is told once and then stands. The tools showed what was told *in* some ticks. A take that began later did not have it at all.
- **The running game.** Its past could be read only by saving a take.

## Decision

### 1. A typed layer over `observe.event`, and no second channel

```blood
if a.mode.go(.Pursue) {
    observe.decide(observe.Decision { actor: 7u32, choice: "pursue", reason: "it is nearest", target: .Some(4u32) })
}
```

A decision **is** an event with the tag `decision` and a detail of a fixed form: `chose=pursue part=legs about=4 why=it is nearest`. So the ring, the limits, the filters, the row `ev/tick`, the files and the flight recorder's rule are those of events, and there is one of each. Takes from before are read as ever, and an older reader sees a decision as an event with readable text.

- `part` is for an actor in which several things decide, each for itself, such as its legs and its aim. Without it the last of one would hide the other.
- **It is told in the tick it is made, and then not again.** It is in force until the same part of the same actor decides again. An actor that is gone says so with a last decision, if that matters.
- `Decision.of(record)` reads one back, for tools and for games that play takes.

### 2. How a machine in Ring 0 reaches it

`time.Machine` has no capabilities, and gets none. It already returns what is needed, so whoever may speak tells of it:

- **Code with `platform.Telemetry`** asks `go`, which is true only for a change (above).
- **Rules in Ring 0** keep the machine in the state and say nothing. After them, the game's Ring 1 part looks at each `changed()` and tells. The reason is a function of the state, from `current`, `previous` and what the actor knows, so it can be tested with the rules. Nothing is stored for the trace.

What a variant holds is part of the state (ADR 0078), so `Come { to: 1 }` after `Come { to: 0 }` is a change, and is told with its new target.

`examples/fireflies` does the second. The games of `sausage new` have a function `trace` in `show.blood` that `tick` calls last. There it tells of the page the game is on, and it is the place for more.

A machine must be ticked also in ticks in which no time passes, or `changed` stays true and the same decision is told again in each.

### 3. What it was chosen among

```blood
observe.decide_among(d, [observe.Scored { choice: "pursue", score: 0.9f32 }, observe.Scored { choice: "hold", score: 0.42f32 }])
```

The scores may come in any order, with the choice itself. The best eight are told, best first, as far as there is room beside the reason, and then how many more there were. They have three decimals. A score that is no number is counted as left out. Of equals the first given comes first, so the same input gives the same line.

### 4. Reading

One set of words, for a take and for the running game:

```
sausage dvr timeline  [--actor 7] [--at 412] [--tag decision] [--kind K] [--from TICK] [--to TICK] [--last SECONDS] [--most N]
sausage tape timeline TAKE [--actor 7] [--at 412] ...
```

```
in force after tick 412
  398  event:decision@7 chose pursue about 4: it is nearest (pursue 0.9, hold 0.42), 14 ticks before
```

- **`--at` is new:** what holds after a tick, whenever it began. That is the last decision of each part of each actor, and the windows and clocks that `going_on` knew before.
- `--json` is one array of records, as it was. A decision also has `decision`, with its fields apart, and `problem` when something is wrong with it.
- **A take begins with the decisions in force before it,** each with its own tick, as it does with open windows.
- `sausage dvr timeline` runs no tick again. It also answers after a trap, and where `dvr state` is refused.
- **F8:** while the game stands still, a third box beside the costs and the events lists what is in force at that tick, whoever decided last first.
- **`sausage tape diff` and `sausage loop run`** name the first decision that differs, beside the first field. It is cheap, as both timelines are there, and it often is the cause: a changed distance in `fireflies` gave `round.flies[6].pos.x`, and `actor 106 chose nothing → chose shy about 1: somebody came near`. It never makes two takes differ by itself. Another reason or score is no other decision.

### 5. Mistakes

A trace must not stop a game, so `decide` cannot fail, and it uses no heap to complain. What is wrong is in the record, and whoever reads it gets a `core.Diagnostic`: `observe.no_choice`, or `observe.decision_too_long` with the number of bytes that did not fit. Any character may be in a name. Blanks around it go. A decision without a reason is accepted.

## Bounds and costs

A line has 256 bytes. A choice has 40, a part 24, and a reason at least 130 (100 beside scores); more is cut between two characters. A tick has room for 96 events and decisions together, and the DVR for 32 for each tick that it keeps.

Medians of 2,000 ticks with 22 decisions each, on one machine (Linux), for one decision:

| | Nobody listens | `sausage dev` listens | `observe.Flight` |
|---|---|---|---|
| `decide`, release build | 5 ns | 56 ns | 63 ns |
| `decide_among` with 3 scores, release build | 8 ns | 113 ns | 121 ns |
| `decide`, development build | 23 ns | 0.9 µs | 0.6 µs |
| `event` with the same text, release build | 1 ns | 46 ns | 31 ns |

To find what is in force for 200 actors among 57,600 events takes 0.4 ms, and 3 ms in a development build. F8 does it once for each tick that is shown.

It changes no state and is told once: a tick that is replayed by the DVR tells nothing. In a shipped game it goes nowhere with `platform.TelemetryNoop`, and `observe.Flight` leaves it out as it does all events.

## Rejected

- **A `TimelineKind.Decision`, or a channel of its own.** It would need its own ring, limits, filters and row, and older tools could not read the file.
- **A machine that reports by itself,** by a callback or a list of its changes. The first gives Ring 0 a need, and the second is state that crosses reloads and rewinds, for a reader that is not there in the shipped game.
- **Decisions as `world.Events`.** Those are for facts that the game acts on. A game may do so on its way out of `sim/`.
- **A diagnostic in the tick,** as a failure or a log. The first puts a `?` into every AI, and the second uses the heap.
- **Telling what stands in every tick.** 200 actors would fill a tick's 96 lines, and the tick of the change would be lost.

## Limits

- Names from the code cost no heap. A reason with a number in it, `"near by ${d}"`, does, also when nobody listens. Numbers belong into the scores.
- The oldest events are pushed out by newer ones. In a game with dozens of events in each tick, a decision from before that may be gone. `--at` then says up to which tick events were lost.
- More than 96 actors that decide in one tick, such as the first, lose the rest until they decide again. The timeline has a mark that counts them.
- A pass of a loop begins without the decisions from before it in its own trace, so only those made in its ticks are compared.

## Checks

`packages/observe/src/decision_tests.blood`, with `@budget(max_heap_allocs: 0)`; the strip, the ring and the command in `packages/runner`; the words in `packages/cli`; `examples/fireflies`, whose test compares each firefly's last decision with its mood; and `blood run examples/dev_proof -- --state` for a running game and a take of it.
