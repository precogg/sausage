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

A model dropped into `assets/` works with nothing beside it. One file is up to three assets, each read by its name:

```blood
s.hero = platform.Render.load_mesh(platform.Assets.read("hero.glb")).raw           // the mesh, as GSM2
let rig = anim.Rig.decode(platform.Assets.read("hero.glb#anim"))?                   // the skeleton and all clips, as SSA1
let sockets = assets.read_sockets(platform.Assets.read("hero.glb#sockets"))?        // its empties, as JSON
```

- **Names.** `#anim` and `#sockets` are the endings of two new kinds, `assets.Kind.Anim` and `.Sockets`. So stand-ins, packing, near names, caching and hot reload know them without a rule of their own. The mesh has the plain name, so `AssetKey.mesh("hero.glb")` and a `.scope.toml` take it as they take a `.mesh`. In the folder each is a file of its own: an edit of a clip leaves the mesh as it is. A file on disk whose name ends in `#anim` is no asset.
- **A part is there only when the file has it:** `#anim` with a skeleton, `#sockets` with a socket, the mesh with a triangle. For one that is missing the game gets a stand-in (one joint that stands still; an empty list) and `assets.no_part` says what the model lacks.
- **Sources.** The buffers of a `.gltf`, and `hero.model.toml` whether it is there or not, are inputs of the model, so an edit, a new or a removed one cooks again. A buffer may be in another folder of `assets/`, but a path, a URI or a link that leads out of it is refused.
- **Hot reload.** `sausage dev` puts a new mesh under the id of the old one. A new skeleton, clip or socket runs `on_reload` again, as the runner does not know what the game made of it.

Settings for what the exporter does not know, all of them optional:

```toml
# assets/characters/walker.model.toml, for walker.glb or walker.gltf
bare_materials = ["visor", "glass"]   # no outline and no shadow; capitals do not matter
root_motion_joint = "hips"            # otherwise the first joint that moves on its parent

[clips.walk]
loops = true
stride = 2.4                          # metres in one cycle
cadence = 1.8                         # cycles in a second
```

A name that the model does not have is an error with the nearest one. The file itself can say the same as custom properties: `sausage_bare` on a material; `loops`, `stride` and `cadence` on a clip. A clip whose name ends in `-loop` loops too.

- **Axes and units.** glTF has +Y up, metres, and models that face +Z with their left at +X. A figure of the engine does too (`core.Quat.forward`, ADR 0024), and textures start at the top left in both. So nothing is turned. Blender's exporter makes this of a figure that faces -Y.
- **The mesh.** All meshes of the shown scene become one, each where its node has it. A mirrored node keeps its outside outside. Triangles, strips and fans are taken; points and lines are left out with a warning. Without normals each triangle is flat, with a warning. Each vertex keeps the 4 joints that pull most, of up to 8, and their weights are 65535 together. Bare triangles go last, and `GSM2.outlined` says where they start.
- **The skeleton.** The joints of all skins, parents first; the file may have them in any order. `SSA1` joints only turn, but a glTF joint may be scaled and hang from nodes that are none, as Blender's armature is. So each joint gets a frame of the same place and turn in the scene, and what is left of its transform goes into its inverse bind matrix. That is exact for a scale that is the same all ways, and for a mirror; `gltf.uneven_scale` warns of others. The bind pose is in the scene's metres and axes, so outlines are as wide as elsewhere.
- **A mesh without a skin** in a file with a skeleton goes with the joint it hangs from, or with the first one.
- **The clips.** Sampled at `anim.FPS` from the first key to the last, `STEP`, `LINEAR` and `CUBICSPLINE` alike. The last frame is the last key, so a loop closes, and a clip may get up to half a frame longer or shorter. Nodes above the skeleton count. A skeleton without clips has one, `rest`.
- **Sockets.** `assets.Socket { name, parent_joint, joint, local_pos, local_rot }` for each named node that holds no mesh, joint, camera or light. `socket.place()` is its transform on the joint.
- **Nothing in a file is trusted.** Each index, offset, stride, count, type, sparse part, tree and number is checked, and lengths have limits (8 million vertices, 10 million triangles, 10 minutes a clip, 4 million turns of joints). A diagnostic has the place in the JSON, such as `meshes[0].primitives[1].indices`.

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

