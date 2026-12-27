# ADR 0091: Steps Up, Down, Sideways and Back (`packages/human`)

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user
- **Built:** yes
- **Extends:** [ADR 0082](0082-navigation-and-pathfinding.md) (slice 7, which named both gaps)

## Context

The gait swings the legs by a clip. That is right for a flat way straight ahead, and has nothing to say about a step: the toe caught on 0.12 m in 14 of 60 walks, and 0.15 m stopped a figure for good on stairs. A figure also moved only where it faced, so to give way it turned around first. At a door two groups turned 16 times in a run.

## Decision

### 1. Feet that are placed one by one, only where the gait does not do

`footing.blood` has a second way to move the legs. Each foot stays in the world where it stands, and the place for the next one is chosen on the real ground before it gets there: not half over an edge, never across the other leg, and one step at a time. The pelvis goes up once the upper foot stands, and down when the lower one is past the edge.

- **It begins by itself** when a change of height of 0.02 to 0.19 m that no slope explains is about a step ahead, or when the figure moves aside. It ends when both feet are level again, and blends in and out. On flat ground and slopes the old gait runs, tick for tick as before.
- **Only targets come from it:** those of the legs' motors, and how fast the body rises. The body is pushed along by the forces of the gait. Nothing is teleported.
- **What a figure does at a run:** one step below 0.13 m is taken in the stride. For anything more it slows to a walk about 1.8 m before, and runs on after it.
- `Balance.footing` says what the feet do: where each stands or is about to, the height, and the next riser with its distance.

### 2. `Steering.facing` and `Steering.turn_after`

```blood
human.Steering { direction: back, facing: ahead, turn_after: 1.5f32, ..base }
```

`direction` is where to go, and `facing` where to look meanwhile. More than about 35 degrees apart, the figure steps sideways, slantwise or back, at up to about 0.47 m/s, against 0.72 for a walk. After `turn_after` metres it turns into its way; 1000 is never. Without `facing` all is as before. It turns at once out of a run, and before a step higher than 0.05 m. A direction that is none is refused with `human.bad_direction`, and a bad distance with `human.bad_distance`. The edge guard looks along `direction`.

### 3. Steps are ground for `human_nav`, not links

`profile_of` has `max_climb: 0.155`. Measured with the same curb: 7.0 s over a link, 4.5 s as ground, and three people at once in 4.9 s instead of one after the other. A flight has no good place for a link at all. `curb_link` stays, for grids and for meshes with a smaller `max_climb`.

`steering_from_nav` sets `facing` when a figure already faces its way (`desired_facing`) and is told to go somewhere else for a moment. It turns, as before, when its way itself leads elsewhere, and when something that looks at nobody (`.Kinematic` or `.External`) comes after it, as that is faster than a step aside.

### 4. The body waits for its feet, and not the other way round

The first version had a slide on the way down, and stops at the top of a flight. It was not a slide on the knees: the contacts show that shins and hips bear nothing. The leg that stays on the upper step threw the figure up. The fall after that counted as a jump, so the legs kept still in the pose of a jump, and it slid over the next edges on its toes. That the stride of 0.36 m does not fit a tread of 0.30 m was only a small part of it. What was wrong, and what is done now:

- **The upper shoe rolls onto its tip at the edge,** and its ankle goes up to 0.18 m on, but its leg still pushed at the place where it had stood. Now that place comes along when the ankle is more than 0.06 m past it.
- **The clock of the feet waited for a foot, but the body did not.** Now the body slows down too, and never gets more than 0.10 m past the foot in front, or 0.20 m where both feet are still level before the edge. Over an edge a foot is down when it bears, and not when it should be.
- **A body that slowed down planned a shorter step,** onto the same tread beside its other foot, and that slowed it more. That was the marking of time. Now a step is planned with the speed that the figure wants. It comes down past the other foot, at most 0.44 m past it on the way down, and goes over an edge that is within reach.
- **A toe could sink onto an edge.** Now a shoe stays above an edge until its ankle (up) or its heel (down) is past it.

These rules hold where there is a step, and not on flat ground.

**Sideways and back** the hips are 2 cm lower than in the walk, and up to 2 cm lower still on the way back. With straighter legs each step back threw the body up, and slantwise that was the hop. The arms open sideways as the feet part, and swing against the legs on the way back.

## Measured

Jolt at 120 ticks a second, 60 seeds each, every other one at an angle. A stall is 0.6 s on its feet without getting on. "First" is the first version of these steps, and "now" is with section 4.

