# ADR 0039: glTF / `.glb` Asset Cooker and `anim` → `rig` Pose Drive Bridge

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0017](0017-asset-files.md), [ADR 0024](0024-figures-as-text-files.md)
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0012](0012-articulated-physics.md)

## Context

Sausage already defines clean cooked binary formats for static/skinned meshes (`GSM2` in [mesh.blood](../../packages/render/src/mesh.blood)) and skeletal animations (`SSA1` in [rig.blood](../../packages/anim/src/rig.blood)), as well as text-authored physics figures (`packages/rig`, [ADR 0024](0024-figures-as-text-files.md)). Two gaps currently block real authored 3D characters and props from moving seamlessly from DCC tools (Blender) into Sausage:

1. **No `.glb`/`.gltf` cooker:** [ADR 0017](0017-asset-files.md) explicitly notes *"There is no exporter for meshes."* Today `.mesh` and `.anim` files must be written by hand or via custom external scripts. Real character pipelines export `.glb` assets containing smooth/sharp normals, dual UV channels (`UV0` + `UV1`), 4-joint skinning weights, outlined vs. bare submeshes, multi-clip 24/60 fps animations, and named empty/socket nodes.
2. **No `anim` → `rig` bridge or per-joint effort mask:** [ADR 0024](0024-figures-as-text-files.md) notes *"There is no way yet to follow a clip of `packages/anim`"* and *"`drive` and `drive_to` have one effort for all joints."* Active-ragdoll characters need to sample blended/layered authored clips (e.g., an upper-body action clip layered over a lower-body locomotion clip) and drive Jolt joint motors with per-joint effort weights (e.g., limp legs while arms keep reaching, or stiff torso with relaxed wrists).

## Decision

### 1. Pure-Blood glTF 2.0 (`.glb` / `.gltf`) Cooker (`packages/cook` + `packages/assets`)

Implement a zero-FFI Ring 1 glTF 2.0 binary (`.glb`) and JSON+bin (`.gltf`) reader and cooker in `packages/cook`:

- **Asset cooking model:**
  - Any `*.glb` in `assets/` is a first-class cooked asset kind (`assets.Kind.Model` or emitting cooked `.mesh` + `.anim` payloads addressable cleanly via `platform.Assets.read`, e.g., `"hero.glb"` for the cooked mesh and `"hero.glb#anim"` / companion `.anim` + `"hero.glb#sockets"` metadata, or an explicit `.model.toml` recipe when combining/overriding clips and material flags).
  - Keeping a single `.glb` drop-in workflow as the default (zero sidecar required) while allowing an optional sibling `<name>.model.toml` sidecar for overrides honors Postel's Law:

```toml
# Optional sibling: assets/characters/runner.model.toml
fps = 24
bare_materials = ["visor", "glass", "lens"]   # submeshes placed after `outlined` indices
root_motion_joint = "hips"

[clips.run]
loops = true
stride = 2.4
cadence = 1.8
```

- **Cooked `.mesh` (`GSM2`) extraction:**
  - Reads `POSITION`, `NORMAL` (preserving authored split/sharp normals; generates flat normals with a warning diagnostic only when absent), `TEXCOORD_0` (`uv0`), `TEXCOORD_1` (`uv1`, defaults to `(0, 0)` when absent), `JOINTS_0` (u8/u16 → 4×u8), and `WEIGHTS_0` (f32/u8/u16 → normalized 4×u16 summing to `65535`).
  - **Outlined vs. bare index partitioning:** Primitives whose glTF material name matches `bare_materials` or carries `extras.sausage_bare = true` are emitted after all outlined primitives, setting `GSM2.outlined` to the exact split index—so visors, faces behind glass, and unoutlined parts automatically skip outline and shadow-casting passes.
  - Validates finite coordinates, valid triangle index counts, joint count ≤ 255, and normalized skin weights; rejects invalid files with actionable `core.Diagnostic` (`gltf.bad_magic`, `gltf.unsupported_extension`, `gltf.too_many_joints`, `gltf.missing_positions`).