- `sausage cook --json` has a `model` with the first asset of each `.glb` or `.gltf`: vertices, triangles, the split of outlined and bare ones, joints, the root motion joint, the clips with their names, frames, seconds and loops, the sockets, the names of the materials, and how many textures were left out. It is there when nothing changed too. `warnings` are apart from `diagnostics` and do not make `ok` false. Without `--json`, a model is one line. `sausage dev` tells the warnings of what it cooked as `cook_warning`.
- `rig.PoseMap.inspect()` prints the part↔joint mapping and frame-delta diagnostics as JSON; `PhysicsLines` continues to visualize live joint targets vs. actual orientations.

## Consequences

- Games can export skinned characters, multi-clip animations, and props directly from Blender as `.glb` into `assets/` and see them live in Sausage with zero external Python/Node conversion scripts.
- Active-ragdoll characters can blend authored upper/lower animation clips and modulate limb stiffness per joint while staying 100% pure Blood in Ring 1 and zero-allocation per tick.

## Checks

- `packages/cook/src/gltf_tests.blood` makes its files with `cook.GltfMaker`, in code: places, mirrors and materials of several meshes; 90,000 vertices; a figure under a turned armature of 0.01 scale with its joints out of order, against positions worked out by hand; the three ways between keys, and keys that change sign; the settings; 27 mistakes by their place; broken accessors; buffers outside of `assets/`. A figure and a set of props are cut after every byte, and have every byte changed in three ways: each is refused or read, and none stops the cooker.
- `examples/render_proof/src/gltf_gpu_tests.blood`: a skinned arm goes from a `.glb` in a folder through the cooker, `read`, `load_mesh`, `sample` and `skin` to a GPU, at four times of its clip. The picture is `/tmp/sausage_gltf_proof.png`.
- `examples/dev_proof -- --assets`: an edit of the numbers beside a `.gltf` changes the mesh in place, and half of them keeps the old one.
- By hand: a figure from Blender 5.2 with a scaled and moved armature, two actions, a box on a bone and an empty, as `.glb` and as `.gltf` with a `.bin`. The posed vertices reach as far as Blender's own in both clips, to 0.05 mm.
- `packages/anim` & `packages/rig` tests:
  - `JointMask` subtree construction and `Pose.blend_masked` exactness + `@budget(max_heap_allocs: 0)`.
  - `PoseMap` + `Doll.drive_pose` in `examples/sandbox_ragdoll`: drive a standing figure through a multi-frame authored clip with upper-body effort `1.0` and lower-body effort `0.25`, confirming joint angles track the clip within limits and zero heap allocations occur per tick.

## Limits

- **glTF extensions:** one that a file requires is refused (`gltf.unsupported_extension`), such as Draco (`KHR_draco_mesh_compression`) and meshopt, with the advice to export without compression. Only those that touch nothing we take are fine: `KHR_materials_*`, `KHR_texture_*`, `EXT_texture_*`, `KHR_lights_punctual`; and `KHR_mesh_quantization`, which is read. A `KHR_texture_transform` is not applied to the UVs.
- **Materials, textures and vertex colors are left out.** The report counts the textures. The game reads its pictures as `.png` files and makes the materials, one for each mesh it draws; a model of several materials has one mesh all the same.
- **24 frames a second only.** `SSA1` has no field for a rate, and `anim.Rig.sample` counts in `anim.FPS`. `fps` in the settings is refused with that reason unless it is 24. Another rate needs a new form of the file in `packages/anim`.
- **`STEP` keys** are blended over the one frame in which they change, as `sample` blends all frames.
- **One joint moves on its parent,** the root motion joint. Of others that do, only the turn is taken (`gltf.joint_slides`).
- **Morph targets and scale keys** are left out with a warning, and so are clips that move nodes above no joint, such as a door without a bone.
- **At most 255 joints,** and names of at most 32 bytes; longer ones are cut with a warning.
- **`JOINTS_2` and higher** are not read.
