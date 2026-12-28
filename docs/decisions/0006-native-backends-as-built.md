# ADR 0006: The Native Backends as Built (`jolt`, `sdl3`, `net`)

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0003](0003-two-tier-gpu-and-renderer.md)

## Context
An early native-backend prototype proved SDL3, JoltPhysics and ENet from Blood, with the driver game's needs built into its structs and shaders. `packages/platform` had already defined game-free contracts, wider than what the prototype implemented.

## Decision
1. **Port the prototype behind the contracts; keep nothing game-specific.** Lettering, helmet finishes and palette rules left the shaders. The built-in mesh shader reads a base texture and a shine value.
2. **Refuse what is not supported yet.** Material slots that only a game's shader could read are rejected with a diagnostic, because the renderer cannot take game shaders before the `gpu`/`render` split ([ADR 0007](0007-gpu-and-render-as-built.md)). The per-instance words of `DrawMesh` are passed over without a check.
3. **Every backend explains itself.** Each has JSON-ready stats, and failures become `core.Diagnostic`s. Bad input is refused and counted: non-finite numbers never reach Jolt.
4. **Pin commits, not tags,** and rebuild a dependency when its pin or flags change. The C++ runtime is linked statically, so a game needs only libc and libm.
5. **Owners are `linear`:** a world, endpoint or session must be closed exactly once.

## What changed from the prototype
| | Prototype | Now |
|---|---|---|
| Packets over 2 KB | cut without a word | whole |
| Peers | at most 32 | up to ENet's 4095 |
| Contacts | a count and peak per body | also a list, in the same order every run |
| Panes, debug lines, round corners, UI textures | none | drawn |
| Gamepads | one | four seats, with hot-plug |
| Boxes thinner than 10 cm, a full world | undefined | work; refused |

## Limits
- **Audio is not here.** The prototype's impact sound went; `packages/audio` will own the device.
- **Verified on Linux x86-64,** and on Windows with [ADR 0034](0034-windows-as-built.md). The macOS link lists are carried over, not tried. Shaders are SPIR-V only.
- **Contact impulses are estimates** from the bodies' centre velocities, as in the prototype. ([ADR 0048](0048-contact-impulses-from-the-solver.md) reads them from the solver.)
- **The physics contract cannot remove a body**, and has only boxes. Settled in [ADR 0012](0012-articulated-physics.md).
- **Colors are sRGB** in `DrawBox`, `DebugLine` and `UiQuad`, while `core.Color` calls itself linear. Settled in [ADR 0007](0007-gpu-and-render-as-built.md).
