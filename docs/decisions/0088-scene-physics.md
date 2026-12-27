# ADR 0088: Bodies and Areas out of a Scene (`packages/scene_physics`), and What a Collider Weighs

- **Date:** 2026-12-25
- **Status:** Accepted, built
- **Extends:** [ADR 0081](0081-blueprints-and-scenes.md) (`[collider]`, and what slice 6 left awkward)
- **Builds on:** [ADR 0019](0019-areas-and-triggers.md) (areas and sensors), [ADR 0074](0074-core-and-optional-modules.md) (optional modules)

## Context

`examples/sandbox_scene` showed two holes. `[collider]` could not say how heavy or slippery a thing is, so the game kept `mass` in `[data]` and knew a person by a tag. And about 100 lines of the game turned facets into bodies and areas and kept them in line with an edited file; every game with physics would write them again. `packages/scene` must not depend on physics.

## Decision

### 1. Four fields and a motion

| Field | Unit, range, default | Counts for |
| --- | --- | --- |
| `mass` | kg, 0.001 to 1 000 000, 1 | `dynamic`, `upright`; `kinematic` once the game lets it go |
| `friction` | 0 to 100, 0.6 | all that is solid |
| `restitution` | 0 to 1, 0. How much of its speed a bounce gives back | all that is solid |
| `swept` | `true` or `false`, `false`. Stops at thin things however fast it is | solid `dynamic` and `upright`; `kinematic` once let go |
| `motion = "upright"` | | by physics, but it never turns: a character's body |

The names, units and defaults are those of `platform.BodyDesc`, and the ranges those of `.rig.toml`, so there is one word for each thing. A test holds the defaults together. Files that say none of it cook to what they meant before, and a scene that was cooked before reads as it did.

**A field that does not count** for a thing's motion or for a sensor is the warning `scene.unused_field`, with its file and line, and the resolved thing has the default instead. It is no error: a trait says `mass = 90` for whatever uses it, and one of those may stand still.

### 2. `packages/scene_physics`, Ring 1, optional

```blood
scene_physics.carry_places(s.level, s.graph, s.nodes, now, delta, mut graph, nodes)   // what physics moved stays there
graph.propagate()
s.physics.take(now, graph, nodes, mut s.areas, words)?                                // the first time, and each edit

s.physics.drive(s.graph, s.nodes)               // each tick: what the game moves
platform.Physics.step(dt)
let _ = s.physics.read_back(s.nodes, mut s.graph)
let _ = s.physics.step_sensors(dt, mut events)  // who is in the sensors, as `AreaSpace.step` tells it
```

- **`ScenePhysics` is numbers in the game's state** (`Pack`, `HotState`): for each entry its body, what that was made of, where it was last, and its area. A reload, a scrub or a loaded checkpoint brings the physics world back with the ids in it. `forget_bodies` is for a save without its physics world.
- **`take` compares what a thing has with what it should have**, by the thing's key. It is not given the `SceneDelta`. So it also sees an edited model, a changed table of layers and a scale that came from a parent, none of which is a change of the collider, and it cannot be given a delta of other scenes. The delta is for `carry_places` and for the game's own things.
- **The same body or a new one.** Mass, friction, restitution, layer, place and any motion but static change on the body. Its shape, the thing's scale, `sensor`, `swept`, and to or from static make a new one, as `platform.BodyChange` has none of them; it takes over the speed. An area is always the same one, with who is in it, for how long, and whether the game switched it off.
- **All or nothing.** Everything that can fail comes first, the new bodies last of it. A refused edit leaves physics, areas and tags as they were.
- **A take that finds nothing changes nothing,** not a bit of the state. A recorded take begins with an `on_reload`, and could not be played again otherwise. So what has settled a hair off its place stays there, unless its file moves it.
- **Shapes made of models** are shared by all bodies of the same numbers, and go with the last of them.
- **Words.** `Words` says what the layers and clocks mean that files name. A collider that names no layer is on the first.
- **Places.** What physics moves is a root and drives its place in the graph; what the game moves is driven from the graph. Of an upright thing only the position is read back, as where it looks is the game's to turn.
- No heap in a tick, and 64 bodies in a call. `inspect`, `inspect_text`, and `area_lines` for a debug overlay; bodies have `platform.PhysicsLines` already.

What cannot be is a mistake with the thing's path in it: a mesh that moves (`mesh_moves`), a loose thing on another (`loose_part`), a solid collider on a loose thing (`on_loose`), a static one on something that moves (`left_behind`), an unknown layer or clock, a model that no shape can be made of (`bad_model`), an area of another shape (`area_shape`), a place that is no number (`nowhere`), a graph of another scene (`other_graph`), and a body that physics refuses (`refused`).

### 3. The example

`examples/sandbox_scene` uses both. `game/` went from 660 lines to 543, and `level.blood` from 191 to 96. `mass` is out of its `[data]`, and nothing asks for the tag `player` to make a body.

## Rejected

- **`bounce` and `sweep` as names, or as other words for the same.** Two words for one thing, and `.rig.toml` has these. `sweep` suggests `swept`.
- **Damping, gravity and groups in `[collider]`.** `BodyDesc` has them, but no level has asked yet. They can come the same way.
- **An error for a field that does not count.** Traits would be of no use then.
- **A dependency of `packages/scene` on physics,** or a callback in it for each facet. A game without physics would carry it.
- **Several bodies joined into one for parts of a loose thing.** It would make a barrel with a handle work, but then a facet of one thing is a shape in the body of another, and every id, sensor and edit has to know of it. Later, if a game needs it.
- **Taking the bodies' changes from `SceneDelta` alone.** See above: it does not have all of them.

## Left out

- A collider on a joint of an animated model may only be kinematic, and is where the graph had it a tick ago.
- `step_sensors` looks at 512 pairs in a tick and says when there may be more.
- Sensors count time with what the caller gives. `[collider]` names no clock, as `[area]` does.
- Tags of areas are never forgotten, as in every `time.TagTable`: a game that runs through edits with more than 64 names in all gets `area.tags_full` until it starts anew.
