# ADR 0009: Physics Snapshots

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0002](0002-hot-state-and-checkpoint-spine.md), [ADR 0005](0005-hot-reload-seam-as-built.md)

## Context
A checkpoint needs the physics world as well as `GameState`. Without it, a trap sent the state back a second while the bodies stayed where they were.

Jolt's `SaveState` holds how bodies move and touch. It does not hold which bodies exist, their shapes or their mass, and it cannot restore into a world with other bodies.

## Decision
1. **A snapshot is complete.** `World.save` returns each body's description, the last step's contacts and Jolt's state. `World.restore` removes bodies added since, makes missing ones, and works in an empty world too, so a saved game can use it.
2. **The shim numbers bodies itself,** in the order they are added. After a restore, the next body gets the id it got the first time, so a replay is the same to the byte.
3. **Refused or restored, never half.** A snapshot carries a format number, Jolt's version and build options, and a hash. They are all checked before the world is touched. The hash finds damage, not tampering: do not restore snapshots from strangers.
4. **`host.Outside` is what the game changes outside its state.** Every checkpoint saves it. A reload restores it after a trap, and when a new build fails before its first tick ends. The runner supplies the physics world; `packages/host` knows nothing of Jolt.

| Release build, a falling pile | 330 bodies | 2,000 bodies |
|---|---|---|
| Snapshot | 165 kB | 591 kB |
| Save | 0.10 ms | 0.29 ms |
| Restore | 0.08 ms | 0.28 ms |
| One step, for comparison | 0.5 ms | 1.4 ms |

## Checks
- `packages/jolt/src/snapshot_tests.blood`: 90 steps with pushes, a teleport and new bodies lead to the same bytes after every restore, also after all bodies slept, and in a second world.
- `examples/dev_proof`: a falling body never disagrees with the state across a refused build and a trap. The check fails when the restore is taken out.

## Limits
- **New things a body can be told must join the snapshot:** when mass, layers, joints, other shapes or removal arrive, add them to the body's description and raise the format number. [ADR 0012](0012-articulated-physics.md) did so for all of these.
- **Snapshots are for one version of Jolt.** A saved game that must outlive an engine update needs its own format.
- **The same bytes are promised on one machine and build only.** Jolt's cross-platform mode is off.
- **Not on `platform.Physics`.** The owner of the `World` saves it, and a game library cannot. Rollback netcode may need that later.
- **The world's counts of refused bodies and commands are not restored.**