- **Cooked `.anim` (`SSA1`) extraction:**
  - Extracts the glTF `skin` joint hierarchy in parent-before-child topological order, computing each joint's rest `offset` and `inverse_bind` (`anim.Affine`).
  - Resamples every glTF animation clip's joint rotation and root translation tracks (`STEP` / `LINEAR` / `CUBICSPLINE`) at the configured FPS (default `anim.FPS = 24.0`, supporting `60.0` via sidecar) into `SSA1` packed frames (`16-bit` normalized quaternions + `f32` root offset).
  - Preserves clip names, loop flags, and locomotion `stride`/`cadence` metadata from the optional `.model.toml` sidecar (or glTF `extras`).
- **Socket / Empty node extraction:**
  - Named non-mesh transform nodes parented to joints or the scene root (e.g., `socket_hand_r`, `socket_head`, `attach_top`) are emitted as a lightweight JSON socket table (`name`, `parent_joint`, `local_pos`, `local_rot`) so games and future `packages/scene` blueprints can attach props/emitters without hardcoding offsets.
- **Hot-reload & stand-in:**
  - Re-exporting a `.glb` from Blender (or editing its `.model.toml` sidecar) incrementally re-cooks and hot-swaps the mesh/animation live in `sausage dev` ([ADR 0017](0017-asset-files.md)). Broken files keep the previous version live under the amber bar.

### 2. Layered Pose Blending & Masks (`packages/anim`)

- **`anim.JointMask`:** a weight from 0 to 1 for each joint, built once: `JointMask.all(rig, w)`, `JointMask.from_subtree(rig, "spine", w)`, then `set_below` and `set_joint` for exceptions. Unknown names give `anim.unknown_joint` with `did_you_mean`.
- **`Pose.blend_masked(mut dst, overlay, weight, mask)`:** turns each joint `weight * mask` of the short way to the overlay. 0 and 1 are exact. The root offset takes the weight of the rig's root motion joint. It allocates nothing.
- **`Rig.clip_index(name)`** and **`Rig.joint_index(name)`**. `clip_index` also finds `name-loop`, after an exact match; `Rig.clip` is the same and stays.

### 3. `anim` → `rig` Target-Pose Bridge & Per-Joint Effort (`packages/rig`)

```blood
// When the figure and the skeleton load:
let map = rig.PoseMap.build(plan, skeleton, [("chest", "Spine2"), ("hat", "")])?
let effort = rig.EffortMask {}
effort.set_below(plan, "left_thigh", 0.25f32)?
// Each tick, before step:
skeleton.sample(walk, seconds, mut pose)
skeleton.sample(wave, seconds, mut over)
pose.blend_masked(over, 1.0f32, upper)
doll.drive_pose(plan, map, pose, 1.0f32, effort)
```

- **The frames.** Each mapped part is turned from its rest as its joint is turned from the skeleton's rest, both seen from outside: `turned = joint_now * joint_rest⁻¹`. A joint's target is then `frame⁻¹ * turned_parent⁻¹ * turned_part * frame`, in the joint's own axes (`JointDrive.body_space` 0), where its limits are too. No axes need to be lined up by hand, and the turns of joints that the figure lacks go into the next part below. At the skeleton's rest every target is the figure's rest.
- **`PoseMap.build(blueprint, skeleton, aliases)`** takes the bind pose as the skeleton's rest, so both must stand alike and face +z. **`PoseMap.build_at(…, rest)`** is for those that do not, such as a skeleton bound with its arms out and a figure whose arms hang: `rest` is the pose in which it stands like the figure.
- **Names** match without regard to capitals, separators, a prefix before `:` and where the side is written: `left_thigh` is `Rig:Thigh.L`. Every part needs a joint (`rig.unknown_anim_joint`), so a misspelled one is not lost. An alias to an empty name says that a part follows none, and it goes where the blueprint holds it. Parts on a fixed joint need no alias; the first part must have a joint.
- **Limits.** `Joint.clamped` takes the nearest turn that the joint can make: a hinge's by angle, a ball's twist and swing one by one, the swing in the same cone or pyramid that Jolt uses. Angles are compared on the circle, so a knee sent past half a turn stays bent instead of going straight.
- **`Doll.drive_pose`** and **`Doll.drive_masked`** (angles, as in `drive_to`) take an `EffortMask`, whose weights multiply `strength`. It is a `Vec` in which what is missing counts as 1, because an array of 64 cannot be kept in a game's state. All drives go in one call, and nothing allocates.
- **`PoseMap.read_pose`** is the way back: the skeleton's pose in the world where the bodies are, to draw a skinned mesh on a figure. Joints that no part follows keep the turns the pose came with.
- **`PoseMap.check(blueprint, pose)`** gives `rig.stale_pose_map` when one of them was replaced. `drive_pose` then holds the blueprint's stance.
- **No target speed.** `Motor.Both` with the clip's speed was tried without gravity: at 25 Hz the mean lag went from 0.24° to 0.17° above the hips, and at 8 Hz with a clip three times as fast from 14.1° to 14.3°. That was not worth a second pose in the call.

