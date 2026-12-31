# ADR 0039: glTF / `.glb` Asset Cooker and `anim` → `rig` Pose Drive Bridge

- **Date:** 2026-12-23
- **Status:** Accepted
- **Extended by:** [ADR 0109](0109-built-in-materials.md)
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

- `sausage cook --json` has a `model` with the first asset of each `.glb` or `.gltf`: vertices, triangles, the split of outlined and bare ones, joints, the root motion joint, the clips with their names, frames, seconds and loops, the sockets, the names of the materials, and how many textures were left out. It is there when nothing changed too. `warnings` are apart from `diagnostics` and do not make `ok` false. Without `--json`, a model is one line. `sausage dev` tells the warnings of what it cooked as `cook_warning`.
- `rig.PoseMap.inspect(blueprint)` gives each part's joint, the joints whose turns pass through it, the angle between their axes, and the joints that nothing follows, as JSON; `PhysicsLines` continues to visualize live joint targets vs. actual orientations.

## Consequences

- Games can export skinned characters, multi-clip animations, and props directly from Blender as `.glb` into `assets/` and see them live in Sausage with zero external Python/Node conversion scripts.
- Active-ragdoll characters can blend authored upper/lower animation clips and modulate limb stiffness per joint while staying 100% pure Blood in Ring 1 and zero-allocation per tick.

## Checks

- `packages/cook/src/gltf_tests.blood` makes its files with `cook.GltfMaker`, in code: places, mirrors and materials of several meshes; 90,000 vertices; a figure under a turned armature of 0.01 scale with its joints out of order, against positions worked out by hand; the three ways between keys, and keys that change sign; the settings; 27 mistakes by their place; broken accessors; buffers outside of `assets/`. A figure and a set of props are cut after every byte, and have every byte changed in three ways: each is refused or read, and none stops the cooker.
- `examples/render_proof/src/gltf_gpu_tests.blood`: a skinned arm goes from a `.glb` in a folder through the cooker, `read`, `load_mesh`, `sample` and `skin` to a GPU, at four times of its clip. The picture is `/tmp/sausage_gltf_proof.png`.
- `examples/dev_proof -- --assets`: an edit of the numbers beside a `.gltf` changes the mesh in place, and half of them keeps the old one.
- By hand: a figure from Blender 5.2 with a scaled and moved armature, two actions, a box on a bone and an empty, as `.glb` and as `.gltf` with a `.bin`. The posed vertices reach as far as Blender's own in both clips, to 0.05 mm.
- `packages/anim/src/mask_tests.blood`: masks, names, exact ends of a blend, the short way, no allocations.
- `packages/rig/src/pose_tests.blood`: 20 random skeletons and figures whose axes all differ, with joints left out, a part that follows none and stuck ones. At the bind pose every target is the rest, and in 400 random poses the skeleton and the driven figure are turned alike, there and back. Clamping for each kind of joint against 10,000 random turns, and past half a turn.
- `examples/sandbox_ragdoll`: a skeleton made in code, bound with its arms out and with three joints for the spine, waves above the hips and walks below. With the hips held and legs at a quarter of their strength, the joints are 1° from the clip in the mean and 3° at most. With limp legs those are 31° off and the arms as close as before. On the floor it stands on legs at a quarter and waves for ten seconds. `/tmp/sausage_sandbox_ragdoll_clips.png` has all three next to the clip.
- `examples/sandbox_ragdoll/src/model_tests.blood`: the same skeleton and clips as a `.glb` in centimetres with z up and its joints in reverse, cooked from a folder. The figure's targets are within 0.002 rad of those from code, and it follows them as closely.

## Limits

- **glTF extensions:** one that a file requires is refused (`gltf.unsupported_extension`), such as Draco (`KHR_draco_mesh_compression`) and meshopt, with the advice to export without compression. Only those that touch nothing we take are fine: `KHR_materials_*`, `KHR_texture_*`, `EXT_texture_*`, `KHR_lights_punctual`; and `KHR_mesh_quantization`, which is read. A `KHR_texture_transform` is not applied to the UVs.
- ~~Materials and textures are left out.~~ This remains the default. With `materials = true`, [ADR 0109](0109-built-in-materials.md) adds material groups and refuses required material or texture extensions. The report counts the textures. Colors of vertices are kept since [ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md). The game reads its pictures as files of their own and makes the materials, one for each mesh it draws; a model of several materials has one mesh all the same, and each of its objects can be read by name.
- **24 frames a second only.** `SSA1` has no field for a rate, and `anim.Rig.sample` counts in `anim.FPS`. `fps` in the settings is refused with that reason unless it is 24. Another rate needs a new form of the file in `packages/anim`.
- **`STEP` keys** are blended over the one frame in which they change, as `sample` blends all frames.
- **One joint moves on its parent,** the root motion joint. Of others that do, only the turn is taken (`gltf.joint_slides`).
- **Morph targets and scale keys** are left out with a warning, and so are clips that move nodes above no joint, such as a door without a bone.
- **At most 255 joints,** and names of at most 32 bytes; longer ones are cut with a warning.
- **`JOINTS_2` and higher** are not read.
- **A muscle holds a clip only as well as its `frequency`.** At 8 Hz a raised arm hangs 14° under the clip by its own weight, whatever its effort. Use about 25 Hz for limbs that follow clips.
- **A pose far past a range that is even on both sides changes ends** half a turn from its middle, where both are as near. One pose does not say which way it came.
- **`drive_pose` moves joints, not the figure.** The first part has no muscle; balance and travel are the game's.
- **`read_pose` keeps the skeleton's bone lengths.** Where the figure's joints are elsewhere, the mesh's limbs end elsewhere too.
