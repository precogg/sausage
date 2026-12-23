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

Extend `packages/anim` (Ring 1, pure Blood, `@budget(max_heap_allocs: 0)` steady state):
- **`anim.JointMask`:** Fixed-capacity or pre-allocated per-joint float weights `[0.0..1.0]` built once from joint names or subtree roots (`JointMask.from_subtree(rig, "spine", 1.0)`), validating joint names with `did_you_mean` diagnostics.
- **`anim.Pose.blend_masked(mut dst: Pose, overlay: Pose, weight: f32, mask: JointMask)`:** Shortest-path quaternion slerp per joint scaled by `weight * mask[j]` (and masked root offset blend), enabling upper-body action clips layered cleanly onto lower-body locomotion clips with zero heap allocations.
- **Clip lookup helper:** `Rig.clip_index(name: str) -> Option<u64>` and `Rig.joint_index(name: str) -> Option<u64>`.

### 3. `anim` → `rig` Target-Pose Bridge & Per-Joint Effort (`packages/rig`)

Extend `packages/rig` (Ring 1, zero `allow_ffi`) to bridge authored animations directly onto active-ragdoll Jolt motors:

```blood
/// Precomputed mapping from `rig.Blueprint` parts to `anim.Rig` joints (built once on load).
pub struct PoseMap {
    /// For each blueprint part index, the matching `anim.Rig` joint index (or NO_JOINT),
    /// plus the rest-frame alignment quaternion converting skeleton space into the part's joint frame.
    ...
}

/// Per-part motor effort multiplier (0.0 = limp, 1.0 = blueprint strength, >1.0 = boost).
pub struct EffortMask {
    pub weights: [f32; 64] = [1.0f32; 64]
}
```

- **`rig.PoseMap.build(blueprint: Blueprint, anim_rig: anim.Rig, aliases: [(str, str)]) -> PoseMap fails { core.Diagnostic }`:**
  - Matches blueprint part names to `anim.Rig` joint names (with optional explicit alias pairs), computes each part's rest-pose frame delta from the animation bind pose to the physics joint frame, and reports unmapped or misspelled names via `core.Diagnostic` (`rig.unknown_anim_joint`, `did_you_mean`).
- **`Doll.drive_pose(d: Doll, b: Blueprint, map: PoseMap, pose: anim.Pose, effort: f32, mask: EffortMask)`:**
  - For each motorized non-fixed part, converts the joint's local rotation in `pose` into the Jolt joint's target frame (clamping softly to `[j.min..j.max]`), scales `max_torque = j.strength * effort * mask.weights[i]`, and flushes all joint drives in a single batched `platform.Physics.drive_joints` call.
  - Also add **`Doll.drive_masked(d: Doll, b: Blueprint, effort: f32, pose: [core.V3], mask: EffortMask)`** so procedural angle poses gain per-joint effort control too.
  - Guarded by `@budget(max_heap_allocs: 0)` in private test wrappers.

### 4. Observability

- `sausage cook --json` reports cooked `.glb` vertex/triangle counts, outlined/bare index split, joint count, clip list (names + frame counts + durations), and extracted socket names.
- `rig.PoseMap.inspect()` prints the part↔joint mapping and frame-delta diagnostics as JSON; `PhysicsLines` continues to visualize live joint targets vs. actual orientations.

## Consequences

- Games can export skinned characters, multi-clip animations, and props directly from Blender as `.glb` into `assets/` and see them live in Sausage with zero external Python/Node conversion scripts.
- Active-ragdoll characters can blend authored upper/lower animation clips and modulate limb stiffness per joint while staying 100% pure Blood in Ring 1 and zero-allocation per tick.

## Checks

- `packages/cook` unit tests:
  - Synthesize valid minimal `.glb` fixtures (static mesh, dual-UV outlined+bare mesh, 4-bone skinned mesh with 2 clips + empty sockets) and verify cooked `GSM2` passes `render.check_mesh`, `SSA1` passes `anim.Rig.decode`, outlined/bare indices split accurately, and invalid glTFs emit structured `core.Diagnostic`.
  - Verify incremental re-cook when either `.glb` or sibling `.model.toml` changes.
- `packages/anim` & `packages/rig` tests:
  - `JointMask` subtree construction and `Pose.blend_masked` exactness + `@budget(max_heap_allocs: 0)`.
  - `PoseMap` + `Doll.drive_pose` in `examples/sandbox_ragdoll`: drive a standing figure through a multi-frame authored clip with upper-body effort `1.0` and lower-body effort `0.25`, confirming joint angles track the clip within limits and zero heap allocations occur per tick.

## Limits

- **glTF extensions:** v1 supports core glTF 2.0 (uncompressed binary buffers, `LINEAR`/`STEP`/`CUBICSPLINE` TRS tracks, up to 4 bone influences per vertex). Draco mesh compression (`KHR_draco_mesh_compression`) and KTX2 basis textures are refused with a clear diagnostic suggesting exporting standard uncompressed `.glb`.
- **Morph targets / blend shapes:** Ignored with a non-fatal cook warning in v1.
- **Scale animation tracks:** Ignored in `SSA1` (rigid joint rotations + root translation only); non-uniform bone scale animations are deferred until a game needs them.
