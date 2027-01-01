# Box3D controller feedback

## 2026-12-28 · sakura · Linux x64

The user played `box3d-impact` from commit `516d9e09` with an original Xbox “Duke” controller. This was the SDL3 baseline for the [hands-on check](../examples/box3d_proof/README.md#hands-on-check).

The controls felt good overall. Rumble responded promptly and grew stronger with harder hits, but felt weak overall. Pause and reset worked well, including repeated resets.

Only one controller was tested. The cause of the weak vibration remains open. Comparing another controller on the same build would help distinguish the demo’s rumble levels from the Duke’s motor response.

The user did not report checking keyboard hints, vibration during keyboard play, or unplugging and reconnecting the controller. The full `box3d-feel` check remains open.
