# Box3D impact test

Run `blood run examples/box3d_proof/desktop` from the repository root after `bun tools/build_deps.ts`. The desktop example combines SDL3 input, vibration, window and GPU with the direct Box3D service. The game has `caps: []`. The host owns the solver and the starting snapshot.

## Hands-on check

Use a controller with vibration enabled. Keep the window in focus.

| Action | Gamepad | Keyboard |
| --- | --- | --- |
| Swing | Left stick | WASD or arrow keys |
| Blast from the ball | South (A on Xbox) | Space |
| Restore the starting snapshot | North (Y on Xbox) | R |
| Pause or resume | Start | P |
| Quit | Close the window | Esc |

1. Nudge the stick sideways and let go. The ball should swing freely. Push fully toward a tower. Compare the moment the ball hits with the yellow meter under the title and the pulse in your hands. A hard hit should feel stronger than a glancing one.
2. Pause during an impact. The ball should freeze and the vibration should stop. Resume and reset. Both towers should stand again, with the ball still and no lingering vibration.
3. Trigger a blast, reset, then switch between the keyboard and the controller. Check that the hints follow the device in use and keyboard play leaves the controller quiet.

Report the controller model, wired or wireless connection, and any delayed, missing or excessive vibration. The virtual pad verifies the commands sent to the motors. Only a player can judge how the physical response lines up with the picture.

## Automated checks

- `blood run examples/box3d_proof/desktop -- --smoke` drives a virtual pad, checks impacts, pause and reset, and writes two frames under `build/`.
- `bun tools/box3d_proof.ts` compares 60 frames of 512 boxes, two joints, a hull and a mesh on native and WebAssembly, including a replay restored at frame 30. Set `BLOOD_WASM_LD` if a compatible wasm-ld is outside PATH.

The [shared contract tests](src/physics_contract_tests.blood) run with `blood test examples/box3d_proof`. They exercise both Jolt and Box3D. The desktop example still uses SDL3. See [ADR 0114](../../docs/decisions/0114-web-stack.md) for the remaining preset work.
