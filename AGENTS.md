# Sausage — Working Agreements for Humans & AI Agents

Read [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and [docs/decisions/README.md](docs/decisions/README.md) before making structural changes.

## Hard Invariants

1. **Zero game-specific concepts in engine packages.** The driver game drives priorities, never abstractions. No football terms (jerseys, plays, tackles, clubs) anywhere in `packages/`.
2. **Three-Ring Capability Isolation:**
   - **Ring 0** (`packages/core`, `packages/world`, `packages/time`, `packages/geo`): `caps: []`, zero `needs`, zero FFI.
   - **Ring 1** (`packages/platform`, `packages/scene`, `packages/gpu`, `packages/render`, `packages/anim`, `packages/human`, `packages/ui`, `packages/observe`, `packages/netcode`, `packages/script`, `packages/bridge`, `packages/client`, `packages/assets`, `packages/cook`, `packages/rig`, `packages/save`, `packages/options`, `packages/options_ui`, `packages/text`, `packages/sfx`, `packages/vfx`, `packages/fx`, `packages/camera`, `packages/look`, `packages/input`, `packages/input_ui`, `packages/cli`): zero `allow_ffi`. All platform interaction goes through algebraic `service` contracts.
   - **Ring 2** (`packages/jolt`, `packages/sdl3`, `packages/audio`, `packages/net`, and the dev-only `packages/host`, `packages/guest`, `packages/runner`): the *only* packages allowed `ffi` / `allow_ffi`. Batched `@repr(C)` ABI only—never per-object FFI loops.
3. **Religiously follow Postel's Law at authoring boundaries.** Accept unambiguous shorthand and normalize canonically; when rejecting invalid input, emit a structured `core.Diagnostic` with `code`, `path`, `expected`, `actual`, `did_you_mean`, and `fix`. Never fail silently or propagate `NaN`.
4. **Zero-allocation steady state on hot paths.** Guard hot tick, `Pool`, `TransformGraph`, `anim`, and `ui` paths with `@budget(max_heap_allocs: 0)` in private test wrappers.
5. **Dual-parity authoring.** Any text schema (`.bp.toml`, `.scene.toml`, rigs, manifests) maps cleanly to typed Blood structs so code-first construction and hot-reloadable TOML share one canonical representation.
6. **Observability is built in.** Every new subsystem exposes a structured text/JSON inspection view and (where visual/spatial) a debug-overlay hook or probe layer.
7. **Ship vs. Dev isolation.** Dev bridges, test harnesses, labs, and editor gizmos never link into a game's production `app/` target.
8. **Repository scripts are TypeScript run by `bun`,** not Python or `sh`, with no packages to install. Shared parts are in `tools/lib` ([ADR 0053](docs/decisions/0053-scripts-in-bun.md)).

## Verification

```sh
bun tools/build_deps.ts   # once per clone, and after changing packages/jolt/csrc
blood check
blood test
blood lint
(cd games/ragball && ../../build/sausage test)   # after `blood build packages/cli -o build/sausage`
```

`bun tools/compat.ts` shows which checks passed on which platform and are still up to date; `run` does what is due on this machine. Give a new proof, native test or platform-dependent feature an entry in `compat/checks.toml` ([ADR 0054](docs/decisions/0054-compatibility-matrix.md)).

Record non-trivial architectural choices as numbered ADRs in `docs/decisions/`.

## Sharing one machine

Several agents often work here at once. What ran out then was the GPU's memory, not the processor or RAM.

- **Measure alone.** GPU timings taken beside other work were thrown away and taken again. On Linux, start a benchmark with `flock "$XDG_RUNTIME_DIR/sausage-gpu.lock" COMMAND`: it waits for its turn, and nobody has to poll `nvidia-smi`. Build first, so that the turn is short.
- **`gpu.no_device: Failed to create logical device!` can mean that the GPU's memory is full.** Look at `nvidia-smi` before you look for a fault in the code, and run the test again when there is room.
- **Tests need no turn.** Four runs of GPU tests side by side took no longer than one after the other.