### 4. Observability

- `sausage cook --json` reports cooked `.glb` vertex/triangle counts, outlined/bare index split, joint count, clip list (names + frame counts + durations), and extracted socket names.
- `rig.PoseMap.inspect(blueprint)` gives each part's joint, the joints whose turns pass through it, the angle between their axes, and the joints that nothing follows, as JSON; `PhysicsLines` continues to visualize live joint targets vs. actual orientations.

## Consequences

- Games can export skinned characters, multi-clip animations, and props directly from Blender as `.glb` into `assets/` and see them live in Sausage with zero external Python/Node conversion scripts.
- Active-ragdoll characters can blend authored upper/lower animation clips and modulate limb stiffness per joint while staying 100% pure Blood in Ring 1 and zero-allocation per tick.

## Checks

- `packages/cook` unit tests:
  - Synthesize valid minimal `.glb` fixtures (static mesh, dual-UV outlined+bare mesh, 4-bone skinned mesh with 2 clips + empty sockets) and verify cooked `GSM2` passes `render.check_mesh`, `SSA1` passes `anim.Rig.decode`, outlined/bare indices split accurately, and invalid glTFs emit structured `core.Diagnostic`.
  - Verify incremental re-cook when either `.glb` or sibling `.model.toml` changes.
- `packages/anim/src/mask_tests.blood`: masks, names, exact ends of a blend, the short way, no allocations.
- `packages/rig/src/pose_tests.blood`: 20 random skeletons and figures whose axes all differ, with joints left out, a part that follows none and stuck ones. At the bind pose every target is the rest, and in 400 random poses the skeleton and the driven figure are turned alike, there and back. Clamping for each kind of joint against 10,000 random turns, and past half a turn.
- `examples/sandbox_ragdoll`: a skeleton made in code, bound with its arms out and with three joints for the spine, waves above the hips and walks below. With the hips held and legs at a quarter of their strength, the joints are 1° from the clip in the mean and 3° at most. With limp legs those are 31° off and the arms as close as before. On the floor it stands on legs at a quarter and waves for ten seconds. `/tmp/sausage_sandbox_ragdoll_clips.png` has all three next to the clip.

## Limits

- **glTF extensions:** v1 supports core glTF 2.0 (uncompressed binary buffers, `LINEAR`/`STEP`/`CUBICSPLINE` TRS tracks, up to 4 bone influences per vertex). Draco mesh compression (`KHR_draco_mesh_compression`) and KTX2 basis textures are refused with a clear diagnostic suggesting exporting standard uncompressed `.glb`.
- **Morph targets / blend shapes:** Ignored with a non-fatal cook warning in v1.
- **Scale animation tracks:** Ignored in `SSA1` (rigid joint rotations + root translation only); non-uniform bone scale animations are deferred until a game needs them.
- **A muscle holds a clip only as well as its `frequency`.** At 8 Hz a raised arm hangs 14° under the clip by its own weight, whatever its effort. Use about 25 Hz for limbs that follow clips.
- **A pose far past a range that is even on both sides changes ends** half a turn from its middle, where both are as near. One pose does not say which way it came.
- **`drive_pose` moves joints, not the figure.** The first part has no muscle; balance and travel are the game's.
- **`read_pose` keeps the skeleton's bone lengths.** Where the figure's joints are elsewhere, the mesh's limbs end elsewhere too.
