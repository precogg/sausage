# ADR 0076: A Physics World That Starts Anew

- **Date:** 2026-12-24
- **Status:** Accepted
- **Builds on:** [ADR 0040](0040-physics-shapes-kinematic-motion-and-colliders.md)

## Context

The number of a body comes back only when all others had their turn, and then as another id, so that an old id never names something new. Jolt orders contacts by those ids. A game that takes out all bodies of a match and puts the same ones in again therefore gets another order, and the second match goes another way from its first contact on. A test bed that compares two builds of a game over the same situations cannot tell a change of the game from this.

Restoring a snapshot repeats exactly, but a game has none of its own, and one from another build may not fit.

## Decision

`platform.Physics.clear()` takes out every body and joint, starts their numbers over, and makes Jolt's `PhysicsSystem` anew, with its tree, caches and memory of the last step. What follows is, bit for bit, what a new world does with the same calls. Colliders stay, as a game adds them when it loads.

It is a call of its own and not what happens when the last body goes: the promise about old ids holds for `remove_bodies`, and only the game knows that it kept none. `Doll`s and other owners of ids have to be let go before.

## Consequences

The API version is 30. A snapshot from before a `clear` restores as before.
