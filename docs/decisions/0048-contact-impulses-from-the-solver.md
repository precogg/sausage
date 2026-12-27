# ADR 0048: Contact Impulses Come From the Solver

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0006](0006-native-backends-as-built.md), [ADR 0012](0012-articulated-physics.md)

## Context

`ContactObs.impulse` was an estimate: what it takes to stop two bodies' centres approaching along the normal. It knew nothing of spin, friction, other contacts, or what joints and motors push with. A game that decides from it who is knocked over decides on a wrong number, most of all for limbs, whose centres hardly move when the rest of the figure leans on them.

## Decision

1. **`impulse` is what the solver applied along the normal** in the last step, summed over the points of the contact, in N s. It is 0 while two bodies are only close.
2. **`fx`, `fy`, `fz` is the friction on `body_b`.** `body_a` had the opposite. `ContactObs.push_on(body)` adds the two up for either body.
3. **It is read from what Jolt saves.** Jolt keeps the impulses of a step to begin the next one from, and has no call that gives them. `PhysicsSystem::SaveState` for contacts alone writes them out, and the shim takes that apart as it is written, without patching Jolt or keeping a copy. The tests compare each body's change of momentum with what its contacts say, so a new Jolt that writes something else fails them.
4. **Swept contacts keep the estimate,** without friction. Jolt resolves those apart and keeps no impulse.
5. **Snapshots are format 6,** as contacts are part of them.

## Cost

A step with 330 boxes in a heap and 782 contacts went from 0.86 ms to 1.24 ms, so about half a microsecond for each contact. A step without contacts costs nothing more.
