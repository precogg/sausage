# ADR 0034: Windows as Built

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0005](0005-hot-reload-seam-as-built.md), [ADR 0006](0006-native-backends-as-built.md), [ADR 0008](0008-build-run-dev.md)

## Context
The engine had only run on Linux. Blood builds native Windows programs for the MSVC ABI, and calls that experimental. `sausage build`, `run`, `test` and `dev` now work there, on Windows 11 x86-64 with Blood `0.0.19`, Clang 21 and Visual Studio 2026.

## Decision
1. **Native dependencies are built with `clang-cl`,** not MinGW, whose ABI Blood cannot link. `tools/build_deps.ts` picks the compiler and the library names. A new Visual Studio's STL refuses older Clang releases, so the C++ parts are built with its documented override.
2. **`packages/host/csrc/image.c` has one half per system,** below one shared protocol.
3. **The host takes back what a game library leaves behind.** A Blood library allocates a fiber-local slot, whose callback is in the library, and never frees it: the Windows form of the `pthread` key in ADR 0005. It also keeps its heap, about 4.6 MB per reload. The host points the library's imports of `FlsAlloc`, `VirtualAlloc` and `VirtualFree` at functions that take notes, frees the slots before the unload and the heap after it. If it cannot account for a slot, the library stays loaded.
4. **`vendor/` is copied into a game, not linked,** as Blood has no symbolic links on Windows.
5. ~~Shaders have LF line endings everywhere.~~ No longer needed: [ADR 0035](0035-wgsl-shaders.md) dropped the committed `.cooked` files that were matched to them.

## Proof
`examples/hot_reload/proof` makes 200 swaps: every library leaves memory, no slot is left, and the process grows by a few kB. `examples/dev_proof` passes headless and with `--window`.

## Not solved here
- **The hooks depend on Blood internals,** as in ADR 0005. The right fix is upstream.
- **A headless `sausage dev` cannot be asked to close from outside,** as Windows has no signals. The proof ends it by force, and tests the clean end with a window.
- **Commands typed into the runner's console are ignored.** `sausage dev` sends them through a pipe.
- **Blood cannot make symbolic links on Windows,** though it reads them. The test of `packages/cook` that needs some makes them with `mklink`, which takes the developer mode or an administrator.
- **Shaders are SPIR-V only,** so a Vulkan driver is needed.
