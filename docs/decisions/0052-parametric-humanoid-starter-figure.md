# ADR 0052: Parametric Humanoid Starter Figure (`packages/human`)

- **Date:** 2026-12-24
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user
- **Built:** yes
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0017](0017-asset-files.md), [ADR 0024](0024-figures-as-text-files.md), [ADR 0038](0038-procedural-geometry-and-parametric-layout.md), [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md), [ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md)

## Context

Most 3D prototypes, labs, and games need a readable, articulated human figure on day one. Today a Sausage project has two options:

1. **Primitive ragdoll parts** ([examples/sandbox_ragdoll/figure.rig.toml](../../examples/sandbox_ragdoll/figure.rig.toml), [games/ragball/assets/player.rig.toml](../../games/ragball/assets/player.rig.toml)): quick to stand up in Jolt, but rendered as separate boxes, capsules, and spheres with no continuous skinned mesh, face, outfit, or starter animation library.
2. **External DCC pipeline (Blender → `.glb`)**: flexible for bespoke hero art, but heavy to bootstrap and opaque to text-first / agent-driven iteration.

Meanwhile, our driver game proved that a stylized humanoid does **not** require opaque artist-only binary assets: a 22-bone humanoid skeleton, superellipse-lofted cross sections in joint space, 4×4 nearest-filtered palette swatches, modular eyes/hands/wearables, compact pose-data animations, and a synchronized 15-part active-ragdoll rig can all be driven from small parametric specs.

