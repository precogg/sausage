# ADR 0081: Dual-Parity Blueprints and Scenes (`packages/scene`)

- **Date:** 2026-12-25
- **Status:** Accepted. Built, see [As built: slices 1 and 2](#as-built-slices-1-and-2), [slice 3](#as-built-slice-3), [slice 4](#as-built-slice-4), [slice 5](#as-built-slice-5) and [slice 6](#as-built-slice-6)
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0005](0005-hot-reload-seam-as-built.md), [ADR 0017](0017-asset-files.md), [ADR 0019](0019-areas-and-triggers.md), [ADR 0024](0024-figures-as-text-files.md), [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md), [ADR 0043](0043-show-and-data-assets.md), [ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md), [ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md), [ADR 0074](0074-core-and-optional-modules.md)
- **Settles:** Part 2 of [ARCHITECTURE.md §6.0](../ARCHITECTURE.md)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (the engine's types save with `core.HotState` and no longer derive `bind.Pack`)

## Decisions settled with the owner

**Answered on 2026-12-25:**

1. **Game-specific custom `[data]` validation:** Closed validation at cook time via an explicit `scene.Schema` (same pattern as `netcode.Schema` in [ADR 0079](0079-netcode.md)), plus an optional freeform `[meta]` escape hatch and a `std.Json` bridge into typed game structs. No silent unknown keys.
2. **Composition model:** Single linear `extends` spine (warn/cap depth at 4) **plus** flat `traits = [...]` with CUE-style sibling conflict errors (two traits setting different values on the same leaf field fail cook and require local disambiguation).
3. **Blender level-layout pipeline:** Support both kit-part/socket references (`kit.glb#Post`, `hero.glb#sockets`) in Slice 1 **and** read-only `level.glb#scene` sub-scene extraction in a later slice, strictly obeying single-writer-per-file so Blender re-exports never clobber hand-edited or agent-edited `.scene.toml` files.
4. **Cooked representation & package scope:** Cook resolved blueprints and scenes to canonical JSON (like `.rig.toml` in [ADR 0024](0024-figures-as-text-files.md) — inspectable, zero TOML parser in shipped binaries), and keep `packages/scene` decoupled from `Render` and `Physics` (depends only on `core`, `world`, `assets`, `toml`).

## Context

Procedural games can build their worlds directly in Blood with `packages/geo`, `packages/rig`, and `packages/world`. The moment a game is level-authored, prop-heavy, variant-heavy, or hybrid procedural/hand-authored (modular rooms stitched in code), it needs reusable typed templates (blueprints), spatial placements (scenes), variant overrides, sockets, and fast live reload.

Sausage already has the pieces underneath:
- Ring 0 `packages/world` (`Handle<T>`, `Pool<T>`, `SparseMap<K, V>`, `TransformGraph`, `SpatialGrid2D`).
- `packages/cook` and `packages/assets` extracting named meshes (`kit.glb#Post`, [ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md)), skeletons/clips (`hero.glb#anim`), and sockets (`hero.glb#sockets`, [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md)).
- Dual-parity text-and-code authoring proven by `packages/rig` (`.rig.toml`, [ADR 0024](0024-figures-as-text-files.md)) and `packages/look` (`.look.toml`, [ADR 0045](0045-render-look-post-processing-and-quality.md)).
- `Kept` GPU mesh sets ([ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md)) for static geometry batches, and `time.Area` / Jolt sensors ([ADR 0019](0019-areas-and-triggers.md)) for trigger volumes.

### Lessons from other engines

Every major engine's scene/prefab system shares well-documented wins and recurring failure modes that directly shape this design:

| What works in production | What burns teams in production |
| --- | --- |
| **Named, file-scoped keys** (Godot `%UniqueName`, Bevy BSN `#Name`) survive reparenting and read cleanly in Git. | **Synthetic IDs & header counters** (Godot `.tscn` `load_steps=N` line-1 conflicts, `sub_resource` renumbering; Unity `fileID` / `m_Modifications` ghost diffs). |
| **Sparse field-level patching** (Bevy BSN `EntityPatch`, OpenUSD `overs`) keeps overrides minimal and keeps untouched fields linked to source. | **Opaque `.uid` / `.meta` sidecars** orphan on `git mv` or agent edits; Unreal OFPA hash filenames (`2K3MW38...uasset`) are unreadable without custom tools. |
| **Exposed parameters & variant sets** (Source 2 Hammer `$variable`, OpenUSD Variant Sets, Unreal `UPrimaryDataAsset`) keep blueprint internals encapsulated. | **Fragile "Editable Children" & silent drops** (Godot Editable Children silently discarding overrides on child rename; Unity `stripped` placeholders; Unreal `ChildActorComponent` wiping overrides on recompile; Factorio silently ignoring unknown keys). |
| **Dumb `.glb` payloads wrapped by blueprints** (Godot 3D best practice): Blender re-exports update meshes/anims/sockets cleanly with zero clobbering. | **Inheriting directly from `.glb`** hits stale caches and resets edited properties on re-export; **deep inheritance (> 2–3 levels)** creates "who owns this value?" mysteries. |
| **Lightweight typed markers** (TrenchBroom `.fgd`, LDtk) cleanly separate spatial blockout/spawns/room connectors from heavy visual prefabs. | **Naive array deep-merge** (RFC 7396 wipes an entire array when adding one item; RimWorld `ParentName` always appends and cannot clear inherited lists). |
| **Strict authoring-vs-runtime split** (Unity DOTS SubScenes, OpenUSD bake-to-runtime, Flecs `IsA` shared vs. instanced split). | **Evaluating composition arcs at runtime** blows frame budgets and allocator discipline; **binary scenes** block merging and AI agents. |

## Decision

`packages/scene` is **Ring 1 and optional** ([ADR 0074](0074-core-and-optional-modules.md)): `caps: []`, zero FFI, zero `Render`/`Physics`/`Audio` dependency. It depends on `core`, `world`, `assets`, and `toml` (the Blood stdlib TOML parser, as `packages/look` does).

Blueprints (`.bp.toml`) and Scenes (`.scene.toml`) are **pure, typed authoring data**, never a live OOP node tree. Resolution, validation, and inheritance flattening happen at **cook/load time**; runtime games consume flat resolved structs and populate their own `Pool<T>`, `SparseMap<K, V>`, and `world.TransformGraph`.

### 1. Identity, File Format & Asset Moves

- **Named TOML subtables, never `[[arrays]]` for keyed entities.** Every part in a blueprint (`[parts.lid]`) and every placement in a scene (`[placements.door_north]`) has a human-readable, file-scoped key (`[a-zA-Z0-9_-]+`, max 64 bytes).
  - Zero synthetic `fileID` integers, zero `load_steps` headers, zero `.meta`/`.uid` sidecars.
  - Adding two placements on separate Git branches under distinct keys merges cleanly.
  - The dotted key path (`warehouse.room_a.crate_04`) hashes to a deterministic 64-bit `InstanceKey` (FNV-1a, matching `core.Rng.fork_str`) used for hot-reload reconciliation and debug inspection — never a `Pool<T>` index.
- **Logical asset paths everywhere** (`"props/crate.bp.toml"`, `"kit.glb#Post"`, `"hero.glb#hand_r"`).
- **Refactors & renames without sidecar rot:** Projects may keep an optional, temporary `assets/redirects.toml` mapping renamed blueprint/asset/field paths (`[blueprints]`, `[assets]`, `[fields]`). `packages/cook` resolves through redirects with a warning diagnostic pointing to the new name, and **`sausage cook --fix`** rewrites affected `.bp.toml` / `.scene.toml` files in place so redirects can be deleted once migrated.

### 2. Closed Engine Facets & Validated Game `[data]`

A blueprint declares optional **closed engine facets** (checked directly by `packages/scene`) plus an optional **`[data]`** table for game-specific properties:

```toml
# assets/props/crate.bp.toml
traits = ["traits/flammable.bp.toml"]
tags = ["prop", "cover"]

[params]
wood_tint = { kind = "color", default = "#b5835a" }
locked = { kind = "bool", default = false }

[mesh]
asset = "kit.glb#Crate"
surface = "shaders/wood.saus.wgsl"
tint = "$wood_tint"
static_batch = false                  # true hints ADR 0047 Kept GPU batching

[collider]
box = [1.0, 1.0, 1.0]                 # box | sphere | capsule | hull | mesh
layer = "prop"
sensor = false

[sockets.top]
at = [0.0, 1.0, 0.0]

[parts.lid]
bp = "props/crate_lid.bp.toml"
attach = "top"                        # socket name on parent
snap = "socket"                       # "socket" | "relative"

[variants.damaged.mesh]
asset = "kit.glb#CrateBroken"

[variants.damaged.collider]
disable = true

[data]
kind = "container"
hp = 40
loot_table = "alley_common"
```

#### Engine Facets (Closed Schema)

| Facet | Purpose | Notes |
| --- | --- | --- |
| `mesh` | Visual mesh (`asset = "kit.glb#Post"`), optional `surface`, `textures`, `tint`, `cast_shadow`, `static_batch` | `static_batch = true` warns (`scene.negative_static_scale`) on negative/mirrored scale (Unreal PLA lesson). |
| `rig` | Articulated physics rig (`asset = "guard.rig.toml"`, optional `anim = "guard.glb#anim"`) | Bridges [ADR 0024](0024-figures-as-text-files.md) & [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md). |
| `collider` | Static/dynamic/kinematic collider (`box`, `sphere`, `capsule`, `hull`, `mesh`, `at`, `turn`, `layer`, `sensor`, `motion`, and with [ADR 0088](0088-scene-physics.md) `mass`, `friction`, `restitution`, `swept` and upright motion) | Accepts whole sizes and degrees like `.rig.toml` (Postel's Law). |
| `area` | Pure Ring 0 / sensor trigger volume ([ADR 0019](0019-areas-and-triggers.md)): `shape`, `is_tags`, `detects`, `clock` | No heavy visual prefab required. |
| `light` | Point lamp ([ADR 0045](0045-render-look-post-processing-and-quality.md), [ADR 0061](0061-pane-layers-and-lamp-falloff.md)): `color`, `intensity`, `range`, `falloff`, and with [ADR 0098](0098-lamp-shadows.md) `shadow`, `shadow_priority`, `shadow_near` | Plain values; `shadow = true` is 1. |
| `audio` | Sound cue or emitter (`cue = "sfx/hum.sfx.toml"`, `autoplay`, `range`) | Plain values. |
| `sockets` | Authored local sockets (`[sockets.<name>]` with `at`, `turn`) merged with `.glb#sockets` | Cook validates duplicate or missing socket names. |
| `parts` | Keyed child sub-blueprints (`[parts.<key>]` with `bp`, `variant`, `params`, `attach`, `snap`, `at`, `turn`, `scale`, `overrides`) | Shallow nesting; flattened into `TransformGraph` at instantiate time. |
| `marker` | Lightweight typed marker (`kind = "spawn_point"`, optional `radius`, `facing`) | Zero mesh/collider overhead; unlocks TrenchBroom/LDtk workflows and procedural room-connector sockets. |

All transforms accept Postel shorthand: `at = [x, y, z]`, `turn = yaw_deg` or `[rx, ry, rz]` (degrees), `scale = s` or `[sx, sy, sz]`, `color = "#rrggbb"` or `[r, g, b, a]`. Non-finite values and zero scales are refused with `core.Diagnostic`.

#### Game-Specific `[data]` Validation (`scene.Schema`)

Games describe their custom `[data]` kinds once in pure Blood (mirroring `netcode.Schema` in [ADR 0079](0079-netcode.md)) and name the function that returns it in `sausage.toml` (`[targets] schema = "sim.schema"`). `sausage` asks it and writes `.sausage/scene.schema.json` for the cooker and editor LSPs, again whenever the code behind it changes:

```blood
let schema = scene.Schema {
    kinds: [
        scene.DataKind {
            name: "container",
            fields: [
                scene.Field.int("hp", 1, 10000, 50),
                scene.Field.str("loot_table", ""),
                scene.Field.flag("respawns", false),
            ],
        },
    ],
}
```

- **Closed by default:** Any unknown key in `[data]` or a facet is a hard `core.Diagnostic` (`schema.unknown_field` with `did_you_mean` and `fix`) — never silently dropped.
- **Explicit escape hatch:** Freeform tool/designer notes belong strictly in `[meta]` (validated as valid TOML, stripped from cooked ship output).
- **`std.Json` bridge:** Resolved `[data]` encodes cleanly to JSON so a game can decode straight into its own `@derive(std.Json)` struct (`std.json.decode<ContainerSpec>(entry.data_json)?`) without hand-unpacking every field.
- **Per-field reload policy:** Each `scene.Field` declares `policy: ReloadPolicy` (`Authored` default — updates live on Tier 0 reload — vs. `Init` — participates in 3-way merge so live runtime mutations like damaged HP are preserved).

### 3. Composition, Variants & Override Semantics

Composition uses **five strict, deterministic strength tiers** (a tiny, comprehensible subset of OpenUSD LIVRPS):

```text
Weakest ──▶ 1. The base (`extends`), with all that it has in turn
        ──▶ 2. Flat traits (checked for sibling conflicts)
        ──▶ 3. The blueprint's own fields
        ──▶ 4. The selected [variants.<name>]: the base's, then its own of the same name
Strongest ─▶ 5. The part or placement, then the overrides of each scene around it, from the inside out
```

`[params]` are no tier: `$name` stands for a value wherever it is written.

- **Linear `extends`:** At most one parent (`extends = "props/crate.bp.toml"`). Cycles fail with `scene.extends_cycle` listing the loop. Chains deeper than 4 emit a warning (`scene.deep_extends`, fix: flatten or extract a trait).
- **Flat `traits = [...]` with CUE conflict rule:** Orthogonal bundles (e.g., `flammable`, `destructible`, `interactable`). Traits cannot `extends` other blueprints and may only list leaf facet/data defaults. **If two traits write different values to the same leaf field and the blueprint does not explicitly override that field locally, `cook` fails with `scene.trait_conflict`** naming both traits and the field — never letting list order silently win.
- **Field-level sparse patching:** Overriding `[mesh] tint = "#ff4422"` patches *only* `tint`; `asset` and `surface` stay linked to the base.
- **Exposed `[params]` (`$name`):** Blueprints declare typed parameters (`int`, `float`, `bool`, `str`, `color`, `v3`, `asset`) with defaults. Callers bind them cleanly (`params = { locked = true, wood_tint = "#335577" }`). Referencing an undeclared `$param` or binding an unknown param fails loudly with `did_you_mean`.
- **Keyed collections vs. unkeyed lists:**
  - Keyed collections (`parts`, `sockets`, `placements`, `variants`) merge by key.
  - Unkeyed lists (`tags`, `is_tags`, `detects`) **replace** on direct assignment (`tags = ["metal"]`), never surprise-appending. Additive edits use explicit OpenUSD-style list ops (`tags_add = ["heavy"]`, `tags_remove = ["wood"]`). Removing a tag that does not exist in the base emits a warning (`scene.noop_remove`).
- **Explicit tombstones (no `null`):**
  - Remove an inherited facet: `[collider] disable = true` (or `disable = ["collider"]`).
  - Remove an inherited part or sub-scene placement: `[parts.lid] remove = true`.
  - **Zero silent drops:** If a base part or sub-scene placement is renamed or deleted upstream, any downstream override or `remove = true` targeting the old key fails loudly at cook time (`scene.dangling_override`, with `did_you_mean` from current keys).
- **Provenance tracking:** During resolution (cook/dev/editor), every resolved field records its origin chain (`crate.bp.toml -> crate_heavy.bp.toml -> warehouse.scene.toml#crate_04`) for error messages and `editor/` inspection. Provenance is stripped from shipped cooked assets.

### 4. Scenes, Sub-Scenes & Blender Single-Writer Pipeline

```toml
# assets/levels/warehouse.scene.toml
[subscenes.shell]
scene = "levels/warehouse_blockout.glb#scene"     # read-only Blender layout!

[subscenes.office]
scene = "rooms/office.scene.toml"
at = [12.0, 0.0, -4.0]
turn = 90

[subscenes.office.overrides.desk_lamp]
params = { on = false }

[placements.spawn_player]
marker = { kind = "spawn_point", facing = 0 }
at = [0.0, 0.0, 2.0]

[placements.crate_01]
bp = "props/crate.bp.toml"
variant = "damaged"
at = [3.5, 0.0, -1.2]
turn = 25
params = { wood_tint = "#8a5a3c" }

[placements.crate_01.data]
hp = 15
```

- **Sub-scenes (`[subscenes.<key>]`):** Compose rooms/chunks cleanly so multiple humans or agents edit separate files without conflicts. Sub-scene transforms compose onto all child placements; sparse overrides address children by their stable key (`overrides.<child_key>`), validated strictly at cook time.
- **Single-writer-per-file for Blender:**
  - Blender owns `.glb` files. It **never** overwrites hand-authored `.bp.toml` or `.scene.toml` files.
  - **Workflow A (Kit + authored scene, Slice 1):** Blender exports `kit.glb` with named parts (`kit.glb#Crate`) and empty sockets (`kit.glb#sockets`). Blueprints wrap them; `.scene.toml` (edited by humans, agents, or `sausage_edit`) places them.
  - **Workflow B (Blender layout blockout, Slice 5):** `packages/cook` can extract a `.glb`'s shown scene node hierarchy (mesh instances, transforms, empties, `extras` markers) as a read-only `level.glb#scene` asset (new `assets.Kind.Scene` part, analogous to `#anim` and `#sockets`). A hand-authored `.scene.toml` mounts it under `[subscenes.*]` and sparsely overrides or disables entries. Re-exporting from Blender updates the layout automatically without clobbering a single hand/agent edit. The rules are under [As built: slice 5](#as-built-slice-5).

### 5. Sockets, Attachments & `world.TransformGraph`

- **Cook-validated sockets:** Any `attach = "hand_r"` on a part or placement is checked at cook time against the parent's authored `[sockets.*]` plus its mesh's cooked `.glb#sockets` list (`assets.Socket`). Unknown socket names fail with `scene.unknown_socket` and `did_you_mean`.
- **Explicit `snap` mode:**
  - `snap = "socket"` *(default)*: child attaches directly at the socket's pose (`at`/`turn` must be omitted or zero, or explicit offset warning).
  - `snap = "relative"`: child's `at`/`turn`/`scale` compose on top of the socket pose.
- **Flat `TransformGraph` integration (zero OOP tree):**
  - `scene.instantiate_transforms(resolved, mut graph, mut links)` flattens every resolved placement and part into contiguous `world.TransformGraph` entries in parent-before-child order:
    - **Static sockets** (`joint == anim.NO_PARENT`): socket local transform is folded into the child's `local` transform at instantiate time (zero runtime socket branch).
    - **Skeletal sockets** (`joint != anim.NO_PARENT`): emitted into a compact flat `Vec<scene.SocketLink>` (`child_handle`, `parent_handle`, `joint`, `socket_local`, `child_local`). Each tick after `anim` skinning, `scene.apply_socket_links(links, poses, mut graph)` updates those entries before `graph.propagate()` — `@budget(max_heap_allocs: 0)`.

### 6. Dual-Parity Code Authoring & Surgical TOML Writer

- **Exact 1:1 parity:** Blood code constructs the exact same `Blueprint` and `Scene` structs via fluent builders (`Blueprint.new()`, `.mesh(...)`, `.collider(...)`, `.part(...)`, `Scene.new().place(...)`) — zero mandatory TOML for tests, prototyping, or procedural generators.
- **Lossless canonical serialization:** `Blueprint.to_toml()` and `Scene.to_toml()` emit deterministic canonical TOML (sorted section keys, the shortest digits that give the same number back, `-0.0 -> 0.0`, blank lines between sections) that parses back to an equal struct (`from_toml(to_toml(x)) == x.normalized()`: keyed lists sorted, names in full). Rounding is for `patch_toml`, as it would lose what code built.
- **Surgical TOML patching for `sausage_edit` (`scene.patch_toml`):** When a visual editor nudges one placement's `at` or `turn` with a 3D gizmo, it **never** re-dumps the whole file. A lightweight `Decor`/span-based surgical patcher updates only the touched key spans (with clean float rounding, e.g., 1 mm / 0.01° snap), leaving human comments, blank-line groupings, and untouched tables byte-for-byte intact.

### 7. Cooking, `sausage dev` Hot-Reload & 3-Way Reconciliation

- **New asset kinds (`packages/assets` + `packages/cook`):**
  - `Kind.Blueprint` (`.bp.toml`) and `Kind.Scene` (`.scene.toml`, plus `.glb#scene` in Slice 5).
  - `packages/cook` tracks all transitive `extends`, `traits`, and `subscenes` files as `cook.Source` dependencies so editing a base blueprint automatically recooks every dependent variant and scene.
  - **Cooked output is canonical JSON** of the fully resolved, flattened `ResolvedBlueprint` / `ResolvedScene` (same choice as `.rig.toml` in [ADR 0024](0024-figures-as-text-files.md)). Ship binaries load resolved JSON once per level and never link `toml` or run inheritance resolution at runtime.
  - Stand-ins: missing blueprint → unit wireframe/pink marker blueprint; missing scene → empty scene with `assets.missing` diagnostic.
- **Live Tier 0 hot-reload & 3-way merge (`M(old_authored, live, new_authored)`):**
  - Editing a `.bp.toml` or `.scene.toml` in `sausage dev` recooks in 5–30 ms and triggers `on_reload` (same as `.rig.toml` and `Kind.Data` in [ADR 0043](0043-show-and-data-assets.md)).
  - `scene.diff(old_scene, new_scene, mut delta)` diffs resolved placements by `InstanceKey` and emits:
    - `Added(placement)` → game spawns new entity.
    - `Removed(key)` → game despawns removed entity cleanly.
    - `Changed { key, old_entry, new_entry }` → game reconciles per field:
      - `Authored` fields (mesh, tint, light, collider shape, sockets) update live immediately.
      - `Init` / `HotState` fields (e.g., world position if physics moved the crate, current HP if combat damaged it) use **3-way merge**: if `live == old_authored`, adopt `new_authored`; if `live != old_authored`, keep `live` (preserving gameplay progress while letting untouched props move live).

### 8. Diagnostics & Observability

- Every validation failure returns a `core.Diagnostic` with stable codes (`scene.unknown_blueprint`, `scene.extends_cycle`, `scene.trait_conflict`, `scene.dangling_override`, `scene.unknown_socket`, `scene.unknown_param`, `scene.bad_value`, `scene.negative_static_scale`, `scene.deep_extends`, `scene.noop_remove`), exact file `path`, dotted `field` path, `expected`, `actual`, `did_you_mean`, `fix`, and provenance chain.
- **`sausage cook --json`** includes a `scene` summary (blueprints resolved, placements count, static-batch count, markers, warnings).
- **`ResolvedScene.inspect()`** emits structured JSON of every flattened placement, its `InstanceKey`, provenance chain, resolved sockets, and static-batch grouping; **`scene.debug_lines(resolved)`** emits `geo.LineSegment`-compatible wireframe lines for markers, sockets, and parent-child attachment links.

## Public API

Slices 1 to 3 as built (builders, some derives and private parts left out):

```blood
namespace scene

pub enum ReloadPolicy { Authored, Init }
pub enum SnapMode { Socket, Relative }
pub struct InstanceKey { pub raw: u64 = 0u64 }            // FNV-1a, 64 bits, of "office.desk.lamp"
pub fn InstanceKey.of(dotted_path: str) -> InstanceKey

// value.blood: one field of a patch
pub enum Val<T> { Unset, Is { v: T }, Param { name: str } }
pub enum Value { Flag { v: bool }, Int { v: i64 }, Num { v: f64 }, Text { v: str }, Nums { v: Vec<f64> }, Texts { v: Vec<str> }, Param { name: str } }
pub struct ListEdit { pub set: Option<Vec<str>>, pub add: Vec<str>, pub remove: Vec<str> }     // tags, tags_add, tags_remove

// schema.blood: what a game's [data] may hold
pub struct Schema { pub kinds: Vec<DataKind> = [] }       // DataKind { name, fields }, Field { name, kind, policy }
pub fn Schema.check(s: Schema) fails { core.Diagnostic }

// blueprint.blood and scene.blood: what authors write, in text or in code
pub struct Patch {                                        // all of it optional
    pub tags: ListEdit
    pub mesh: Option<MeshPatch>                           // and rig, collider, area, light, audio, marker
    pub sockets: Vec<SocketDecl>
    pub parts: Vec<PlacementDecl>
    pub disable: Vec<str>
    pub data: Vec<DataEntry>
}
pub struct PlacementDecl {                                // a part, a placement, or a change to one
    pub key: str, pub bp: str, pub params: Vec<DataEntry>, pub variant: Val<str>, pub parent: str, pub attach: Val<str>, pub snap: Val<SnapMode>
    pub at: Val<core.V3>, pub turn: Val<core.V3>, pub scale: Val<core.V3>, pub remove: bool, pub patch: Patch
}
pub struct Blueprint { pub extends: str, pub traits: Vec<str>, pub params: Vec<ParamDecl>, pub patch: Patch, pub variants: Vec<VariantDecl>, pub meta: Vec<MetaEntry> }
pub struct Scene { pub placements: Vec<PlacementDecl>, pub subscenes: Vec<SubSceneDecl>, pub meta: Vec<MetaEntry> }
pub fn Blueprint.from_toml(source: str, path: str) -> Blueprint fails { core.Diagnostic }      // and Scene.from_toml
pub fn Blueprint.to_toml(b: Blueprint) -> str                                                  // and Scene.to_toml
pub fn Blueprint.normalized(b: Blueprint) -> Blueprint                                         // and Scene.normalized
pub fn Blueprint.check(b: Blueprint) fails { core.Diagnostic }                                 // and Scene.check
pub fn at_line(d: core.Diagnostic, text: str) -> core.Diagnostic                               // the line of a resolver's mistake

// library.blood: the files, which the caller reads
pub struct Library { pub blueprints: Map<str, Blueprint>, pub scenes: Map<str, Scene>, pub sockets: Map<str, Vec<assets.Socket>>, pub names: Vec<str> }
pub fn Library.new() -> Library                           // add_blueprint, add_scene, add_sockets
pub fn Library.reach(l: Library, name: str) -> Vec<str>   // every file that `name` needs, for a cooker to watch
pub fn Library.missing(l: Library, name: str) -> Vec<str> // those of them that are not in it yet

// resolve.blood
pub struct ResolveOptions { pub schema: Schema, pub keep_provenance: bool = false, pub max_extends_depth: u32 = 4u32 }
pub struct ResolveOutput { pub scene: ResolvedScene, pub warnings: Vec<core.Diagnostic> }
pub struct BlueprintOutput { pub blueprint: ResolvedBlueprint, pub warnings: Vec<core.Diagnostic> }
pub fn resolve_scene(name: str, files: Library, opts: ResolveOptions) -> ResolveOutput fails { core.Diagnostic }
pub fn resolve_blueprint(name: str, files: Library, opts: ResolveOptions) -> BlueprintOutput fails { core.Diagnostic }

// resolved.blood: what a game reads, without TOML
pub struct ResolvedEntry {
    pub key: InstanceKey, pub path: str, pub parent: Option<InstanceKey>, pub attach_socket: str, pub attach_joint: u32 = NO_JOINT, pub snap: SnapMode
    pub local: core.Transform, pub world: core.Transform, pub tags: Vec<str>
    pub mesh: Option<MeshFacet>                           // and the others: plain values, with nothing unset
    pub sockets: Vec<assets.Socket>, pub data_kind: str, pub data_json: str, pub provenance: Vec<Provenance>
}
pub struct ResolvedScene { pub entries: Vec<ResolvedEntry> = [] }                              // parents first
pub struct ResolvedBlueprint { pub name: str, pub params: Vec<ParamDecl>, pub variants: Vec<str>, pub scene: ResolvedScene }
pub fn ResolvedScene.to_cooked(s: ResolvedScene) -> Vec<u8>                                    // and of ResolvedBlueprint
pub fn ResolvedScene.read_cooked(bytes: [u8]) -> ResolvedScene fails { core.Diagnostic }       // and of ResolvedBlueprint
pub fn ResolvedScene.by_key(s: ResolvedScene, key: InstanceKey) -> Option<u64>
pub struct StaticBatch { pub asset: str, pub surface: str, pub textures: Vec<str>, pub entries: Vec<u64> }
pub fn ResolvedScene.static_batches(s: ResolvedScene) -> Vec<StaticBatch>                      // one Render.keep_meshes part each
pub fn ResolvedScene.inspect(s: ResolvedScene) -> str

// transform_bind.blood: a world.TransformGraph, and what moves with joints
pub struct SocketLink { pub child: world.Handle<world.TransformEntry>, pub parent: world.Handle<world.TransformEntry>, pub joint: u32, pub socket_local: core.Transform, pub child_local: core.Transform }
pub fn instantiate_transforms(s: ResolvedScene, mut graph: world.TransformGraph, mut links: Vec<SocketLink>, mut handles: Vec<world.Handle<world.TransformEntry>>) fails { core.Diagnostic }
pub fn apply_socket_links(links: [SocketLink], parent_poses: (world.Handle<world.TransformEntry>, u32) -> core.Transform, mut graph: world.TransformGraph) -> u64   // how many it left alone
pub fn ResolvedScene.place(mut s: ResolvedScene, path: str, b: ResolvedBlueprint, at: core.Transform) fails { core.Diagnostic }
pub fn joint_place(m: anim.Affine) -> core.Transform                                           // of anim.Rig.model_space

// reload.blood: what an edit changed, and three values into one
pub struct SameThing { pub was: u64, pub now: u64 }                                            // places in the old and new entries
pub struct SceneDelta { pub added: Vec<u64>, pub removed: Vec<InstanceKey>, pub changed: Vec<SameThing>, pub unchanged: Vec<SameThing> }
pub fn diff(old_scene: ResolvedScene, new_scene: ResolvedScene, mut out: SceneDelta)
pub fn SceneDelta.inspect(d: SceneDelta, old_scene: ResolvedScene, new_scene: ResolvedScene) -> str
pub fn ResolvedEntry.changes(old: ResolvedEntry, new: ResolvedEntry) -> Vec<str>               // "local", "mesh", "data", ...
pub fn merge<T: std.Eq + std.Clone>(old_authored: T, live: T, new_authored: T) -> T            // and merge_f32, merge_v3, merge_transform
pub fn merge_transform_within(old_authored: core.Transform, live: core.Transform, new_authored: core.Transform, metres: f32, degrees: f32) -> core.Transform
pub fn merge_local(old_entry: ResolvedEntry, live: core.Transform, new_entry: ResolvedEntry) -> core.Transform   // and merge_local_within
pub fn merge_data(schema: Schema, old_entry: ResolvedEntry, live_json: str, new_entry: ResolvedEntry) -> str fails { core.Diagnostic }

// patch_toml.blood: small changes to a file that a person wrote
pub struct TomlPatch { pub table_path: str, pub key: str, pub value_toml: Option<str> }        // set, remove, at, turn, scale
pub fn patch_toml(source: str, patches: [TomlPatch]) -> str fails { core.Diagnostic }

// debug.blood
pub fn debug_lines(s: ResolvedScene) -> Vec<geo.LineSegment>
pub fn debug_lines_in(s: ResolvedScene, graph: world.TransformGraph, handles: [world.Handle<world.TransformEntry>]) -> Vec<geo.LineSegment>
```

## As built: slices 1 and 2

What differs from the draft above, and why:

- **Two sets of facets.** Authors fill `MeshPatch` and its like, where each field is `Unset`, a value or `$name`. The resolver gives plain `MeshFacet`s. One struct cannot say "only the tint" or "whatever the parameter has".
- **One `Patch` for everything that changes something**: blueprints, variants, placements and overrides. A part is a `PlacementDecl` too.
- **The tiers.** The draft put a blueprint's own fields above its variants, so a variant could never change a field that the blueprint sets, as in the example of section 2. A variant is above them now. A blueprint's own traits are above its base.
- **Numbers are written with all their digits**, as four decimals and a lossless round trip exclude each other.
- **The files come in a `Library`**, not through three functions. A mistake in a file is then told where it is read, with its line, and `reach` is the list of files that a cooker watches.
- **`parent = "desk"` on a placement** says what it is on, which `attach` needs. It may name a part: `"desk.lamp"`.
- **`[meta]` stays in the structs**, so that writing a file does not lose it. Nothing of it is in what the resolver gives.
- **`packages/scene` does not depend on `world` yet.** Slice 3 needs it.

Rules that the draft left open:

- A trait has facets, sockets, tags and data, and nothing else (`scene.bad_trait`). A `$name` in it is a parameter of the blueprint that uses it. Two shapes for one collider or area are a conflict (`collider.shape`), and so is a tag that one trait adds and the other removes.
- A scene has no parameters, so `$name` in it is `scene.unknown_param`.
- An override of a scene in a scene in a scene has a quoted path: `[subscenes.office.overrides."closet.box"]`. One that names a whole sub-scene has only `at`, `turn`, `scale` or `remove`.
- Every variant is resolved once when its blueprint is, so a mistake in one that nobody chose does not wait.
- `snap = "socket"` with an `at` or `turn` is a warning, and they do not count. A socket in the text counts before one of the same name in the model, with a warning.
- An area that `detects` nothing is only there for others.
- A blueprint that is only a base may lack something, such as a mesh without an asset. It is `scene.missing_value` when it is placed or resolved alone. A cooker should read a trait with `from_toml` only.
- Parts and scenes go 64 levels deep, and a scene has 100,000 things at most (`scene.too_many`).

Codes that section 8 does not name: `scene.bad_toml`, `scene.given_twice`, `scene.missing_value`, `scene.bad_schema`, `scene.bad_trait`, `scene.bad_cooked`, `scene.too_many`, `scene.unknown_scene`, `scene.unknown_variant`, `scene.unknown_parent`, `scene.unknown_kind`, `scene.parts_cycle`, `scene.subscene_cycle`, `scene.parent_cycle`, `schema.unknown_field`, and the warnings `scene.duplicate_socket` and `scene.socket_offset`.

Measured on Linux x86-64 with `--release`, on 2026-12-25, on a machine that other work was running on: 500 placements of blueprints with a base, a trait and two parts each, which makes 1,500 things.

| Step | Time | |
| --- | --- | --- |
| Read the scene's text | 2.1 ms | |
| Resolve it | 5.3 to 5.9 ms | 5.8 to 6.2 ms with provenance |
| Write the cooked JSON | 1.4 to 2.3 ms | 1.25 MB, or 1.69 MB with provenance |
| Read it back | 3.8 to 4.3 ms | |

500 placements of a blueprint without a base or parts take 1.4 to 2.4 ms, and their JSON is 339 KB.

## As built: slice 3

`transform_bind.blood`, `reload.blood`, `patch_toml.blood` and `debug.blood`. What differs from the draft, and why:

- **`instantiate_transforms` can fail.** A game may give it a list that it has changed, where a parent is missing or late. That is `scene.not_whole`, and nothing has changed then. It also refuses things more than 64 levels deep (`scene.too_many`), as `TransformGraph` cannot sort more.
- **`apply_socket_links` gives how many links it left alone**: those whose thing is gone, and those whose pose is not finite, which keep their last place. So NaN does not get into the graph, and it is not silent either.
- **A joint is given from its model's origin, not in the world**, as a `core.Transform`. `joint_place` makes one from `anim.Rig.model_space`. The matrices of `Rig.skin` do not do, as the bind pose is taken out of them.
- **`scene.diff` and not `diff_scenes`**, as section 7 has it. `changed` has a small struct, as tuples have no `std.Json`.
- **`TomlPatch.value_toml` is optional.** None takes the key or the table away, which "Limits" asks for.
- **New dependencies:** `world` and `geo` (Ring 0), and `anim`, which `assets` needs already.

Changes to slice 2:

- **Two paths with one `InstanceKey` are refused**: `scene.same_key`. FNV-1a gives `TZwNfgG0n9n` and `xHRhDU1jSoh` the same 64 bits, which is what the test uses.
- **`ResolvedEntry.world` of a thing at a socket** joins the socket's place and the thing's own first, and puts them on the parent then. The graph can only do it in this order, and it is what matrices give. It was the other way around, which is another place when the parent's scale is not the same along each axis. Otherwise only the last bits differ.

`world` says where a thing on a joint is **as if that joint were at its model's origin**: a lamp in a hand is at the feet. The same goes for all that is on that lamp, for the graph until the first pose, and for `debug_lines`. After a pose, take `TransformGraph.world_of` and `debug_lines_in`.

Rules of the merge:

| | live untouched | live changed | both changed |
| --- | --- | --- | --- |
| `Authored` | the new file | the new file | the new file |
| `Init`, and a place | the new file | live | live |

- Touched means: not the same number any more. 0 and -0 are the same, `q` and `-q` are the same turn, and there is no tolerance. `merge_transform_within` has one, for places that went through a physics engine.
- A live NaN is nobody's progress and takes the new value. A NaN from the file changes nothing.
- Place, turn and scale are merged each for itself. A point, a color and a list are one value.
- A thing that the file puts on another thing or socket goes where the file says, whatever the game did (`merge_local`). A place on the old parent means nothing on the new one.
- A renamed thing, or a part of another thing, is one removed and one added. Its live state is gone.
- `merge_data` keeps what the game's struct has besides the schema's fields. A field with `Init` that the struct does not have is `scene.bad_data`. When the kind of the data is another one, all of it is new.
- For `diff`, too, 0 and -0 are the same. A thing with NaN in it, which the resolver never gives, is changed every time. Provenance does not count. A game takes `added`, `changed` and `removed` in this order, and then nothing is ever on a thing that is not there.

Rules of `patch_toml`:

- It is `toml.edit` of std for the edits, with these on top. The result is read again and compared with what was wanted. If it is more or less than that, it is `scene.bad_patch`, and the caller still has the old text.
- Fields are found as the reader finds them (`At`, `cast-shadow`, `shape = { box = 1 }`), as a second spelling beside the first is a file that no longer reads. A short form gets its table: `a = "x"` becomes `a = { bp = "x", at = ... }`.
- In a list of the same length only the items that differ are written, so comments in it stay. A number that is there already keeps its spelling: `1` stays when `1.0` is wanted. Alone in `[params]`, `[data]` and `[meta]` it does not, as the kind of a value is seen from it there.
- A table that is taken away goes with the comment right above its header and those between its keys. Other comments near it stay, and so does one that begins the file. One blank line may go too, so that no gap is left. A table that was only there by what was in it (`a.b.c = 1`) goes with the last of it.
- An override (`subscenes.*.overrides.*`) or a change to a part (`parts.*`) goes with the last thing in it, as an empty one says nothing ([ADR 0093](0093-visual-editor.md)). It stays when somebody wrote a comment about it. An empty facet or `[data]` always stays, as it says that the thing has one.
- A whole table cannot be replaced when it has a header. `remove` and then `set` does it, in one call.
- It does not look at whether a value makes sense in a scene. The caller reads the result with `Scene.from_toml`.

New codes: `scene.same_key`, `scene.not_whole`, `scene.bad_data`, `scene.bad_patch`.

Measured on the same machine in the same way, also beside other work: 500 placements with two parts each, which makes 1,500 things. The medians of 200 runs, and two such runs differed by 2 % at most.

| Step | Time |
| --- | --- |
| `instantiate_transforms` | 0.17 ms |
| A tick: `apply_socket_links` with 100 links, and `propagate` of all 1,500 | 0.028 ms |
| `diff`, with one thing moved or none | 0.10 ms |
| `patch_toml` of one place, in a file of 39 KB | 0.60 ms |
| `patch_toml` of ten places | 0.65 ms |

## As built: slice 4

- **How the cooker learns the schema.** `[targets] schema = "sim.schema"` names a function without arguments that returns a `scene.Schema`, as `request` and `seat` name theirs. The CLI generates a program of a few lines that prints it, in a workspace of its own (below), and keeps the answer in `.sausage/scene.schema.json`. It is built again only when a package that the function can reach has changed, and the schema is one of the sources of every scene and blueprint. The draft had each game write that file by a command of its own (`sausage x schema`): then a schema that somebody forgot to write again checks files by old rules, silently. `cook`, `run`, `test`, `build` and `x` fail when the schema cannot be had (`scene.no_schema`). `sausage dev` goes on with the last one, and asks again after each build that works. Without the key there is no schema, and `[data]` is refused.
- **The schema's own workspace** (since 2026-12-25; before, the program was a member of the game's). `blood build` loads every package of its workspace: a syntax error or an unknown name in any of them stops it, while types are checked only in what the program reaches. So a wrong name in `tests/` stopped all cooking. Now `.sausage/schema` is a workspace with the packages that the function can reach, by the manifests, and the program.
  - Blood 0.0.19 refuses a member outside of the workspace's folder, and a path dependency that is no member. So the packages are copies. Each is in the folder it has in the project, so their paths to each other hold, and the compiler names the places of the project (`sim/src/data.blood:6:26`). `package.lock` comes along.
  - Links would save the copies, but Blood cannot make them on Windows.
  - Tests that are in a reached package are part of it, so a wrong name in them does stop the cooking (`scene.no_schema`). A wrong type in a function that the schema does not call never did, and still does not.
  - `sausage check` and `blood check` see the project's packages as before, and not the copies. What they no longer see is the program, so a `schema` that returns something else is told by the next command that cooks.
  - The program that older versions left in `.sausage/dev/schema` is taken away.
  - Measured on Linux x86-64 at a load average of 18, a whole `sausage cook` in a game made with `sausage new`, before and after: after an edit of the schema 268 ms and 279 ms (medians of 20), with nothing built yet 2.4 s and 2.5 s (medians of 3).
- **Cooked output.** `.bp.toml` and `.scene.toml` keep their names and hold the JSON of `ResolvedBlueprint` and `ResolvedScene`, without provenance. The key of a cooked file is the content of its sources, so an edit of a comment cooks the file again only to find that nothing changed.
- **Sources.** Each file is cooked from everything in `Library.reach`, also from names that are not there yet, and from the cooked sockets of its models. A model that changes only its vertices does not cook a scene again.
- **A blueprint that is only a base** and lacks a value on its own cooks to one that `read_cooked` refuses (`scene.bad_cooked`), and `sausage cook` lists it as "only for others to build on". So does a file that uses parameters it does not declare and could be a trait. Placing the first kind is `scene.missing_value`, as before.
- **A mistake is told once**, in the file it is in, however many files it stops. They all keep their last good version.
- **Names of assets are not checked for being there**, as in the other text files. `[assets] leave_out` does look into scenes and blueprints, and into the text of their `[data]`.
- **`redirects.toml`** has names in quotes:

  ```toml
  [blueprints]                          # scenes too; the ending may stay away
  "props/crate" = "props/chest"
  [assets]                              # a file takes its parts along: kit.glb#Post
  "kit.glb" = "models/kit.glb"
  [fields]                              # only names in the game's [data]
  loot = "loot_table"
  ```

  `[fields]` is only for `[data]`, as the engine's own fields are not a game's to rename. Chains are followed. `scene.bad_redirect` refuses a circle, an old name that is still there, a field that the schema still has, and a name of another kind. `[meta]`, tags and keys are never rewritten. Each use of an old name is a warning (`scene.redirected`). What is cooked is the text that `--fix` would write, so both agree.
- **`sausage cook --fix`** replaces the span of each name and no other byte. The replacement is `rewritten` in `packages/cook/src/redirects.blood`, which `patch_toml` can take over.
- **`sausage cook --show NAME`** lists the things of a scene or blueprint, and with `--json` gives `inspect()` with provenance.

Measured on 2026-12-25 on Linux x86-64, at a load average of 13 from other work. An edit of a base that 500 placements with a trait and two parts each are made from (1,500 things):

| Step | Median | Worst |
| --- | --- | --- |
| `sausage cook`, by its own clock (30 edits) | 10 ms | 16 ms |
| The whole `sausage cook` process | 12.4 ms | 20.8 ms |
| `sausage dev`, from saving the file to the runner's word that `on_reload` ran (500 placements without parts, 20 edits) | 33.4 ms | 33.9 ms |

The last one is more than the cook, as `sausage dev` looks for edits every 15 ms and waits for a file to settle. The program that ships, looked at with `nm`, has 18,424 symbols, of which none is of `toml` and none of the resolver.

## As built: slice 5

`packages/cook/src/scene_gltf.blood` turns the nodes of a model into the text of a `.scene.toml`, and the reader of slice 1 reads it. So the checks, closed fields, redirects and overrides are those of any other scene. That text is also what the key of a cooked scene is made from: a new export that changes only vertices does not cook the scene again.

**What a node becomes**

| Node | Thing |
| --- | --- |
| Has a mesh, or a property that is a field | A placement |
| Empty with something in it | A placement with the tag `group` |
| Empty with nothing in it, on a thing with a mesh, blueprint or rig | A socket of that thing |
| Any other empty with nothing in it | A marker; its kind is the name without Blender's `.001` |
| Skinned mesh, joint, and what is below them | Left out, `gltf.scene_figure` |
| Lamp, camera, mesh without faces | Left out, `gltf.scene_left_out` |

- **Keys** are flat: a parent is `parent = "KEY"`, so an object keeps its key when it is put on another one. Letters, digits, `_` and `-` stay, other ASCII is `_`, and any other letter is `u` and its number. Over 64 bytes, the first 47 and a hash stay. Blender itself writes dots and most people write spaces, so these change without a word; other signs are told once for the file (`gltf.odd_name`).
- **A name that several objects share** gets the names above it in front, for all of them (`Set_001-Chair`), with the warning `gltf.same_name`. A number would depend on the order in the file. Two that nothing tells apart are an error.
- **Custom properties** (`extras`) are fields of a placement, with dots for tables: `bp`, `marker.radius`, `data.hp`. Shapes can come from the object's own mesh: `collider` is `box`, `hull` or `mesh`, and `area` is `box`. With `bp`, the object's mesh is only for the artist. An unknown name at the top is a warning (`gltf.unknown_property`), as add-ons write their own; an unknown field inside a facet or `[data]` is an error, as everywhere.
- **Meshes** are the new parts `level.glb#scene/MESH`, one for each mesh of the file and in its own space. The parts `level.glb#Crate` of ADR 0055 have the turn and scale of their object in them, so they would be turned twice, and there is one for each object. A scene's mesh is cooked only when a scene places it. `meshes = "scene"` in the `.model.toml` leaves out all others.
- **Places.** A scene multiplies the scales of parent and child axis by axis; glTF multiplies matrices. Where the two differ, the child gets the turn and scale that lead to the same place. Where none do (uneven scale above a turned child gives a shear), the position stays exact, the turn and scale are the nearest, and `gltf.skewed` says so. Scale 0 is `gltf.flat_node`, and more than 64 levels are `gltf.too_deep`.

**Departures**

- `level.glb#scene` is not an asset that a game reads alone. It is cooked into the `.scene.toml` that mounts it, and reading it gives an empty scene and a diagnostic that says so. `sausage cook --show level.glb#scene` works.
- `remove = true` on a thing now takes away what is on it too, in every scene, unless an override puts that on another thing. Before, each child had to be removed by name, which with a layout of nested objects is a list that the next export breaks. An override of a child that went this way is `scene.dangling_override`.
- `sausage cook --fix` cannot write into a `.glb`. An old name in a custom property goes on working through `redirects.toml`, with a warning to change it in the modelling program.
- When a scene fails, the meshes that its last good version names stay.

**Measured** on 2026-12-25 on Linux x86-64, at a load average of 9 to 12 from other work. A `.glb` of 1.3 MB with 500 objects in 10 rooms, which share 25 meshes of 2,000 vertices. Times are for the whole `sausage cook` process.

| Step | Median | Worst |
| --- | --- | --- |
| First cook (10 runs) | 374 ms | 417 ms |
| After an export that moves one object and turns the order around (30 runs) | 377 ms | 422 ms |
| First cook with `meshes = "scene"` (10 runs) | 25 ms | 31 ms |
| After an export, with `meshes = "scene"` (30 runs) | 24 ms | 35 ms |
| `sausage dev`, from saving a similar level to the word that `on_reload` ran, without `meshes = "scene"` (20 exports) | 235 ms | 281 ms |

Without the setting, nearly all of the time goes into 500 meshes by name and all of the level as one mesh, which a scene does not use.

**Not proven:** one level exported by Blender 5.2 was cooked by hand and came out right; the tests make their glTF in code. Other exporters were not tried.

## As built: slice 6

`examples/sandbox_scene`: 103 things out of 23 blueprints and three scenes in a scene, and the watcher, whom the game places at a marker (107 in all). `tools/proof.ts` edits a copy of it while `sausage dev` plays it without a window.

What a game needed and `packages/scene` did not have. It is there now, without a dependency on Render or Physics:

- **`ResolvedScene.place(path, blueprint, at)`** puts a cooked blueprint into a running level, for whoever is placed by the game and not by a file. After that it is a thing like any other, also for `diff`.
- **`ResolvedScene.static_batches()`** gives the groups that `inspect()` counted: one mesh, surface and list of textures each, ready for `Render.keep_meshes`.
- **`SceneDelta.unchanged`** pairs the things that stayed the same with their new places in the list. Every game that keeps its live things beside `entries` needs that.
- **`merge_local_within`** is `merge_local` with the tolerance of `merge_transform_within`. A crate that settled in physics is off by a hair, and still where the file put it.
- **The resolved types can be in a game's state** (~~`bind.Pack`,~~ `core.HotState`, alone since [ADR 0101](0101-hot-state-save-and-load.md)). They have to be: the show is new after each reload, and the merge needs what the files said before.
- **`InstanceKey.of` takes no heap** (`core.fnv1a_str`), and neither does `anim.Rig.model_space_into`, which slice 3 needs in every tick. `time.AreaSpace.reserve` makes the room again that a loaded state has lost.

How the parts go together, which the example shows:

- The old level, the live things (one for each entry, in the same order), the graph, the links and the areas are in the state. Everything on the GPU and all sounds are in the show.
- An edit is taken in two halves. Everything that can fail comes first and writes nothing into the state; then bodies are removed, changed and added. So an edit that the game refuses leaves the level whole.
- What physics moves is a root, and drives its place in the graph. What the game moves is driven from the graph. A tick is: physics, joints and doors, `propagate`, areas.
- The graph, the links and the areas are made anew after an edit. That is simpler than changing them, and happens once for each edit.

Where it was awkward, and left so:

- **About 100 lines of `level.blood` turn facets into bodies and areas**, and every game with physics will write them again: whole sizes into halves, scale, hulls and meshes out of cooked models, names of layers and clocks. `packages/scene` must not depend on Physics, so they belong in an optional package beside it. *Built since: `packages/scene_physics`, [ADR 0088](0088-scene-physics.md).*
- **`[collider]` has no mass, friction, bounce, sweep or upright motion.** The example has `mass` in `[data]` and knows the watcher by its tag. *Built since, ADR 0088.*
- **The engine's own surface knew no `tint`,** so the example had a shader for it. Mended on 2026-12-25: `DrawMesh` and `KeptMesh` have a `tint`, which the built-in surface and its outline show ([ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md)). The game hands it on with `m.tint.packed()`.
- **A variant is chosen when the level is cooked.** A crate that breaks while the game runs needs the name of its broken mesh in `[data]`.
- **A parameter has to be handed on by each blueprint in between**, with its default written again. An edit of the default of `paint` in `kit/fixed` recolors the floors, and not the walls, as `kit/wall_run` has its own.
- **The level is twice in the state**, as it was read and as it is now: about 1.3 KB of JSON for each thing. It is in every checkpoint and take.
- **A mistake in any package of the project stopped the cooking of scenes**, also one in `tests/` or `dev/`. Mended on 2026-12-25: only one in a package that the schema function can reach does, see slice 4.
- **Smaller ones.** `[rig]` needs an `asset`, so a model with clips and no figure names them in `[data]`. A light has no `at` and has to be a part. `[marker]` gives `facing` in degrees. `static_batch` on something that moves is no warning. What is on a loose thing cannot have a collider of its own.

In use nowhere in it: `level.glb#scene` (slice 5), `rig.anim`, `turn` of a collider and of a scene in a scene, an area on another clock than `world`, and `[assets]` and `[fields]` of `redirects.toml`.

## Rollout

Each slice ships with unit tests, negative/diagnostic tests covering every error code, and (for hot paths) `@budget(max_heap_allocs: 0)` checks.

| Slice | Files | Needs | Proof |
| --- | --- | --- | --- |
| **1. Core IR, TOML & Dual-Parity** (built) | `packages/scene/package.blood`, `schema.blood`, `blueprint.blood`, `scene.blood`, `toml_read.blood`, `toml_write.blood`, `workspace.blood` | — | Round-trip property test (`from_toml(to_toml(x)) == x`) across every facet, shorthand, and marker; 30+ malformed/typo inputs emit exact `core.Diagnostic` with `did_you_mean`. |
| **2. Resolver, Variants, Traits & Provenance** (built) | `library.blood`, `resolve.blood`, `resolved.blood`, `resolve_tests.blood` | 1 | Linear `extends`, CUE sibling-trait conflict failure, `[params]` substitution, `[variants.*]`, `tags_add`/`tags_remove`, `remove = true`, dangling-override hard error, cycle detection, provenance chain output, and negative-scale warning on `static_batch`. |
| **3. `TransformGraph`, Sockets & 3-Way Reload** (built) | `transform_bind.blood`, `reload.blood`, `patch_toml.blood` | 2 | Static & skeletal socket attachment into `world.TransformGraph` (`@budget(max_heap_allocs: 0)` on `apply_socket_links` + `propagate`); 3-way merge preserving live runtime position/HP while adopting untouched authored changes; surgical `patch_toml` preserving comments and blank-line sections byte-for-byte. |
| **4. Cooker & `sausage dev` Integration** (built) | `packages/assets/src/kinds.blood`, `packages/cook/src/kinds.blood`, `packages/cook/src/scene.blood`, `packages/cli` (`--fix` for `redirects.toml`) | 2 | Editing a base `.bp.toml` recooks dependent `.scene.toml` in <30 ms; live Tier 0 hot-reload in `examples/dev_proof`; `redirects.toml` + `sausage cook --fix` rewrites references cleanly; ship build links zero `toml`. |
| **5. Blender `level.glb#scene` Extraction** (built) | `packages/cook/src/gltf_scene.blood`, `packages/cook/src/scene_gltf.blood` | 4 | Exported Blender multi-room `.glb` mounts read-only under `[subscenes.*]` with sparse overrides; re-exporting `.glb` moves meshes/sockets without touching hand-authored `.scene.toml`. |
| **6. Acceptance Lab** (built) | `examples/sandbox_scene`, `compat/checks.toml` | 3, 4 | Modular multi-room level with prop variants, skeletal socket weapon mount, markers, `Kept` static batches, and live Tier 0 blueprint reload verified via headless filmstrip + `ResolvedScene.inspect()`. |

```text
1 ── 2 ──┬── 3 ──────┬── 6
         └── 4 ── 5 ─┘
```

**In parallel:** Slices 3 and 4 run side by side once Slice 2 lands; Slice 5 follows Slice 4 without blocking Slice 6.

## Left out

- **A live runtime scene tree / OOP `Node` hierarchy:** Deliberately absent; `world.Pool<T>`, `SparseMap<K, V>`, and `TransformGraph` own runtime layout.
- **Visual 3D editor UI (`packages/edit`):** Separate dev-only package later; this ADR provides the canonical TOML format, `patch_toml`, provenance, and `SceneDelta` it builds on.
- **World streaming / async spatial chunk loading:** Games compose multiple `.scene.toml` rooms and load/unload them via `AssetScope` ([ADR 0027](0027-scoped-assets-and-transitions.md)); open-world cell streaming waits for an open-world game.
- **Compile-time Blood macro reflection for `[data]`:** `scene.Schema` + `std.Json` works cleanly with Blood `0.0.19` today; a `@derive(scene.Data)` macro can generate `scene.Schema` later without changing `.bp.toml` or `.scene.toml`.
- **Save-game serialization:** Save files store `sim.GameState` via `packages/save` ([ADR 0028](0028-save-data-and-storage-paths.md)), not `.scene.toml`.

## Rejected

- **Godot-style `.tscn` / Editable Children:** Synthetic `load_steps` and `sub_resource` IDs cause constant merge conflicts, and Editable Children silently drops overrides when upstream children are renamed.
- **`.uid` / `.meta` sidecar files:** Fight `git mv`, clutter diffs, and desync when AI agents or scripts move files outside an editor. Logical paths + temporary `redirects.toml` + `sausage cook --fix` keep Git clean.
- **Inheriting directly from `.glb`:** Causes re-import clobbering and stale caches. Wrapping `.glb` parts (`kit.glb#Post`) and mounting read-only `level.glb#scene` sub-scenes enforces single-writer-per-file.
- **Factorio-style silent unknown keys:** Hides typos in blueprints until playtesting. Closed schemas + `[meta]` escape hatch catch every typo at cook time.
- **RFC 7396 or RimWorld array merging:** Wholesale array wipeout on single edits or un-clearable append-only lists both surprise authors. Explicit replace + `_add`/`_remove` ops + `remove = true` tombstones are unambiguous.
- **Evaluating OpenUSD-style composition arcs at runtime:** Adds memory/CPU overhead and debugging complexity for zero runtime gain; flattening at cook time gives flat zero-alloc runtime structures.
- **Coupling `packages/scene` directly to `Render` / `Physics`:** Would force every game to accept one rigid entity lifecycle instead of owning its `Pool<T>` / `Show` wiring.

## Limits & Where Evidence Is Thin

- **No level-authored game on Sausage yet:** Every facet and override rule comes from industry post-mortems and Sausage's existing `rig`/`look`/`assets` patterns, not a shipping 500-prop Sausage level. Slice 6 (`examples/sandbox_scene`) must stress-test real multi-room authoring, hot-reload latency, and `patch_toml` round-trips before expanding the facet set.
- **Cook-time schema sync:** The schema is had by building a small program, so the first cook after an edit of `sim/` waits for Blood (0.5 s in the game that `sausage new` makes), and a game whose code does not compile cannot be cooked but by a running `sausage dev`.
- **Cooked JSON size at huge scale:** Fine for hundreds to a few thousand placements (about 0.7 to 0.8 KB for each thing). If an open-world level reaches 50,000+ placements and load time becomes measurable, `ResolvedScene.to_cooked` / `read_cooked` can swap to ~~`bind.Pack`~~ the bytes of `core.HotState` ([ADR 0101](0101-hot-state-save-and-load.md)) behind the exact same API with zero authoring-format change.
- **Surgical `patch_toml` scope:** Covers scalar/array value edits and adding/removing keyed tables for `sausage_edit`. Complex structural refactors (splitting files, reordering traits) still rely on canonical `to_toml()` or direct text edits.
