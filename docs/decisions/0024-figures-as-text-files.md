# ADR 0024: Figures as Text Files

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0012](0012-articulated-physics.md), [ADR 0017](0017-asset-files.md)

## Context
A jointed figure took a page of code: half sizes, radians, frames as quaternions, and both sides of the body. Each game had to write the same loops to stand it up and drive it, and each edit was a build.

## Use
```toml
# assets/figure.rig.toml: metres, kilograms, degrees. It faces +z, so its left is +x.
apart = [["left_thigh", "right_thigh"]]

[parts.pelvis]
box = [0.30, 0.20, 0.20]        # width, height, depth
at = [0, 0.98, 0]

[parts.left_thigh]
mirror = true                   # and a right one
capsule = { radius = 0.075, length = 0.5 }
at = [0.095, 0.7, 0]
mass = 8.5
parent = "pelvis"
joint = [0.095, 0.9, 0]         # where it hangs
twist = 28                      # this far both ways
side = 34
bend = [-86, 30]                # or from here to there
hold = -7                       # where the muscle keeps it
strength = 700                  # N m
```

```blood
let plan = rig.load(platform.Assets.read("figure.rig.toml").view_of()) ?? rig.stand_in()
if s.doll.bodies.is_empty() { s.doll = plan.stand(rig.Place { at }) } else if plan != s.plan { s.doll.refit(s.plan, plan) }
s.plan = plan                   // in on_reload; both are in the game's state
s.doll.drive(s.plan, 1.0f32)    // in tick, before step. 0 is limp
```

`examples/sandbox_ragdoll/figure.rig.toml` is a whole person.

| Key | Meaning | Left out |
|---|---|---|
| `box`, `sphere`, `capsule`, `shapes` | whole sides (one number is a cube); a radius; `{ radius, length }`, end to end along y; a list of these, each with `at` and `turn` | an error |
| `at`, `turn` | the part's middle in the figure's space; degrees about x, then y, then z | the origin; none |
| `mass` | kg. At the top of the file: of the whole figure, shared out as the parts weigh | 1,000 kg for each cubic metre |
| `parent`, `joint` | what it hangs from, and where | the one part that all others hang from |
| `twist`, `side`, `bend` | about the part, to its side, and forward and back: a number, `[least, most]` or `"free"` | does not turn that way |
| `along`, `across` | the part's direction, and what it bends about: a word or `[x, y, z]` | from the joint to the part's middle; the figure's left, or up for a limb that sticks out sideways |
| `hold` | a `bend`, or `{ twist, side, bend }` | the pose in the file |
| `strength`, `frequency`, `damping`, `friction`, `restitution`, `linear_damping`, `angular_damping`, `gravity` | as in `platform.JointDrive` and `BodyDesc`. `[defaults]` has them for all parts | 0 is limp; the engine's own |
| `mirror` | makes the other side too: `true` when the name says left or right, or the other's name | no |

A positive `bend` tips what points up forward, and what points down back. So a knee is `[0, 137]` and an elbow `[-137, 0]`.

## Decision
1. **One struct, two ways to write it.** `rig.Blueprint` is plain data that code can build, and `cook.read_rig` makes the same from text. Conveniences of the text (degrees, whole sizes, mirroring, any order) end there.
2. **The kind of a joint follows from how it turns.** Nothing is fixed, only `bend` is a hinge, and the rest is a ball: a cone when `side` and `bend` go as far both ways, else a pyramid. Nobody has to know Jolt's names.
3. **`packages/rig` also has what every game would write again:** `stand`, `drive`, `drive_to`, `refit`, `remove`. How a figure balances, steps and gets up stays with the game, as in ADR 0012.
4. **An edit rebuilds the figure where it is.** `refit` takes each part's turn and speed from the part of the same name, and puts the parts together again from the first one out, so that no joint is torn. The game calls it in `on_reload`, which runs again since the runner cannot know what the bytes became.
5. **The cooked form is the blueprint as JSON,** not a binary format. It is small (about 10 kB for a person), read only when the game loads, and anyone can look at it. A game does not link a TOML reader.
6. **Checked twice.** The reader tells about the text. `Blueprint.check` tells about what physics could not make of it, for code too: names, sizes, ranges, what is not a number. Both name the field, as `parts.left_shin.bend`.

## Checks
- `packages/cook/src/rig_tests.blood`: a file with all features equals the same figure in code; 30 mistakes, each with its field.
- `packages/rig/src/rig_tests.blood`: axes in all directions, and that a mirrored part moves as the mirror image.
- `examples/sandbox_ragdoll`: the figure now comes from the file. With the angles that the code had, all checks passed as before. `figure_tests.blood` edits a standing figure (a longer neck, one hand gone, a new hat): it stays on its feet. Driving it allocates nothing, and a pose past a joint's range stops at its end.
- `examples/dev_proof -- --assets`: the same in a running game. 35 ms from the save until the game has it.
- The sandbox's limits for a heap of 100 were too close to one lucky run. Ten heaps with every range changed by up to 1% had their widest gap at 44 to 77 mm (the limit was 60) and the lowest part at 7 to 27 mm under the floor (it was 20). They are 100 and 40 mm now. Those for one figure are tighter than before: no part's middle may go under the floor.

## Limits
- **`refit` changes the ids** of bodies and joints. Read them from the `Doll`, and do not keep copies.
- **A longer leg may start inside the floor.** Physics pushes it out.
- **`drive` and `drive_to` have one effort for all joints.** `drive_to` takes a pose of angles for each tick, as `games/ragball` does to run. `drive_masked` has one for each part, and `drive_pose` follows a clip of `packages/anim` ([ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md)).
- **At most 64 parts.** Meshes are not a shape yet.
- **Overlaps are not found.** Two parts without a joint that overlap in the rest pose push each other away: name them in `apart`.