| Walk | There: old gait, first, now | Falls, stalls: old gait | First | Now |
|---|---|---|---|---|
| One step of 0.12 m | 60, 60, 60 | 0, 14 | 0, 1 | 0, 0 |
| One step of 0.15 m | 60, 60, 60 | 1, 36 | 2, 9 | 0, 1 |
| One step of 0.18 m | 9, 60, 60 | | 11, 17 | 6, 5 |
| One step of 0.21 m | 0, 0, 0 | | 9, 99 | 9, 99 |
| 5 up and 5 down, 0.09 × 0.30 m | 60, 60, 60 | 1, 3 | 0, 2 | 0, 0 |
| 5 up and 5 down, 0.12 × 0.30 m | 60, 60, 60 | 5, 78 | 0, 3 | 0, 0 |
| 5 up and 5 down, 0.15 × 0.30 m | 33, 60, 60 | 24, 193 | 1, 15 | 0, 0 |
| 5 up and 5 down, 0.12 × 0.26 m | 51, 60, 60 | 11, 154 | 6, 28 | 1, 1 |
| 5 up and 5 down, 0.12 × 0.40 m | | | 2, 5 | 0, 0 |
| Run at 5 of 0.12 × 0.30 m | 45, 60, 60 | 163, 84 | 1, 0 | 0, 0 |
| Run at 5 of 0.15 × 0.30 m | 12, 60, 60 | | 1, 2 | 0, 0 |

**So the range is: up to 0.15 m on treads of 0.30 m or more.** In 480 walks each, nobody fell on flights of 0.12 m, and three on flights of 0.15 m. Treads of 0.26 m cost a fall in about 80. 0.18 m is still luck, with a fall in about 20, and 0.21 m a wall.

**A fall is not all that can go wrong,** so the lab measures the rest too. `slid_s` is how long a figure says that it is on its feet while its hips are too low for that, or while its legs keep the pose of a jump that nobody asked for. `air_s` is the longest time with nothing of it on the ground. `over_s` is how long it takes from 0.5 m before the first step down to 0.1 m past it.

| Course, 60 seeds | Neither sole down for 0.25 s: first, now | Slid for 0.1 s | Slowest over the first step down |
|---|---|---|---|
| 5 of 0.06 × 0.30 m | 0, 2 | 0, 0 | 2.28, 1.04 s |
| 5 of 0.09 × 0.30 m | 6, 0 | 1, 0 | 1.87, 1.02 s |
| 5 of 0.12 × 0.30 m | 2, 2 | 1, 1 | 2.38, 1.14 s |
| 5 of 0.15 × 0.30 m | 18, 2 | 15, 1 | 1.12, 1.06 s |
| 5 of 0.12 × 0.26 m | 48, 3 | 43, 1 | 2.11, 1.14 s |
| 5 of 0.12 × 0.40 m | 11, 1 | 2, 0 | 2.18, 1.04 s |
| Run at 5 of 0.12 × 0.30 m | 7, 0 | 4, 0 | 1.21, 1.04 s |
| Run at 5 of 0.15 × 0.30 m | 4, 0 | 2, 0 | 2.33, 1.06 s |
| One step of 0.09 m | 0, 0 | 0, 0 | 2.13, 1.04 s |
| One step of 0.15 m | 5, 0 | 2, 0 | 1.11, 1.02 s |

The median over the first step down is 0.95 s, as before.

60 seeds are few for what is rare, so here are 420 others:

| Course, 420 seeds | Falls: first, now | Neither sole down for 0.25 s | Slid for 0.1 s |
|---|---|---|---|
| 5 of 0.06 × 0.30 m | 0, 0 | 2, 2 | 1, 2 |
| 5 of 0.09 × 0.30 m | 1, 0 | 26, 1 | 6, 0 |
| 5 of 0.12 × 0.30 m | 2, 0 | 16, 5 | 10, 2 |
| 5 of 0.15 × 0.30 m | 4, 3 | 73, 7 | 73, 5 |
| 5 of 0.12 × 0.26 m | 74, 5 | 345, 11 | 295, 11 |
| 5 of 0.12 × 0.40 m | 4, 0 | 112, 7 | 16, 5 |
| Run at 5 of 0.12 × 0.30 m | 3, 0 | 31, 5 | 16, 4 |
| Run at 5 of 0.15 × 0.30 m | 1, 2 | 61, 11 | 54, 5 |
| All 3360 | 89, 10 | 666, 49 | 471, 34 |

