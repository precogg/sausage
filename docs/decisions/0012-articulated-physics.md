# ADR 0012: Articulated Physics

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0006](0006-native-backends-as-built.md), [ADR 0009](0009-physics-snapshots.md)

## Context
`platform.Physics` had boxes that could not be joined, sorted into layers or removed. An active ragdoll needs all of that, in a shipped game and as a library under `sausage dev`, and a snapshot must bring it back.

## Decision
1. **Parts, not ragdolls.** The engine has shapes, bodies, joints and motors. What a figure is, how strong it is and how it balances belong to the game.
2. **One batched call for each kind of work.** `add_bodies`, `add_joints`, `change_bodies`, `set_pairs`, `drive_joints`, the captures and `cast` each take a slice of `@repr(C)` structs. An id of 0 means refused, and `World.diagnose` says which one in the batch, why, and how to fix it.
3. **Two bodies touch when each one's layer is in the other's mask,** they share no group, and no joint or pair rule keeps them apart. All of it can change while the game runs.
4. **A motor is a spring with a limit:** a frequency in Hz, a damping ratio and a most torque. It stays stable at any setting. An unchanged drive does not wake a body, so a posed figure can sleep.
5. **Ids are not reused at once.** An id carries a generation, so one that was removed is refused and never means another body. Removing a body removes its joints and wakes what touched it.
6. **`BodyObs.pos` is the body's origin,** not its centre of mass. `capture_mass` has the centre, the mass and the inverse inertia.
7. **Snapshots are format 2,** and hold shapes, joints, motors, layers, pairs and the next ids. Joints are rebuilt in the order the solver had them, because the order changes the result.
8. **Six position iterations instead of Jolt's two.** In the heap of 100 below, that cut the joints bent over 0.1 rad past their limits by two thirds and halved the widest gap. It costs about a fifth more time there.
9. **`platform.PhysicsLines` draws what physics has:** shapes, joint axes, limits and contacts. `World.view` gives the same as JSON.

## Measured
`examples/sandbox_ragdoll`, release build, 32 threads, five runs. Figures have 15 parts and 14 joints. One tick is 1/60 s: all motors driven and two steps.

| Falling figures | 1 | 22 | 100 |
|---|---|---|---|
| Tick, median | 0.19 ms | 0.5 ms | 4.7 ms |
| Tick, slowest | 0.29 ms | 1.3 ms | 8.8 ms |
| Tick, slowest while the machine was busy | 0.33 ms | 4.0 ms | 18 ms |
| Snapshot | 10 kB | 201 kB | 872 kB |
| Save | 0.02 ms | 0.2 ms | 1.0 ms |
| Restore | 0.02 ms | 0.3 ms | 1.2 ms |
| Widest gap in a joint | 1 cm | 2 cm | 5 cm |
| Furthest past a limit | 0.05 rad | 0.26 rad | 0.93 rad |
| Joints over 0.1 rad past, of all looks | none | 0.05% | 0.2% |

After ten seconds no joint was more than 1 mm or 0.006 rad off.

**At most seven worker threads** (2026-12-24). A world used to start one for every hardware thread but one. On the same machine, with 32 of those, three runs each, medians in ms:

| Falling figures | 1 | 22 | 100 |
|---|---|---|---|
| Tick, 31 workers | 0.18 | 0.77 | 6.5 |
| Tick, 7 workers | 0.08 | 0.46 | 4.2 |
| Slowest tick, 31 workers | 0.28 | 3.4 | 10.2 |
| Slowest tick, 7 workers | 0.15 | 0.56 | 6.0 |

Every number in the sandbox's report that is not a time came out the same. The whole run takes 77 s of processor time with 31 and 16 s with 7. Machines with eight hardware threads or fewer have as many workers as before. Other processors have not been measured.

## Checks
- `examples/sandbox_ragdoll`: a figure stands on its own feet, is pushed, falls and sleeps after 2.6 s. The replay has the same bytes in the same world and in an empty one. The check allows one figure 2 cm and 0.1 rad at any tick (limits for a heap: [ADR 0024](0024-figures-as-text-files.md)); a heap may exceed 0.1 rad in 1% of looks, but not once it has settled.
- `packages/jolt/src/{bodies,joints,figure}_tests.blood`: every rule above, refusals, removal in the middle of a run, and snapshots into worlds with fewer, more and other bodies. Five deliberate faults in the snapshot code each made them fail.
- `packages/runner/src/runner_tests.blood`: every service method reaches the runner through the table.

## Limits
- **A heavy heap bends limbs past their limits** for some ticks as it lands. The heap of 100 had stopped falling but was still awake after ten seconds.
- **A motor is only as stiff as the lighter side of its joint.** The sandbox's ankles need 60 Hz and two steps a tick to hold a body on light feet; with one step it fell. A shove of 10 N s it survives, 20 N s it does not. Getting up and stepping are for the game.
- **A six-axis joint's position motor away from a body's centre is softer than its frequency says.**
- **Swing ranges under half a degree are locked.**
- **An old id means a new body once its place has been reused 255 times.**
- **Room for 2,048 bodies, 4,096 joints and 64 shapes in a body.** What is over is refused and counted.
- **Moving platforms (kinematic bodies), hulls, meshes and height fields** came with [ADR 0040](0040-physics-shapes-kinematic-motion-and-colliders.md). Text files for figures came with [ADR 0024](0024-figures-as-text-files.md).
- **As in ADR 0009:** the same bytes on one machine and build only, and snapshots are not on `platform.Physics`.
