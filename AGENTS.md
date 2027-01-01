# Sausage — Working Agreements for Humans & AI Agents

Read [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and [docs/decisions/README.md](docs/decisions/README.md) before making structural changes.

## Hard Invariants

1. **Zero game-specific concepts in engine packages.** Real games drive priorities. Abstractions in `packages/` must stay game-agnostic.
2. **Three-Ring Capability Isolation:**
   - **Ring 0** (`packages/core`, `packages/world`, `packages/time`, `packages/geo`, `packages/nav`, `packages/nav_bake`, `packages/jobs`): `caps: []`, zero `needs`, zero FFI. Except in `*_tests.blood`, neither they nor a game's rules (`sim/`, and what `[targets] rules` in `sausage.toml` names) may use `std.perf`, `std.sync` or `effort`, as the same input has to give the same result on every machine. `sausage check` refuses it ([ADR 0100](docs/decisions/0100-jobs-and-effort-budgeting.md)).
   - **Ring 1** (`packages/platform`, `packages/desktop_io`, `packages/audio_baudio`, `packages/audio_mp3`, `packages/box3d_api`, `packages/box3d`, `packages/effort`, `packages/scene`, `packages/scene_physics`, `packages/gpu`, `packages/render`, `packages/anim`, `packages/human`, `packages/human_nav`, `packages/ui`, `packages/ui_kit`, `packages/observe`, `packages/netcode`, `packages/voice`, `packages/xr`, `packages/assets`, `packages/content`, `packages/cook`, `packages/rig`, `packages/save`, `packages/awards`, `packages/options`, `packages/options_ui`, `packages/text`, `packages/sfx`, `packages/vfx`, `packages/fx`, `packages/camera`, `packages/look`, `packages/input`, `packages/input_ui`, `packages/cli`, and the dev-only `packages/netlab`, `packages/content_dev`, `packages/deck`, `packages/inspect`, `packages/edit` and `packages/ui_probe`): zero `allow_ffi`. All platform interaction goes through algebraic `service` contracts.
   - **Ring 2** (`packages/jolt`, `packages/gpu_bgpu`, `packages/window_bgpu`, `packages/web_host`, `packages/android_host`, `packages/sdl3`, `packages/audio`, `packages/audio_baudio_native`, `packages/audio_baudio_web`, `packages/net`, `packages/net_web`, `packages/steam`, `packages/voice_native`, `packages/voice_web`, `packages/openxr`, and the dev-only `packages/host`, `packages/guest`, `packages/runner`, `packages/runner_core`, `packages/runner_sdl`, `packages/runner_bgpu`, `packages/runner_sdl_bgpu`, `packages/runner_jolt`, `packages/runner_box3d`, `packages/runner_audio`, `packages/runner_baudio`, `packages/runner_blood`, `packages/box3d_dev`, `packages/net_dev`, `packages/voice_dev`, `packages/xr_dev`): the *only* packages allowed `ffi` / `allow_ffi`. Batched `@repr(C)` ABI only—never per-object FFI loops.
   - **A game's own packages** follow the same rings. Those that `sausage dev` reloads say `caps: []`, so that they start no thread, and `sausage check` refuses one that does not ([ADR 0099](docs/decisions/0099-one-reader-of-packs.md)).
3. **Religiously follow Postel's Law at authoring boundaries.** Accept unambiguous shorthand and normalize canonically; when rejecting invalid input, emit a structured `core.Diagnostic` with `code`, `path`, `expected`, `actual`, `did_you_mean`, and `fix`. Never fail silently or propagate `NaN`.
4. **Zero-allocation steady state on hot paths.** Guard hot tick, `Pool`, `TransformGraph`, `anim`, and `ui` paths with `@budget(max_heap_allocs: 0)` in private test wrappers.
5. **Dual-parity authoring.** Any text schema (`.bp.toml`, `.scene.toml`, rigs, manifests) maps cleanly to typed Blood structs so code-first construction and hot-reloadable TOML share one canonical representation.
6. **Observability is built in.** Every new subsystem exposes a structured text/JSON inspection view and (where visual/spatial) a debug-overlay hook or probe layer.
7. **Ship vs. Dev isolation.** Dev bridges, test harnesses, labs, and editor gizmos never link into a game's production `app/` target.
8. **Repository scripts are TypeScript run by `bun`,** not Python or `sh`, with no packages to install. Shared parts are in `tools/lib` ([ADR 0053](docs/decisions/0053-scripts-in-bun.md)). Only the end-user bootstrap installers `tools/install/install.sh` (POSIX `sh`) and `tools/install/install.ps1` (PowerShell) are exempt ([ADR 0104](docs/decisions/0104-releases-versioning-and-installation.md)).

## Verification

**Documentation-only changes** (including ADRs and AGENTS.md) skip builds, Blood checks, tests, benchmarks and `dev_proof`, including on the way to `main`. Run `git diff --check` and verify affected links. For ADRs, follow the ADR checker and index steps below.

For code changes, run `bun tools/build_deps.ts` once per clone and after changing `packages/jolt/csrc`.

`workspace.blood` pins the version of Blood, here and in each game, and any `blood` on the PATH goes by it. Never change the machine's default (`blood toolchain default`), as other projects use it. [ARCHITECTURE.md, 3.1](docs/ARCHITECTURE.md#31-the-version-of-blood-and-how-to-raise-it) says how to raise it.

**Ordinary changes and merges**, including solo work and merges into `main`, use targeted checks.

- Run `blood check`, `blood lint` and `bun tools/test_changed.ts` for the affected packages ([ADR 0056](docs/decisions/0056-testing-what-changed.md)). After a merge, use `bun tools/test_changed.ts --base COMMIT` with the commit immediately before the merge. When a delegated branch reaches more than about 10 packages, the branch author may test just the edited packages with `blood test` and tell the merger which checks remain.
- **Do not run [dev_proof](examples/dev_proof/src/main.blood)** while you build, merge or push, not even one scenario: it takes far longer than all other checks together. It runs separately, in the background, and what it finds is fixed on `main` afterwards. To look into something that it found, run that one scenario, for example `blood run examples/dev_proof -- --code`.
- **Full suite** runs belong in nightly checks, before releases, and for changes that cross enough systems that targeted checks cannot cover the risk. Merging into `main` or reaching a batch size alone never triggers the full suite. For a full run, include the following checks and rerun only failures when investigating.

```sh
blood check
blood lint
blood test
bun tools/check_adrs.ts
blood build packages/cli -o build/sausage
(cd games/ragball && ../../build/sausage test)
blood run examples/dev_proof -- --jobs 2
```

- **Local CPU use.** Pass `--jobs 2` by default for local full proofs. Use `--jobs 1` on a busy machine. Run the proof separately from `blood test` and other heavy builds.
- **Benchmarks** are for whoever merges, unless speed is what the task is about.

`bun tools/compat.ts` shows which checks passed on which platform and are still up to date; `run` does what is due on this machine. Give a new proof, native test or platform-dependent feature an entry in `compat/checks.toml` ([ADR 0054](docs/decisions/0054-compatibility-matrix.md)). After a change in C code, run that package's check with the address sanitizer too, such as `bun tools/compat.ts run net-asan`.

Follow [ADR 0092](docs/decisions/0092-how-we-write-adrs.md) and [TEMPLATE.md](docs/decisions/TEMPLATE.md) for architectural changes. Reserve numbers with `refs/adr/NNNN` on a worktree branch (never edit `docs/decisions/README.md` on a draft branch or leave drafts uncommitted in shared `main`). Only the user accepts ADRs. Run `bun tools/check_adrs.ts` on a branch; the merger runs it with `--write-index`, then with `--main`.

After editing any `sausage guide` text in `packages/cli/src/`, rebuild `build/sausage` and run `bun tools/sync_guides.ts` so [`skills/sausage/references/`](skills/sausage/references/README.md) stays in sync (`bun tools/sync_guides.ts --check`).

## Sharing one machine

Several agents often work here at once. What ran out then was the GPU's memory, not the processor or RAM.

- **Measure alone.** GPU timings taken beside other work were thrown away and taken again. On Linux, start a benchmark with `flock "$XDG_RUNTIME_DIR/sausage-gpu.lock" COMMAND`: it waits for its turn, and nobody has to poll `nvidia-smi`. Build first, so that the turn is short.
- **`gpu.no_device: Failed to create logical device!` can mean that the GPU's memory is full.** Look at `nvidia-smi` before you look for a fault in the code, and run the test again when there is room.
- **Blood keeps a cache for each path that it built in,** 2 GB or more for a checkout. After you remove worktrees, run `blood cache prune` while nothing builds: it drops the caches of checkouts that are gone and were not used for an hour. Above `BLOOD_CACHE_MAX_GB` it drops others too, the longest unused first. The default of 10 is too little for several checkouts, so set 40. If the cache grows far beyond the limit, look for folders that others may write to, with which Blood 0.0.25 silently stops pruning by itself ([blood#10493](https://github.com/anomalyco/blood/issues/10493)): `chmod go-w ~/.cache/blood/objs`. A script that makes copies of a project should use the same path again, as a folder made anew there gets the old one's place in the cache.
- **Tests need no turn.** Four runs of GPU tests side by side took no longer than one after the other.
