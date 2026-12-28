# ADR 0005: The Hot-Reload Seam as Built (`core.HotState` + `packages/host`)

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0002](0002-hot-state-and-checkpoint-spine.md)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (`core.HotState` saves and loads the state, so a state no longer derives `bind.Pack`)

## Context
ADR 0002 chose a steady host and a reloadable game `cdylib`, but nothing had shown that it works. `examples/hot_reload` now does, on Linux x86-64 with Blood `0.0.19`: one process starts a game, edits its source, rebuilds it and swaps it in, more than 200 times.

```sh
blood run examples/hot_reload/proof   # one JSON report; exit 1 when a check fails
```

| Measured (dev build, small state) | |
|---|---|
| Swap, same layout (Tier 2) | about 0.2–0.3 ms, first tick included |
| Swap, new layout (Tier 3) | about 0.25 ms |
| `blood build` after a one-line edit | 0.2–1.3 s |

The build, not the swap, is what a person waits for.

## Decision
1. **State contract: ~~`@derive(std.Json, bind.Pack, core.HotState)`~~ `@derive(std.Json, core.HotState)`,** since [ADR 0101](0101-hot-state-save-and-load.md), where `HotState` also saves and loads. `HotState` lists a type's layout as text, one `path: type` line per field. The host compares the whole text, not a hash, so a mismatch can be shown as a diff. It lives in `core` so that `core`, `world` and `platform` types can derive it.
2. **Bounds, enforced at compile time.** Every field needs a default. State cannot contain itself. Fixed-size arrays are refused, because ~~neither `bind.Pack` nor~~ `std.Json` ~~carries~~ does not carry them: use a `Vec`.
3. **Tier 3 resets one field, not the state.** `std.Json` fails on the first value that does not fit. `core.migrate_state` removes the innermost field around that value, reports it, and tries again.
4. **`packages/host` is Ring 2 and dev-only.** It needs `dlopen`. This adds it to the Ring 2 list of ADR 0001. A shipped `app/` never links it.
5. **Rollback keeps the old library loaded** until the new one has finished its first tick. Nothing is restored; the old state was never touched.
6. **A later trap halts the game, not the host.** The state being changed is lost, so the next reload resumes from the last `Session.checkpoint`.
7. **The game reaches the host through one table of C functions,** passed when its library opens. Resource ids stay valid because the host owns both the resources and the table.

## Two hazards in unloading a Blood `cdylib`
Each library registers a `pthread` key whose destructor is in the library, and never deletes it.
- After `dlclose`, a thread that had run the library crashes when it exits.
- Each reload uses up one of glibc's 1024 keys.

`packages/host/csrc/image.c` finds the key, confirms it, and deletes it before unloading. If it cannot confirm the key, it leaves the library loaded. The proof fails if a key is left behind. This depends on a Blood internal (the value stored under the key), so check it when upgrading Blood; the right fix is upstream.

## Not solved here
- **Effects on the host** were not rolled back. Physics now is, see [ADR 0009](0009-physics-snapshots.md).
- **NaN and infinities do not survive Tier 3,** as JSON has neither. Those fields reset, with a diagnostic. Tier 2 keeps them.
- **About 8 kB of memory stays behind per swap.** A plain C library in the same loop leaves almost none, so it comes from the Blood library. Its cause is unknown.
- **One thread.** Open, tick, reload and close a `Session` on the same thread.
- **macOS is untested.** Windows came with [ADR 0034](0034-windows-as-built.md).
- **Watching, generated glue and the real renderer** came with `sausage dev` in [ADR 0008](0008-build-run-dev.md). Recorded input came with [ADR 0010](0010-record-and-loop.md).
