# Sausage — Working Agreements for Humans & AI Agents

Read [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and [docs/decisions/README.md](docs/decisions/README.md) before making structural changes.

## Hard Invariants

1. **Zero game-specific concepts in engine packages.** Real games drive priorities. Abstractions in `packages/` must stay game-agnostic.
2. **Three-Ring Capability Isolation:**
   - **Ring 0** (`packages/core`, `packages/world`, `packages/time`, `packages/geo`, `packages/nav`, `packages/nav_bake`, `packages/jobs`): `caps: []`, zero `needs`, zero FFI. Except in `*_tests.blood`, neither they nor a game's rules (`sim/`, and what `[targets] rules` in `sausage.toml` names) may use `std.perf`, `std.sync` or `effort`, as the same input has to give the same result on every machine. `sausage check` refuses it ([ADR 0100](docs/decisions/0100-jobs-and-effort-budgeting.md)).
   - **Ring 1** (`packages/platform`, `packages/effort`, `packages/scene`, `packages/scene_physics`, `packages/gpu`, `packages/render`, `packages/anim`, `packages/human`, `packages/human_nav`, `packages/ui`, `packages/observe`, `packages/netcode`, `packages/voice`, `packages/script`, `packages/bridge`, `packages/client`, `packages/assets`, `packages/content`, `packages/cook`, `packages/rig`, `packages/save`, `packages/awards`, `packages/options`, `packages/options_ui`, `packages/text`, `packages/sfx`, `packages/vfx`, `packages/fx`, `packages/camera`, `packages/look`, `packages/input`, `packages/input_ui`, `packages/cli`, and the dev-only `packages/netlab`, `packages/content_dev` and `packages/edit`): zero `allow_ffi`. All platform interaction goes through algebraic `service` contracts.
   - **Ring 2** (`packages/jolt`, `packages/sdl3`, `packages/audio`, `packages/net`, `packages/steam`, `packages/voice_native`, and the dev-only `packages/host`, `packages/guest`, `packages/runner`, `packages/net_dev`, `packages/voice_dev`): the *only* packages allowed `ffi` / `allow_ffi`. Batched `@repr(C)` ABI only—never per-object FFI loops.
   - **A game's own packages** follow the same rings. Those that `sausage dev` reloads say `caps: []`, so that they start no thread, and `sausage check` refuses one that does not ([ADR 0099](docs/decisions/0099-one-reader-of-packs.md)).
3. **Religiously follow Postel's Law at authoring boundaries.** Accept unambiguous shorthand and normalize canonically; when rejecting invalid input, emit a structured `core.Diagnostic` with `code`, `path`, `expected`, `actual`, `did_you_mean`, and `fix`. Never fail silently or propagate `NaN`.
4. **Zero-allocation steady state on hot paths.** Guard hot tick, `Pool`, `TransformGraph`, `anim`, and `ui` paths with `@budget(max_heap_allocs: 0)` in private test wrappers.
5. **Dual-parity authoring.** Any text schema (`.bp.toml`, `.scene.toml`, rigs, manifests) maps cleanly to typed Blood structs so code-first construction and hot-reloadable TOML share one canonical representation.
6. **Observability is built in.** Every new subsystem exposes a structured text/JSON inspection view and (where visual/spatial) a debug-overlay hook or probe layer.
7. **Ship vs. Dev isolation.** Dev bridges, test harnesses, labs, and editor gizmos never link into a game's production `app/` target.
8. **Repository scripts are TypeScript run by `bun`,** not Python or `sh`, with no packages to install. Shared parts are in `tools/lib` ([ADR 0053](docs/decisions/0053-scripts-in-bun.md)).

## Verification

These are all of the checks. Who runs which is below.

```sh
bun tools/build_deps.ts   # once per clone, and after changing packages/jolt/csrc
blood check
blood test
blood lint
bun tools/check_adrs.ts
(cd games/ragball && ../../build/sausage test)   # after `blood build packages/cli -o build/sausage`
```

`workspace.blood` pins the version of Blood, here and in each game, and any `blood` on the PATH goes by it. Never change the machine's default (`blood toolchain default`), as other projects use it. [ARCHITECTURE.md, 3.1](docs/ARCHITECTURE.md#31-the-version-of-blood-and-how-to-raise-it) says how to raise it.

`bun tools/test_changed.ts` tests the packages that your change can reach ([ADR 0056](docs/decisions/0056-testing-what-changed.md)). Use it instead of `blood test`, which is for whole batches of merges:

- **On a branch that someone else merges** (a delegated task, one of several worktrees): run `blood check`, `blood lint` and `bun tools/test_changed.ts`, and the one part of `dev_proof` that covers your change, if there is one. Do not run all of `blood test` or all of `dev_proof`, also not before you finish. When `test_changed.ts --list` names more than about 10 packages, run `blood test` on the packages you edited and leave the rest to the batch. Say in your report what you did not run.
- **When you merge the branches:** after each merge, run `blood check` and `bun tools/test_changed.ts --base COMMIT`, with the commit before the merge. Run all of the checks above and all of `dev_proof` (`blood run examples/dev_proof`, which runs its parts side by side) once for a batch of 3 to 5 merges, and always before anything reaches `main`. When a batch fails, run only the failed test on its merges to find the one at fault.
- **When you work alone, with nobody to merge for you:** both are your job, so run all of the checks once, before your work reaches `main`.
- **Benchmarks** are for whoever merges, unless speed is what the task is about.

`bun tools/compat.ts` shows which checks passed on which platform and are still up to date; `run` does what is due on this machine. Give a new proof, native test or platform-dependent feature an entry in `compat/checks.toml` ([ADR 0054](docs/decisions/0054-compatibility-matrix.md)). After a change in C code, run that package's check with the address sanitizer too, such as `bun tools/compat.ts run net-asan`.

Follow [ADR 0092](docs/decisions/0092-how-we-write-adrs.md) and [TEMPLATE.md](docs/decisions/TEMPLATE.md) for architectural changes. Reserve numbers with `refs/adr/NNNN` on a worktree branch (never edit `docs/decisions/README.md` on a draft branch or leave drafts uncommitted in shared `main`). Only the user accepts ADRs. Run `bun tools/check_adrs.ts` on a branch; the merger runs it with `--write-index`, then with `--main`.

## Sharing one machine

Several agents often work here at once. What ran out then was the GPU's memory, not the processor or RAM.

- **Measure alone.** GPU timings taken beside other work were thrown away and taken again. On Linux, start a benchmark with `flock "$XDG_RUNTIME_DIR/sausage-gpu.lock" COMMAND`: it waits for its turn, and nobody has to poll `nvidia-smi`. Build first, so that the turn is short.
- **`gpu.no_device: Failed to create logical device!` can mean that the GPU's memory is full.** Look at `nvidia-smi` before you look for a fault in the code, and run the test again when there is room.
- **Blood keeps the caches of removed worktrees.** They are in `<cache>/v1/ws`, often more than 1 GB for each. `bun tools/clean_caches.ts` lists those whose checkout is gone, and deletes them only with `--delete`, which is for the user or whoever merges. The script goes when Blood does this itself, which is planned for 0.0.24.
- **Tests need no turn.** Four runs of GPU tests side by side took no longer than one after the other.
