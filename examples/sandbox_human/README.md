# Wobbly character lab

From the repository root, run `blood run examples/sandbox_human` after the native dependencies are built. On a headless Linux machine with Vulkan, use `xvfb-run -a blood run examples/sandbox_human`.

The default run builds `human.wobbly()` in memory, validates the skinned GSM2 bytes with the renderer and prints `human.inspect(figure)` as JSON. Each file is regenerated on every run.

| Output | Review |
|---|---|
| `/tmp/sausage_wobbly.png` | Five full-body angles and a close portrait in the reference colors |
| `/tmp/sausage_clay.png` | The same views in a solid material for inspecting surface transitions |
| `/tmp/sausage_silhouette.png` | Black silhouette for checking readability |
| `/tmp/sausage_poses.png` | Joint overlay, wave and stride fitting poses |
| `/tmp/sausage_lineup.png` | One mesh with four palettes at about nine metres |

The lab rotates the model under fixed lighting. The skeleton overlay projects joints in front of the body. Wave and stride are static poses authored in the lab. The package provides the bind rig and a single rest frame.

## Elbow comparison

Run `blood run examples/sandbox_human -- --elbows` for the original isolated comparison.

The lab writes a PNG to `/tmp/sausage_elbows.png` and prints JSON with bind-pose mesh statistics and skipped draws. The first pair of rows compares a blended surface with two closed shells from the front. The second pair uses an oblique camera and 60° of forearm twist. Each column holds flexion constant. Compare the two constructions within a pair, since the view changes between pairs.

Look for the transition at rest, the inside crease at 45° and 90°, and loss of volume at the outside of the elbow at 120° and 145°. The fixtures use the same pivot, material, upper arm and wrist dimensions. Two explicit joint matrices isolate deformation from animation sampling and physics.
