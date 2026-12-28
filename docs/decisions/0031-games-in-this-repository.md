# ADR 0031: Games in This Repository

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0004](0004-consumer-dependencies-and-sync.md)

## Context
The engine needs a real game to prove itself on. A separate game was to be that, but it has its own repository, and work across two of them slows both down.

## Decision
1. **`games/` holds small, whole games.** The first is `games/ragball`: ragdolls, a big ball and jetpacks, two against two.
2. **A game here is an outsider.** It was made by `sausage new`, has its own workspace and `.sausage/`, and uses only what any game can. It is not a member of the engine's workspace, so `blood test` in the root does not run it: `sausage test` in its folder does.
3. **Words of a game stay in it.** What more than one game would write goes into `packages/`, without them.
4. **The driver game's open field one on one is still the measure for phase 1,** later and in its own repository.

## What the first one found
- `rig.Doll` could only hold one pose. `drive_to` takes the angles for each tick, so a game can make a figure run.
- Every game with balls and limbs needs their meshes. `render.pill` was in a sandbox, and is in the engine now.
- **A ragdoll that plays well is held up by forces,** at the pelvis and against the spin of the trunk; its legs only look as if they carry it. Knocking somebody over is to leave those forces out. This stays with the game until a second one wants the same.
- Physics has no trigger areas ([ADR 0019](0019-areas-and-triggers.md)), so goals and pads compare positions.

## Checks
- `sausage test` in `games/ragball`: the rules, and with real physics that players run, jump, fly, fall over, get up and push the ball, and that the same match twice ends the same to the last bit.
- `blood run dev --release` there plays matches between bots. In the six it plays, nothing left the arena and each one had a winner.
