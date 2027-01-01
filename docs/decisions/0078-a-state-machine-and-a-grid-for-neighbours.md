# ADR 0078: A State Machine and a Grid for Neighbours (`time.Machine`, `world.SpatialGrid2D`)

- **Date:** 2026-12-25
- **Status:** Accepted
- **Builds on:** [ADR 0005](0005-hot-reload-seam-as-built.md), [ADR 0018](0018-unified-time-timelines-and-feel.md), [ADR 0019](0019-areas-and-triggers.md)

## Context

Games write two more things by hand, each time a little differently: a set of flags with "since when" and "was it so a tick ago", and a loop over everybody to find who is near. Both are small and easy to get subtly wrong.

## `time.Machine<S>`

It is in `time` and not in `world`, as its age is a `SimTime` of a clock, and `time` depends on `world`.

```blood
mode: time.Machine<Mode> = time.Machine { current: .Idle, previous: .Idle }   // in the state
a.mode.tick(clocks.step_of(.WORLD))                                           // start of each tick
if a.mode.current == .Windup && a.mode.age.subticks >= WINDUP.subticks { a.mode.go(.Strike) }
if a.mode.entered(.Strike) { s.events.emit(.Struck { who }) }
if a.mode.exited(.Windup) { a.glow = 0.0f32 }
```

- **`go` changes it at once.** Edges are true from there to the next `tick`. Code that ran earlier in the same tick does not see them; it needs an event ([ADR 0077](0077-events-that-every-reader-hears-once.md)).
- **One `tick` is one tick, also in a hitstop:** the edge ends, and `age` waits with the clock.
- **`go` to the same state does nothing** and returns false, so it may be said in every tick. `restart` begins the state anew: `entered` and `exited` are both true for it, and the age is 0. What a variant holds is part of the state.
- **Two changes in one tick, A to B to C, are one from A to C.** B is neither entered nor exited: nobody could have done what entering B asks for, so nobody should undo it. `hops` is 2. From A to B and back, A is both exited and entered.
- **The start is no edge.**
- **It has no default,** so its owner says where it starts. A reload that finds a state that no longer exists puts that one machine back there. For this it implements `core.HotState` by hand.

Rejected: tables of allowed changes and callbacks (a framework; an `if` says it), changes that wait for the next tick (each decision would come a tick late), and a list of all changes in a tick (that is what events are for).

## `world.SpatialGrid2D`

```blood
grid.clear()
for a in actors { grid.add(a.id, a.at)? }              // or grid.rebuild(points)? by index
grid.build()
grid.within(center, 6.0f32, mut near)?                 // Vec<Near>, the caller's
grid.nearest(center, 3, mut near)?
```

- **A sorted list, not a hash.** Points are sorted by the row and column of their cell, and a query finds each row by halving. No two cells share a bucket, the world has no edge, and a query visits only cells that have somebody, so a huge radius or a far-off point costs no more than looking at everybody.
- **Answers are in order of distance, then of `id`.** Distances are compared in `f64`. The edge of the circle is inside. The answer does not depend on the order in which points came.
- **What is not finite is refused** with `world.bad_position`. `add` leaves it out. `rebuild` puts all others in, and its failure names the first bad one. A bad centre, radius or cell size is refused too, as is a question before `build`. An infinite radius is everybody.
- **It need not be in the state,** as it is made from the positions. It derives the state traits for a simulation with no other place to keep the memory; `clear` it at the end of the tick, and a checkpoint has nothing of it.
- **No memory after `new`,** if `near` has room for the answer.

Finding the 4 nearest of every point, with the points added and sorted (release build, medians of one run on a shared machine):

| Points | Grid | Everybody asks everybody |
|---|---|---|
| 22 | 1.7 µs | 0.9 µs |
| 200 | 22 µs | 24 µs |
| 2000 | 0.65 ms | 2.3 ms |

So below about 200 points the grid saves no time. What it gives there is the order and the checks.

Rejected: a hash of cells (buckets shared by cells need a second check, and a large radius visits empty cells), a fixed rectangle of cells (somebody always leaves it), keeping the grid between ticks and moving points in it (more state to go wrong), and a filter in the query (a closure cannot pass on failures; use a grid for each group, or ask for more).