Extracting the **strictly game-agnostic** core of that pattern into the engine gives Sausage a built-in humanoid standard (analogous to Unreal's Mannequin plus a stylized character customizer) that fits Sausage's principles: pure Blood, text-first, zero Blender dependency, zero binary blobs in the engine repository, hot-reloadable in `sausage dev`, and directly compatible with external `.glb` characters and animations.

**Target visual bar:** *Wobbly Life*, *Overcooked*, *Human: Fall Flat*, and *Fall Guys*—deliberate, tactile, toy-like stylized craft that holds up both in close-up character-creator portraits and in chaotic 4-player physics couch play. The starter mesh must **not** read as programmer primitives (raw spheres, uniform tubes, or painted capsules); every silhouette, clothing edge, joint bend, face, and hat should feel ready to ship in a silly co-op party game out of the box.

## Decision

Add a Ring 1 engine package **`packages/human`** backed by a small Ring 0 skinning extension in **`packages/geo`**. Every concept in `packages/human` is strictly game-agnostic—zero sports, combat, or genre-specific equipment or terminology enters `packages/`.

### 1. Prerequisite in `packages/geo` (Ring 0): Skinned `GSM2` and Superellipse Lofts

[ADR 0038](0038-procedural-geometry-and-parametric-layout.md) intentionally deferred skinned procedural meshes (`to_gsm2()` writes zeroed joint bytes). `packages/geo` gains two minimal, general-purpose additions while remaining strictly Ring 0 (`caps: []`, depends only on `packages/core`):

- **Per-vertex skin weights:** `geo.Vertex` adds `joints: [u8; 4]` and `weights: [u16; 4]` (defaulting to `[0, 0, 0, 0]` / `[0, 0, 0, 0]` so existing callers are unchanged), plus `MeshBuilder.set_skin(joints, weights)` for assigning weights to a part.
- **`MeshBuilder.to_gsm2_skinned(joint_count: u32) -> Vec<u8> fails { core.Diagnostic }`:** emits the exact `GSM2` format read by [packages/render/src/mesh.blood](../../packages/render/src/mesh.blood) with `joints = joint_count`. Validates that `joint_count` is `1..=255`, every referenced joint index is `< joint_count`, and every skinned vertex has a positive weight sum (normalized to `65535`). `to_gsm2()` remains unchanged for static geometry.
- **Rings and lofts.** A `geo.LoftRing` holds an ordered loop of vertices. `LoftRing.superellipse` samples a center, two oriented radius vectors and a row-specific power (1 is elliptic, below 1 is squarer). `MeshBuilder.add_loft` bridges equal-sized rings and optionally caps convex ends. The caller can edit individual positions, UVs and influences before bridging. Changing the center and axes along the loft gives curvature and tilt. The human profiles control independent front/back and left/right extents, quadrant roundness and localized offsets such as cheeks and toe kick.
- **Shading and topology.** Preserve geometric continuity across palette splits. Duplicate render vertices for different swatches with matching positions and weights, smooth normals across color changes and split them at intentional creases. Check each closed shell for exactly two oppositely directed faces per edge after positional welding. Balanced edge counts alone can hide duplicate surfaces. Also check winding, collapsed faces and visible seams under deformation.

### 2. Package Boundary: `packages/human` (Ring 1)

- **Ring 1** (`caps: []`, zero `allow_ffi`). Depends on `core`, `geo`, `platform`, `anim`, `rig`, `assets`, `toml`, and `image`.
- Update `AGENTS.md` Hard Invariant #2 to include `packages/human` in Ring 1.
- Register `.human.toml` in `packages/assets` (`Kind.Data`) and validate it in `packages/cook` at cook time, matching `.look.toml`, `.cam.toml`, and `.vfx.toml`.

### 3. Canonical 22-Bone Skeleton and Standard Sockets

`packages/human` defines one canonical humanoid skeleton (+Y up, +Z forward, +X left, metres, standing with arms hanging in a slight A-pose):

```text
Root (non-deform, at origin — root motion anchor)
└ Hips ─ Spine ─ Chest ─ Neck ─ Head
          Chest ─ {Left,Right}Shoulder ─ UpperArm ─ LowerArm ─ Hand
  Hips ─ {Left,Right}UpperLeg ─ LowerLeg ─ Foot ─ Toes
```

- **Interoperability.** Matching names provide candidate correspondences. Verify hierarchy, coordinate basis, bind transforms, scale and socket frames before sharing clips directly. Calibrate differences explicitly through retargeting.

- **Standard sockets** (returned as `Vec<assets.Socket>`, the same type as `.glb#sockets` in [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md)):

| Socket | Parent Joint | Purpose |
|---|---|---|
| `head_top` | `Head` | Hats, headwear, crowns |
| `face` | `Head` | Eyes/brows, glasses, masks |
| `chin` | `Head` | Facial hair |
| `back` | `Chest` | Backpacks, capes, packs/wings |
| `chest_front` | `Chest` | Badges, harnesses, straps |
| `waist` | `Hips` | Belts, pouches, waist props |
| `left_hand`, `right_hand` | `LeftHand`, `RightHand` | Held tools/items or swappable hand meshes |
| `left_wrist`, `right_wrist` | `LeftLowerArm`, `RightLowerArm` | Cuffs, bands, watches |

### 4. Dual-Parity Authoring: `.human.toml` and `human.Spec`

A character is authored either in text (`.human.toml`) or directly in Blood (`human.Spec`) with one canonical representation:

```toml
# assets/hero.human.toml
preset = "wobbly"            # standard | wobbly | lean | stocky | big
wearables = ["hat:chef", "gear:glasses", "gear:backpack"]
clips = ["idle", "walk", "run", "sprint", "jump", "fall", "get_up_front", "wave"]
height = 1.65                # metres (optional override)

[proportions]
head_scale = 1.15
chest_w = 1.05
leg_len = 0.85
belly = 1.08
heavy = 0.0                  # continuous thickness blend (0..1)
muscle = 0.0                 # continuous athletic bulk (0..1)

[outfit]
top = "hoodie"               # tee | hoodie | jacket | overalls | apron | bare
bottom = "pants"             # pants | shorts | cuffed
shoes = "sneakers"           # sneakers | boots | slip_on | bare

[palette]
skin = "tan"                 # named preset or "#c68c5a" / "c68c5a"
top = "#2b59c3"
top_accent = "#f2c230"
bottom = "#262b38"
socks = "#f5f5f5"
shoes = "#e63946"
sole = "#f5f5f5"
hair = "#4a3020"

[face]
eyes = "classic"             # classic | bold | bright | cool | googly
mood = "happy"               # neutral | happy | focused | shocked | panic | dazed | silly | blink
nose = "button"              # none | button | round
blush = true

[hands]
mode = "swappable"           # built_in | swappable (omits hands from body mesh)
default = "open"             # fist | open | cup | point | pinch
```

In Blood:

```blood
let spec = human.parse(platform.Assets.read("hero.human.toml"))?   // or human.Spec.preset(.Wobbly)
let built = human.build(spec)?
// built.mesh: Vec<u8>                -- skinned GSM2 body mesh
// built.palette_png: Vec<u8>         -- 64x64 4x4 swatch palette PNG
// built.rig: anim.Rig                -- 22-bone skeleton + requested starter clips
// built.physics: rig.Blueprint       -- synchronized 15-part active-ragdoll blueprint
// built.pose_map: rig.PoseMap        -- pre-bound anim -> rig PoseMap
// built.sockets: Vec<assets.Socket>  -- standard attachment transforms
// built.parts: Vec<human.PartMesh>   -- face, wearables, and swappable hand GSM2 meshes
```

#### Mesh Craft & Silhouette Standards (No Programmer Primitives)

Start with Wobbly. Judge the clay surface and black silhouette from the front, side and three-quarter view before adding detail. Shape the brow, jaw, ribcage, lower back, belly, calf and wrist independently. Use a provisional 6,200–10,400 triangles for the dressed reference including hands and shoes. Spend most detail on faces, hands, shoes and the silhouette. Measure the real renderer before setting budgets. Generate lower resolutions from the same profiles while preserving landmarks, weights and contact points.

- **Sculpted head, never a raw sphere:** Squarish-oval stylized head loft with subtle brow plane, soft jaw/cheek taper, sculpted rounded ears (toggleable), and clean crown curvature so hats, glasses, beards, and faces seat cleanly on the surface without floating.
- **Real garment geometry, not painted tubes:** Clothing edges are modeled as physical 1–2 cm geometric steps and bevels (rolled collar, hem lip, sleeve cuffs, waistband, pant cuffs, hoodie hood + front pocket, overalls straps + buttons, apron bib + waist ties) so rim light and Sausage's ink outline pick up garments crisply.
- **Articulated shoes & sculpted hands:** Shoes have a rounded toe box, inset contrasting midsole, heel counter, and subtle toe kick; hands have a rounded wrist heel (so rotating the wrist never exposes a flat cut or hollow cuff) and a distinct thumb/palm silhouette rather than a sphere.
- **Deformation trials.** Compare a continuous weighted elbow with overlapping rounded shells at 0°, 45°, 90°, 120° and 145°, then repeat with twist and ink. Linear blend skinning loses volume in deep bends. Choose construction per region from the evidence. Start with a rigid head, distributed spine weights, rounded shoulder and hip transitions, a wrist heel seated inside the cuff, and an articulated toe. Test gaps, intersections and pinching in motion.

- **Normal & crease discipline:** Smooth normals across curved limbs, torso, and cheeks with intentional crease breaks (~50°) at cuffs, hems, brims, and shoe soles. No feature thinner than ~2.5 cm that gets swallowed by the cel ink outline.
- **Five curated body presets:**
  - `Standard` (~1.80 m): balanced stylized toy human.
  - `Wobbly` (~1.55 m): cozy *Wobbly Life* / *Overcooked* / *Fall Guys* silhouette—larger head, softly tapered bean-ish torso, sturdy shorter limbs.
  - `Lean` (~2.05 m): lanky slapstick ragdoll with long arms and legs.
  - `Stocky` (~1.65 m): compact, broad-shouldered build.
  - `Big` (~1.90 m): hulking cartoon heavy (~1.8× torso width).

#### Single Source of Truth for Visual Mesh and Active-Ragdoll Physics

Resolve preset and sliders once into body measurements and landmarks in metres. Include chin, shoulder, elbow, wrist, hip, ankle, heel, sole and toe positions, surface radii and clearances. Enforce relationships such as head size, neck support and shoulder clearance here. Skeleton, garment profiles, sockets, collider frames and gait geometry consume this same result. In particular, derive both outputs together.

1. **The skinned `GSM2` body mesh** (including the selected `outfit` silhouette: `tee`, `hoodie`, `jacket`, `overalls`, `apron`, or `bare` mannequin).
2. **The 15-part `rig.Blueprint`** (`Hips`, `Chest`, `Head`, `{Left,Right}UpperArm/LowerArm/Hand`, `{Left,Right}UpperLeg/LowerLeg/Foot`): capsule/box/sphere sizes, centers, joint frames, and scaled masses come directly from the generated skeleton and limb radii, with default `apart` pairs and joint limits.

Because both come from the same proportions, resizing a leg, widening the chest, or choosing `Wobbly` keeps visual limbs and Jolt physics colliders aligned without manual `.rig.toml` retuning.

#### Generic 4×4 Palette Swatch Contract

Every face of the body and built-in wearables writes its UV0 to the exact center of a cell in a **4×4 grid (64×64 PNG, 16×16 px swatches, nearest-filtered)**:

| Index | Slot | Index | Slot |
|---|---|---|---|
| 0 | `top` | 8 | `eyes` |
| 1 | `top_accent` | 9 | `eye_glint` |
| 2 | `bottom` | 10 | `hair` |
| 3 | `bottom_accent` | 11 | `hair_accent` |
| 4 | `socks` | 12 | `gloves` |
| 5 | `shoes` | 13 | `accent_a` |
| 6 | `sole` | 14 | `accent_b` |
| 7 | `skin` | 15 | `ink` |

Recoloring skin tone, clothes, hair, or accessories at runtime requires only generating a new 64×64 palette texture (`human.palette_png(spec.palette)`)—zero mesh rebuilds.

### 5. Expressive Faces, Grab-Ready Hands, and Party-Game Wardrobe

- **Face (`face` socket, `Group.Bare`):**
  - 5 eye styles (`Classic`, `Bold`, `Bright`, `Cool`, `Googly`) + brows + matching expressive mouths across 8 moods (`Neutral`, `Happy`, `Focused`, `Shocked`, `Panic`, `Dazed`, `Silly`, `Blink`), plus optional button/round nose and cheek blush.
  - Marked `Bare` (no ink outline, no shadow casting) so expressions stay sharp at both portrait and couch-camera distances.
  - Games can pre-load mood meshes for a style and snap between `Neutral` → `Blink` → `Panic` (when flung in ragdoll) or `Happy` (on celebration) in O(1) by switching mesh ID.
- **Grab-ready swappable hands (`left_hand` / `right_hand` sockets):** `Fist`, `Open`, `Cup`, `Point`, `Pinch`, scaled to the body's `hand_s` and rounded at the wrist pivot so grabbing, carrying, and throwing props (*Human: Fall Flat* / *Overcooked* style) reads cleanly at any wrist angle. Physics retains the hand sphere collider regardless of visual pose.
- **Built-in starter wardrobe ("silly games with friends" closet):** procedural `geo` parts fitted directly to the body's live head/torso/limb dimensions and emitted in socket-local space (sharing the 4×4 palette contract):
  - **Headwear (`head_top`):** `hat:cap`, `hat:beanie`, `hat:chef`, `hat:crown`, `hat:top_hat`, `hat:hard_hat`, `hat:bucket`, `hat:cowboy`, `hat:party_cone`, `hat:headband`
  - **Hair (`head_top`):** `hair:short`, `hair:curly`, `hair:bob`, `hair:ponytail`, `hair:flow`, `hair:locs`, `hair:braids`, `hair:mohawk`, `hair:bun`
  - **Facial hair (`chin`):** `face:mustache`, `face:handlebar`, `face:goatee`, `face:beard`, `face:long_beard`
  - **Facewear (`face`):** `gear:glasses`, `gear:sunglasses`, `gear:goggles`, `gear:eye_patch`, `gear:bandit_mask`, `gear:clown_nose`
  - **Body & limb wearables:** `gear:backpack`, `gear:cape`, `gear:scarf`, `gear:wristband_left`, `gear:wristband_right`, `gear:gloves`
- **Game-owned extensions:** Games attach custom `.glb` or `geo` props to any standard socket (for example, a jetpack on `back` or genre-specific headgear on `head_top`) using the exact same `assets.Socket` placement path, and may append extra collider shapes to `built.physics` parts before calling `plan.stand(...)`.

### 6. Pure-Blood Procedural Animation DSL and Starter Clips

Rather than checking binary `.glb` animation packs into the engine repository, `packages/human` authors starter clips as compact pose data in pure Blood:

- World-relative posing helpers (`leg`, `arm`, `axial`, `layer`, `override`, `mirror`, `cycle`) operating on the 22-bone skeleton.
- Use the gait solver from the prototype as a starting point. Choose speed, step rate, contact duration and reach, solve pelvis travel from stance force and ballistic flight, plant the stance ankle with two-bone IK and roll onto the toe. Author swing clearance and tuck separately. Keep jump height under physics control.
- Bake anticipation, holds, overshoot and settling into curves. Offset pelvis, chest, arms, hands and head in phase. Give Wobbly a bounce, Lean a long springy stride, Stocky short quick steps and Big a deliberate weight transfer. Evaluate phase-dependent muscle strength separately from clip playback.
- Retain per-foot intervals for approach, plant, toe roll, swing and flight alongside the clip in `human`. Use these for transition timing and drift tests. For a two-step cycle, `Clip.cadence = steps_per_second / 2` and `Clip.stride = speed / cadence`. Reconcile these with the baked loop duration, including its duplicated endpoint.
- SSA1 stores one translation. Initially designate Hips as the translated joint and supply horizontal travel through the controller. Preserve vertical bob and lateral sway. Independent Root and Hips translations require a separate trajectory or a future format change.

- Bakes directly into standard `anim.Rig` (`SSA1`, 24 fps) frames.
- **Starter clip set:**
  - Loops: `idle`, `walk`, `run`, `sprint`, `backpedal`, `shuffle_left`, `shuffle_right`, `fall`
  - One-shots: `jump`, `land`, `get_up_front`, `get_up_back`, `wave`, `celebrate`
- Passing `clips = []` emits a single `rest` frame for games supplying all clips via `.glb#anim`.

### 7. High-Quality Retargeting from Mixamo and Standard Sources (`anim.RetargetMap`)

Because importing Mixamo (converted to `.glb`), Unreal Mannequin, VRM/Godot, Quaternius, KayKit, and mocap-derived `.glb` clips onto `packages/human` (and custom skeletons) will be one of the most common workflows in Sausage, retargeting must be first-class—not a naive local-rotation copy that breaks on T-pose mismatches, floating feet, or wide torsos.

#### Animation-Only `.glb` Cooking (`packages/cook`)

Extend [gltf_scene.blood](../../packages/cook/src/gltf_scene.blood) so a glTF file with `animations` and a bone node hierarchy—but **no `skins` or `meshes`** (such as Mixamo "Without Skin" clips converted to `.glb`)—still cooks cleanly into `clip.glb#anim`. Existing skinned models behave identically.

#### Skeleton-to-Skeleton Retargeting (`packages/anim`)

Add `anim.RetargetMap` (Ring 1, pure Blood) using the same world-space delta model proven in `rig.PoseMap` ([ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md)), plus the specific fixes that eliminate common retargeting artifacts:

```blood
let src = anim.Rig.decode(platform.Assets.read("mixamo_pack.glb#anim"))?
let map = anim.RetargetMap.build(src, built.rig, anim.RetargetOptions {
    profile: .Auto,                // Auto | Mixamo | UeMannequin | Humanoid | Rigify
    root_motion: .InPlace,         // Keep | TransferToRoot | InPlace (computes stride/cadence)
    foot_lock: true,               // stance-phase ground clamp + 2-bone analytical leg IK
    arm_clearance_deg: 0.0f32,     // auto-derived from torso width when 0, or explicit offset
})?

// Either bake once at load time (zero runtime cost, works with standard Rig.sample):
built.rig.append_retargeted(src, map, ["Walk", "Run", "Jump"])?
// Or retarget live with @budget(max_heap_allocs: 0):
map.apply(src, src_pose, mut dst_pose)
```

Six design targets to verify with calibrated fixtures for `anim.RetargetMap`:

1. **Bone-roll independence & rest-stance alignment (T-pose ↔ A-pose):**
   - Transfer world-space rotation deltas from a calibrated reference pose. Align facing, chain directions, twist axes and units first. Bone directions alone leave roll ambiguous. Allow explicit rest and facing overrides and report underdetermined calibrations. Frame zero can be an action pose.

2. **Multi-bone chain composition (no stiff spines):**
   - Mixamo has 3 spine bones (`Spine`, `Spine1`, `Spine2`); UE5 has 3–5; `human` has 2 (`Spine`, `Chest`). Because deltas are taken in world space at each mapped joint, intermediate unmapped bones (`Spine1`, extra neck bones, twist bones) automatically compose into the next mapped joint instead of being dropped, preserving full torso lean and twist.
   - Unmapped extremities (Mixamo's 30 finger bones, UE twist bones) are ignored cleanly without polluting parent rotations.
3. **Standard naming profiles with zero silent drops:**
   - Built-in alias tables for `Mixamo` (stripping `mixamorig:` / `mixamorig1:` prefixes; mapping `LeftArm`/`LeftForeArm`/`LeftUpLeg`/`LeftLeg`/`LeftToeBase`), `UeMannequin` (`pelvis`, `spine_01..03`, `clavicle_l`, `upperarm_l`, `lowerarm_l`, `thigh_l`, `calf_l`, `foot_l`, `ball_l`), `Humanoid` (Godot/VRM/Unity/Sausage), and `Rigify` (`DEF-*`), plus per-joint override aliases.
   - `Auto` selects the highest-coverage profile and warns (`anim.unmapped_core_joint`) with `did_you_mean` if any core limb/torso joint failed to map.
4. **Proportion scaling, foot grounding, and analytical 2-bone leg IK:**
   - Scales source `Hips` translation by `target_hips_y / source_hips_y` so crouches, jumps, and vertical bob stay proportional across `Lean`, `Standard`, `Wobbly`, `Stocky`, and `Big`.
   - When `foot_lock` is enabled, measures source foot clearance per frame against the source floor (`y = 0`), corrects `Hips.y` smoothly during stance phases so planted feet never float or sink, and runs a lightweight, zero-alloc analytical 2-bone leg IK solve (`UpperLeg → LowerLeg → Foot`) with knee pole-vector clamping so feet plant cleanly without sliding or backward knee pops.
5. **Torso clearance for wide/stylized builds:**
   - Animations authored on a slender Mixamo mannequin clip arms through wide torsos (`Big`, `Stocky`). `human.retarget_options(spec)` supplies a smooth shoulder abduction bias derived from target torso width so arms clear the ribcage naturally without breaking hand reach in front of the chest.
6. **Clean root-motion handling:**
   - `Keep`: preserves scaled XYZ motion on the root-motion joint.
   - `TransferToRoot`: exports horizontal travel as a separate Root trajectory while keeping vertical bob/crouch on Hips. Defer this mode until the trajectory contract exists.
   - `InPlace`: strips horizontal XZ drift from `Hips` (fixing Mixamo clips exported without the "In Place" checkbox) while preserving vertical motion and automatically computing `Clip.stride` and `Clip.cadence` from the stripped distance.

### 8. Postel's Law Validation, Observability, and Hot-Reload

- **Authoring ergonomics:** Case-insensitive preset/wearable/mood names, `#rrggbb` or `rrggbb` hex colors, named skin-tone shorthands (`porcelain`, `light`, `tan`, `olive`, `brown`, `deep`, `ebony`), and sensible defaults so a 1-line `preset = "standard"` file is valid.
- **Structured diagnostics:** Unknown fields, presets, wearables, clips, bad colors, or non-finite / out-of-range proportions (`<= 0`, extreme values that collapse a limb or fold a joint) fail with `core.Diagnostic` (`human.unknown_field`, `human.unknown_preset`, `human.unknown_wearable`, `human.bad_color`, `human.bad_proportion`, with `path`, `expected`, `actual`, `did_you_mean`, and `fix`).
- **Inspection:**
  - `human.inspect(built)` returns structured JSON with total height, triangle/vertex counts per part, bone positions, socket transforms, clip durations/strides, and total physics mass.
  - `anim.RetargetMap.inspect()` reports every mapped joint pair, composed intermediate joints, ignored finger/twist joints, detected facing/scale, rest-pose alignment angles per limb, and any unmapped core joints.
- **Hot-reload:** Saving a `.human.toml` during `sausage dev` reloads the data asset; `on_reload` rebuilds the figure and calls `doll.refit(old_plan, new_plan)` ([ADR 0024](0024-figures-as-text-files.md)), updating proportions, outfits, and colliders live on standing characters.
- **Visual proof & craft gate (`examples/sandbox_human`):** Renders four distinct review sheets using Sausage's real lighting, shadows, and ink outline ([ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md)):
  1. **6-angle turntables** of all 5 presets (`Standard`, `Wobbly`, `Lean`, `Stocky`, `Big`) and torso outfits (`tee`, `hoodie`, `jacket`, `overalls`, `apron`).
  2. **Close-up portrait sheet** (512×512 tiles) checking head curvature, nose/ears/blush, all 8 face moods, hats, glasses, and hair seating (zero floating/clipping).
  3. **Extreme-pose stress sheet** (deep 135° crouch, arms overhead, elbows bent 135°, ragdoll flop) verifying zero joint gaps, hollow cuffs, or bowtie pinches.
  4. **4-friend party lineup & retargeting contact sheet** at typical couch-camera distance (8–10 m), showing 4 distinct dressed-up characters side by side and a T-pose Mixamo-layout clip retargeted across `Standard`, `Wobbly`, `Lean`, and `Big` (including active-ragdoll playback).

## Reference implementation

The [implemented preset subset](../../packages/human/src/presets.blood) resolves Standard, Wobbly, Lean, Stocky and Big to editable values. Typed construction and [TOML](../../packages/human/src/spec_toml.blood) share the same spec and range checks. The [lab guide](../../examples/sandbox_human/README.md#character-presets) lists the shipped keys. The authored hand pose sets the rest shape. Playback switches prebuilt left and right forearm meshes independently on gesture and contact changes. The forearm, palm and thumb share vertices to keep the wrist continuous. The body, face and two forearms share the same joint palette. Fingered hands have three to five digits including the thumb. Fingers and mittens support open, rounded and closed poses. Stumps keep a single rounded cap. All variants retain one joint and one collision sphere per hand.

The face is an unoutlined mesh attached to Head. The lab preloads eight moods plus closed lids for neutral, happy and focused expressions, then switches mesh handles during playback. A pluggable face uses the same head transform as the skull, ears and hair. Width, height and depth adjust independently. The existing spherical head collider remains an approximation and excludes hair and ears.

The implemented hand poses are `open`, `rounded`, `closed`, `handle`, `cup`, `pinch` and `point`. Each hand can carry one visual prop. The lab snaps between prebuilt forearms on the same rig, stowing held items during traversal contact. Custom prop meshes can use the same hand-relative grip offsets. See [held props](../../examples/sandbox_human/README.md#held-props).

The starter wardrobe has seven tops, five bottoms and twelve shoe styles plus bare feet. The skirt follows both thighs over leggings. The bob, bun, braids, ponytail and hair clips use head landmarks. Five [playable examples](../../examples/sandbox_human/README.md#girls-and-women-in-the-character-lab) combine these choices across builds without restricting styles by gender. Garment panels follow the torso profile and spine weights. Long sleeves travel with the interchangeable forearms. Shoes retain the ankle and toe weights. Clothing is visual and uses the existing colliders. The lab uploads a 4×4 RGBA texture directly from `human.palette(spec.colors)`. The shipped palette uses slot 11 for clothing details, 13 for hats and 14 for blush. See the [wardrobe reference](../../examples/sandbox_human/README.md#wardrobe) for the current keys. The [style collection](../../examples/sandbox_human/README.md#eyewear-caps-and-shoes) includes twelve eyewear shapes and twelve hats. Headwear fits around the visible lower hair. The ten standard sockets are exposed through `Figure.sockets` and inspection JSON. Built-in wearables use the same joint-local placement as game props. A build rejects two wearables on one socket. Slots 12 and 15 color gear and frames. See the [accessory reference](../../examples/sandbox_human/README.md#accessories-and-sockets) for the implemented set. The broader clip schema remains a design target.

Head, hand and crown choices are independent of build. All use the same 22 joints and 15 rigid parts. Separate finger shells follow a single hand joint, preserving existing wave and grip targets. Landmark distances drive the loft profiles, bind offsets, gait and collision geometry. Body masses, shoes and assisted traversal tuning remain shared. The lab tests all five default builds through standing, walking and running. Mesh closure alone does not guarantee clearance between shells at extreme slider combinations.

The [Wobbly sculpt](../../packages/human/src/body.blood) is the first fixed design. `human.wobbly()` returns landmarks, a skinned mesh builder and a 22-joint rig with rest, idle, walk, run, wave, jump and land. The figure also carries contact schedules and jump timing outside SSA1. `human.palette()` supplies one RGBA texel per swatch for nearest sampling. `human.inspect(figure)` reports the landmarks, bounds, mesh counts, shell edge errors, joints and clips as JSON. The [lab](../../examples/sandbox_human/README.md) exercises the real renderer, including a four-palette lineup, fitting poses sampled from the clips and a motion capture with a moving ground reference.

The elbow study showed a smoother straight arm with continuous weights and better volume at deep flexion with closed overlapping shells. Wobbly uses the latter at elbows and knees. Sleeve and shorts cuffs help conceal transitions. The trunk blends across the spine and the toe bend runs through both shoe and laces. The lab tests sampled sole vertices at 96 Hz.

The [motion controller](../../packages/human/src/motion.blood) blends idle, walk and run with a shared stride phase and corrects supporting toes against accumulated travel. The caller owns forward translation. A masked greeting leaves the stepping legs intact. At steady run the pelvis pitches forward by 0.20 radians and the spine and chest add 0.10 radians together. The head counter-rotates to maintain the gaze. The leg solver removes pelvic tilt from the hip rotations to preserve the planted feet. Physical playback tracks the same pelvis target through hip torque.

A filtered weight shift leads acceleration and counterbalances braking. A direction change beyond 2.10 radians requests a stop and pivot until the bearing error drops below 0.62 radians. This separation keeps small input changes from switching the gait back and forth. A glancing shove during a run can trigger a short stumble. The actor spreads the arms, widens the next swing on the displaced side and slows for 0.55 seconds before resuming the requested pace. The normal knockdown checks still apply.

The [active ragdoll bridge](../../packages/human/src/physics.blood) maps the skeleton to 15 simulated parts. Each tick sends joint targets to the motors before the shared physics step. A separate world-space pose receives the measured transforms, retaining animation on unmapped joints such as the toes. The lab demonstrates standing, waving and releasing the motors under an impulse.

The [carry controller](../../packages/human/src/carry.blood) accepts a game-owned dynamic body. The game selects an available object and supplies its ID, hand choice and blocker mask. During locomotion, a bounded impulse tracks one simulated palm or the midpoint of both. Two-handed loads align with the span between the hands. The grip suppresses collisions with the carrier until release, while scenery can interrupt the lift. A throw adds a charged launch velocity to the carrier’s measured velocity and restores collision. The arm targets follow through while the prop continues in free flight. The [yard](../../examples/sandbox_human/README.md#physical-pickup-and-throwing) exercises both grips.

The optional [standing controller](../../packages/human/src/balance.blood) projects the mass-weighted centre of the doll forward by one inverted-pendulum time constant. It compares that point with the centre of the contacting feet. A moderate shove triggers a directional step and arm spread. A larger displacement or excessive tilt releases the motors. After quiet ground contact the same bodies fold into a crouch and extend until both feet support the figure again. Bounded chest impulses and hip torque assist the motion. This keeps collision response active throughout the rise and lets the actor recover where it landed. The lab reports each phase change as JSON.

The ankle uses asymmetric flexion limits about its local X axis and a narrow cone for side motion, including when unpowered. Recovery starts with an unassisted curl. The arm targets depend on whether the chest faces up or down. The doll shifts onto staggered feet before standing and taking its new heading.

For physical locomotion, `Active.locomote` advances the shared gait and uses travel per tick as a velocity target. The measured pose supplies world translation. The balance check discounts intended motion so running and braking do not trigger a corrective step every stride. Foot contact gates propulsion and launch damping. Hip torque also stabilizes flight. Knockdown suspends propulsion until recovery. The lab checks speed and lateral drift across eight starting headings and transition phases.

[Steering](../../packages/human/src/steering.blood) accepts a world-space bearing independently of pace. It limits angular speed as the gait accelerates, banks the torso during moving turns and alternates the feet for stationary turns. A zero direction holds the current heading. `Active.locomote` uses the same controller with the level-floor defaults.

[Terrain fitting](../../packages/human/src/terrain.blood) is opt-in through a collision mask separate from the actor. One batch of five rays samples the pelvis, both target ankles and the front edges of the shoes. The centre plane informs propulsion and launch damping. Each leg solves for its own local height while retaining swing clearance and toe roll. An ankle with no usable hit keeps its gait target. The reference course exercises a 16% ramp in both directions and a running U-turn. The extended clip library remains planned.

[Local navigation](../../packages/human/src/navigation.blood) runs before the gait advances. Both options default off. A dedicated obstacle mask enables a batch of three capsule sweeps along the requested bearing and two alternate bearings. The controller prefers the previously chosen side while it stays clear. The optional edge guard samples the centre and both sides of each candidate path on walkable layers. It checks the current heading during turns as well. Missing support, steep faces and abrupt drops rule out a detour or trigger braking. Comparing successive heights permits continuous downhill travel. Explicit jumps retain control of takeoff and flight. This policy handles nearby hazards and leaves destination routing to the caller.

[Automatic traversal](../../packages/human/src/traversal.blood) opts fixed and kinematic solids into a separate collision layer. The controller measures the face relative to current support and probes both sides of the top. Low treads use walking speed and existing sole fitting. Thin rails require a running approach, overhead clearance and sampled landing support. A vault reuses the jump impulse and landing controller with a two-knee tuck. Rejected faces return to local avoidance. Thresholds are in metres and tuned for Wobbly.

The ledge reach begins on the approach stride. Both observed hands must reach the lip and find the same support before two joints attach their centres to the support body with free rotation. While hanging, the ordinary balance and propulsion assists suspend. Support loss, release or knockdown removes both joints. The traversal probe exposes world-space lip and anchor positions for inspection.

[Manual mantling](../../packages/human/src/mantle.blood) keeps catching and climbing separate so a caller can hang, drop or climb. Nine downward rays check a level landing on the same body, and a swept capsule checks room for the torso and head. The controller rechecks clearance every tick. A new obstruction during the pull returns the actor to the hang. Loss of support releases the actor.

The pull keeps both hands constrained until the hips clear the lip. Transfer frees the grips, folds the lead knee and brings the trailing leg through. A bounded chest force and pelvis torque assist the motion. The chest force fades during planting. Both feet must make contact with the actor upright and inside the shelf before normal steering resumes. Each phase has a timeout to prevent indefinite assistance. Wobbly uses the same Jolt body observations and motor targets throughout.

[Moving supports](../../packages/human/src/terrain.blood) use observed body motion at the support point. Linear velocity plus angular velocity crossed with the offset from the body origin gives the local deck speed for a centred box. Balance, propulsion and jump takeoff use relative velocity. World velocity remains available to the caller. A neutral bearing follows deck yaw while grounded. Explicit directions stay in world space. Flight retains takeoff momentum and landing compression responds to closing speed.

The ledge controller saves the lip in body space at launch. At contact it centres the landing area between the hands and saves both joint anchors and facing in the same frame. Each tick reconstructs world probes from the observed support transform and checks support and clearance again. Mantle damping uses relative velocity and spin. Removing a support also destroys its Jolt joints, so cleanup checks which grips remain live. The reference course covers level kinematic decks with translation, vertical lift and yaw. Predicting intercepts or climbing pitching platforms remains outside this controller.

The [physical jump controller](../../packages/human/src/jump.blood) buffers a press through brief gaps in stride support. On takeoff it distributes a single vertical impulse across the doll in proportion to part mass, retaining horizontal velocity. The clip supplies joint targets while Jolt determines displacement. The free leg leads a moving jump and the opposite arm swings forward. Descent follows measured vertical velocity. The first descending foot contact triggers landing compression scaled by pre-contact speed. Unpowered drops share the landing response, and knockdown takes priority over jumping.

Jump height follows the release edge. The existing one-shot request retains full height. Releasing early consumes upward velocity at up to 15 m/s² in addition to gravity, capped at the remaining upward speed. The descending arc stays gravity-driven. Air steering limits yaw and horizontal acceleration independently of the grounded controller. Zero direction preserves momentum. Both adjustments share one mass-proportional impulse batch per tick, preserving relative motion between parts.

The [playable lab](../../examples/sandbox_human/src/play.blood) owns device mappings, action buffering, the practice course and the third-person camera. The human controller accepts normalized gait effort and a response multiplier. Defaults preserve the authored walk and run. The lab uses 1.5 times the acceleration and braking rates while preserving the gait cadence at each speed. Camera-relative input uses the horizontal orbit bearing. The camera rig from ADR 0025 follows the captured pelvis, adds bounded horizontal lookahead and sweeps the arm against the environment. Input edges and mouse deltas apply once across fixed-step catch-up ticks. A scripted preview uses the same controller and camera.

## Phases

| Phase | Deliverable |
|---|---|
| 0 | Start `examples/sandbox_human` with a reproducible bend comparison through the real renderer. Grow it alongside each feature with clay, silhouette, ink, wireframe, weights, skeleton and collider views. |
| 1 | Ring 0 skinning, editable rings, lofts, caps, creases, strict edge checks and renderer interoperability. |
| 2 | Resolve landmarks and sculpt one dressed Wobbly reference in `packages/human`. Review six angles, a portrait and a couch-distance lineup. Include a simple face, hands and shoes. |
| 3 | Fit 22 joints, sockets and 15 physics parts. Verify extreme poses, twist, active-ragdoll playback and inspection overlays. |
| 4 | Bake idle, walk, run, jump and land with contact metadata. Review filmstrips and measure stance drift. |
| 5 | Extend to five presets, sliders, wardrobe, expressions, remaining clips, TOML parity, cook validation and live refit. |
| 6 | Animation-only glTF cooking and calibrated retargeting against synthetic and real source fixtures. Consider project templates and game adoption after validation. |

## Consequences

- Any new Sausage game, prototype, or agent-built lab gets a complete, proportioned, skinned, expressive, dressable, active-ragdoll-ready human in a few lines of Blood or TOML—with zero external DCC tools.
- One canonical 22-bone skeleton and socket vocabulary lets starter clips, locomotion controllers, ragdoll setups, and external Mixamo/UE/glTF animation libraries interoperate cleanly across games.
- Retargeting quality issues (arm T-pose offset, stiff spines, floating/sinking feet, wide-torso arm clipping, root-motion drift) are solved once in `packages/anim` with automated geometric and visual checks instead of hacked around per game.
- Engine repo stays lean: zero binary `.glb` or texture blobs checked into `packages/`.
- Adding skinning and superellipse lofts to `packages/geo` also benefits any future procedural character or creature generator (quadrupeds, robots, props with hinges).

## Alternatives Considered

- **Bundle pre-exported `.glb` mannequin files in `packages/`.** Simpler upfront, but breaks text-first customization (proportions and colliders are frozen per exported file), bloats the repo with binary assets, and requires Blender whenever the starter figure evolves.
- **Require Blender/external retargeting for Mixamo/UE clips.** Forces every game to maintain fragile external Blender scripts just to play a standard animation clip, and prevents retargeting onto dynamically proportioned `.human.toml` builds.
- **Naive bone-name remapping without rest-pose alignment or foot grounding.** Easy to write, produces visibly broken output (90° shoulder offsets on Mixamo T-poses, collapsed spines, hovering/clipping feet on `Big`/`Wobbly`, arms passing through wide torsos).
- **Build a photorealistic / blend-shape MetaHuman-style system.** Massive scope (scanned faces, strand hair, PBR skin shaders, GPU morph targets) that conflicts with Sausage's stylized renderer and lean engineering budget.
- **Put the human builder inside `packages/rig`.** Conflates general articulated physics rigs (vehicles, doors, creatures, arbitrary mechanisms) with a specific humanoid visual + animation + wardrobe package. Keeping `packages/human` separate preserves `packages/rig` as a small, general primitive.

## Verification Plan

1. **Ring 0 `geo` skinning:** `to_gsm2_skinned` passes `render.check_mesh` for valid meshes, normalizes weights to `65535`, preserves outlined/bare triangle ordering, and rejects out-of-range joint indices or zero-weight vertices with structured diagnostics.
2. **Mesh craft and physics invariants:** For every preset (`standard`, `wobbly`, `lean`, `stocky`, `big`), every torso/shoe outfit variant, and randomized valid proportion sweeps: every part is a closed manifold shell (`open_edges == 0`, zero non-finite vertices, two opposite incident faces per edge, measured triangle counts), `rig.Blueprint.check` passes, `rig.PoseMap.build` succeeds with zero missing joints, and the figure stands stably on Jolt under its own muscles.
3. **Dual-parity & diagnostics:** `.human.toml` and `human.Spec` in code produce byte-identical `GSM2`, palette PNG, `SSA1`, and `rig.Blueprint` outputs. Invalid TOML inputs (20+ error cases) emit exact field paths and `did_you_mean` hints.
4. **Clips & zero-alloc runtime:** All starter clips sample cleanly at 24 fps, loop seamlessly (`first == last` on loops), report positive strides for locomotion clips, and runtime `Rig.sample` + `Rig.skin` + `RetargetMap.apply` + `Doll.drive_pose` stay at `@budget(max_heap_allocs: 0)`.
5. **Retargeting fidelity gates:**
   - *Roll & stance invariance:* retargeting a skeleton onto a copy with randomized local bone rolls, centimetre source units (0.01 scale), T-pose vs A-pose bind, and `-Z` facing matches world-space limb orientations within `< 0.5°`.
   - *Chain composition:* 3-bone spine (`Spine` + `Spine1` + `Spine2`) retargeted to 2-bone (`Spine` + `Chest`) preserves total chest world rotation within `< 0.5°`.
   - *Ground & knee safety:* Mixamo-layout locomotion clip retargeted onto `Standard`, `Wobbly`, `Lean`, and `Big` keeps stance-foot vertical error and horizontal drift of the active contact point `< 1 cm` in world space after applying travel, zero knee inversion, and arm-to-torso clearance on `Big`.
   - *Animation-only `.glb`:* cooking a meshless skeleton+clip `.glb` succeeds and produces a valid `#anim` asset.
6. **Visual craft & hot-reload proof:** All four `examples/sandbox_human` review sheets (turntables, close-up portraits, extreme 135° bend stress test, and 4-friend couch lineup + retarget contact sheet) are visually inspected for silhouette charm, crisp garment edges, clean hat/face seating, and zero joint pinching; live-reloading a `.human.toml` edit refits a standing figure without falling or leaking GPU/Jolt resources.

## Limits

- **No direct `.fbx` parsing:** Mixamo `.fbx` files require a one-step conversion to `.glb` (Blender or `FBX2glTF`). Direct `.bvh` plain-text mocap cooking can be added later as a small pure-Blood `packages/cook` extension if needed.
- **Stylized silhouette by design:** Chunky, smooth-shaded low-poly forms suited to Sausage's cel/outline renderer—not photorealistic anatomy.
- **No runtime GPU blend shapes in v1:** `heavy` and `muscle` sliders bake into the generated mesh at build/reload time. Per-frame GPU morph targets would require a `GSM3` vertex/morph format if a game later needs dynamic runtime morphing.
- **No cloth or hair physics simulation:** Capes, hair, and accessories are rigid on their sockets or skinned to existing skeleton joints.
- **24 fps clips in `SSA1`:** Inherits `anim.FPS` from [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md); incoming 30/60 fps glTF clips are resampled cleanly with quaternion slerp. If slow-motion or sharp 60 fps mocap contacts later need higher native sample rates, per-clip FPS can be added in an `SSA2` revision.
- **Rigid facial expressions:** Expressions swap modular eye/brow meshes rather than driving a multi-hundred-joint facial rig.

### Game-owned clothing patterns and prints

The starter catalog is optional. Games own item identity and selection. A build can reserve the torso shell and footwear and request covered hair. The landmarks retain those decisions for grip and face swaps. The same fitting functions used by the starter collection accept game-authored shirt sections, shoe layers and cap cuts. Socket-local meshes cover other rigid attachments. Games compose the fitted meshes at load time and own their lifetime.

A printed palette keeps the existing skin weights and adds front artwork through UVs on individual garments. One RGBA image is composited over two fabric colors. The game handles image decoding and texture caching. This keeps file access and rendering out of the figure generator. See the [working collection](../../examples/sandbox_human/src/collection.blood) and [authoring guide](../../examples/sandbox_human/README.md#build-a-game-owned-collection).
