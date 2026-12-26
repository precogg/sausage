# ADR 0056: Testing What a Change Can Reach

- **Date:** 2026-12-24
- **Status:** Accepted

## Context
Blood keeps the verdicts of pure tests, but a test that calls C runs every time. That is 585 of the 1,252 tests, so `blood test` with nothing changed still takes 49 s and about 200 s of processor time on a machine with 32 hardware threads. More than half of the 49 s is `examples/render_proof`.

Most changes cannot break most of that. Of the 249 commits so far that are not merges, 131 cannot reach `examples/render_proof` by the rules below, and the median commit reaches 2 of the 47 packages. Yet the recorded agent sessions on one machine have 158 commands that ran all tests, often several in a row for one small change, and often beside other sessions that did the same.

## Decision
1. **`bun tools/test_changed.ts` runs `blood test` for the packages with a changed file, and for all that use one of those,** however indirectly.
2. **A package uses another when its manifest depends on it, or when one of its files names the other's folder.** Tests of `sandbox_ui_stage` read a font of `packages/runner`, and C files include headers of other packages. Neither is in a manifest. A comment that names a folder counts too, which costs a few tests and misses none.
3. **What is in no package reaches all of them,** such as `shaders/` or `workspace.blood`. The exceptions are listed in the script: documents, results, games, and tools that no test uses.
4. **All tests run once for a batch of merges, not once for each branch.** Whoever merges runs them, every 3 to 5 merges and always before anything reaches `main`. A branch that someone else merges is tested with this script only. `AGENTS.md` has the rules for both.

## Changed on 2026-12-25
Point 4 used to say that all tests run before a merge. The briefs of delegated agents turned that into a full run on each branch. By that afternoon, agents in worktrees had run all or nearly all tests 24 times, for 46 minutes, often beside each other, and the merged result was then tested again in any case.

## Not solved here
- **A path put together at run time is not seen,** when no file has the folder's name in one piece. The full run for each batch is there for this, so such a fault can show up a few merges late.
- **Games are separate workspaces.** The script says so when a change could matter to them, and does not run their tests.
- **`compat.ts` has its own idea of what a check covers.** It is about committed content and platforms, and goes by manifests only.