| Flat ground, 60 seeds | Nothing on the ground for 0.25 s: first, now | Hips, m/s² | Hands, m/s beside the chest |
|---|---|---|---|
| Slantwise back | 37, 0 | 50, 21 | 0.64, 1.06 |
| Back | 0, 0 | 37, 18 | 0.52, 1.03 |
| Sideways | 0, 0 | 21, 22 | 0.41, 0.91 |
| Slantwise ahead | 4, 2 | | 0.28, 0.49 |
| Walk | 0, 0 | 25, 25 | 1.00, 1.00 |

A walk and a run on flat ground, and a run over one step of 0.12 m, give the same numbers as before to the last digit.

| Scene of `sandbox_human` | Last one, median, slowest: old gait | First | Now | Falls |
|---|---|---|---|---|
| Rooms, 2 against 2 | 18.6, 28.3 s | 15.4, 25.2 s | 15.3, 31.4 s | 6, 9, 11 |
| Door for one, 3 against 3 | 19.0, 30.8 s | 17.0, 26.9 s | 17.1, 28.3 s | 5, 7, 7 |
| Movers | 16.8, 25.3 s | 16.8, 25.1 s | 16.9, 25.0 s | 0, 0, 0 |
| A player through 4 others | 13.3, 13.3 s | 13.3, 14.4 s | 13.3, 16.1 s | 0, 0, 0 |
| Curb with its link | 6.9, 19.5 s, 7 second tries | 7.0, 7.1 s, none | the same | 1, 0, 0 |
| 5 at a rail for one | 22.5, 38.0 s | 22.5, 38.0 s | 22.5, 38.0 s | 6, 7, 6 |
| New: a curb as ground, 3 people | | 4.9, 5.3 s | the same | 0, 0 |
| New: stairs, 5 of 0.12 × 0.30 m, up and down | | 11.1, 12.1 s | 10.9, 11.2 s | 0, 0 |
| New: a corridor of 2 m, 2 against 2 | | 5.0, 7.0 s | 5.0, 6.8 s | 0, 0 |

- **All arrived in these runs.** The falls in the rooms and at the door differ by chance: in 240 more seeds the rooms had 33 at first and 26 now, and in 1200 more the door had 101 and 103. On the stairs 900 seeds had 3 and 0. In one of the 1200 at the door the crowd pushed a figure over the outer wall and off the ground.
- **At the door** a run has 7.7 turns instead of the 16.0 of the old gait, and less pushing: 2.2 s with the old gait, 1.2 s at first. Now it is a little more again, 1.4 s, as the arms take room.
- **Sideways, slantwise and back** on flat ground: all 300 there, no falls. At a ledge all 300 stop. Slantwise back they come nearer to it than before, 0.19 m instead of 0.35 m.
- **Hit in the middle of a step:** 360 runs, and all are there within 40 s. At first three were not.
- **A tick** of the whole simulation with one figure, the fastest of five measurements, takes 61 µs on flat ground, 60 on stairs and 74 sideways, against 60, 60 and 69 at first. It asks for no memory.

## Rejected

- **Placing the feet everywhere.** One gait for all would be less code, but the walk that games know would change.
- **A smaller step only in the picture,** with the body on a ramp. The feet would go through the edges.
- **A wish for a step in `Steering`.** The ground says it, and a caller could only be wrong.
- **A stride that fits the tread,** as the cure for the slide. In the slides that were looked at tick by tick, only one began with a foot that missed its tread.
- **Keeping the place of a foot that hangs above its tread,** instead of letting it go along. It only changed which seeds go wrong: 49 and 48 runs in 3360 without a sole on the ground.
- **Lower hips in every direction.** Sideways it made more falls at the door, 75 instead of 49 in 600 runs.

## What still looks wrong

- About one flight in 100 still has a short slide, or the body leans past both feet for a moment. On treads of 0.26 m it is one in 40. It often begins with a foot that hangs just above its tread and bears nothing, while the leg behind pushes the body aside.
- Backwards and slantwise back it walks on its toes, with the heels up.
- Slantwise ahead about 3 in 100 hop once, as before. A run over one step hops too: that is the old gait.
- Feet slide 0.10 to 0.25 m for each metre on steps, as much as in the old walk, and 0.12 to 0.16 m sideways and back, and 0.28 m slantwise ahead.
- The hips move with 29 to 42 m/s² on steps, against 25 in the walk.
- Held back at a ledge, a figure goes on stepping in place, and creeps on a little.
- Thrown beside a step, a figure can walk along its side with one foot against it.

Fixed on the way: who came down on the toes alone, with no sole on the ground, stayed in the pose of a fall for ever.
