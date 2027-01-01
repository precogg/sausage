# ADR 0082: General Navigation, Pathfinding and Local Steering (`packages/nav`)

- **Date:** 2026-12-25
- **Status:** Accepted. Slices 1 to 7 are built, with the changes in [As built: slice 1](#as-built-slice-1), [As built: slice 2](#as-built-slice-2), [As built: slice 3](#as-built-slice-3), [As built: slice 4](#as-built-slice-4), [As built: slice 5](#as-built-slice-5), [As built: slice 6](#as-built-slice-6) and [As built: slice 7](#as-built-slice-7). [Lanes, and doors that open in turn](#as-built-lanes-and-doors-that-open-in-turn) came after them.
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0032](0032-core-math-geometry-and-rng.md), [ADR 0038](0038-procedural-geometry-and-parametric-layout.md), [ADR 0052](0052-parametric-humanoid-starter-figure.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0078](0078-a-state-machine-and-a-grid-for-neighbours.md)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (the engine's types save with `core.HotState` and no longer derive `bind.Pack`)

## Decisions settled with the owner

**Answered on 2026-12-25:**

1. **Graph suite in `packages/nav`:** One shared Ring 0 contract (`AgentProfile`, `AreaMask`, `AreaCosts`, `QueryScratch`, `OffMeshLink`) covering **`NavMesh`** (convex polygons + portals + pure-Blood 2D/2.5D `geo` builder), **`NavGrid` + tiled `FlowField`** in the core rollout, and **`LayeredNavGrid` + chunk-perimeter HPA\*** as follow-on slices in the same package.
2. **Future 3D triangle-soup voxel NavMesh baking:** Keep Ring 0 `packages/nav` 100% pure Blood over a canonical serializable `NavMesh` asset. Commit to a **pure-Blood offline voxel baker** in `packages/cook` (à la Rust's `rerecast`, zero C++ dep, cross-platform deterministic) as a later follow-on ADR when a 3D level-authored game needs it, rather than pulling in C++ Recast.
3. **Local avoidance suite:** Ship **`ContextSteer16`** (16-slot analytical Interest/Danger with TTC/VO danger projections + corridor clamping) + lightweight **Predictive TTC separation** (and optional PBD overlap-pushback hint) as the built-in toolkit. Leave fixed-buffer Asymmetric ORCA in `Left out` until a cooperative non-ragdoll crowd game demands formal velocity-obstacle guarantees (keeping the `AgentRole` / `NavAgentFeedback` seam ready so it is purely additive later).
4. **`packages/human` decoupling:** Prove `packages/nav` first in Ring 0 unit tests and `examples/sandbox_nav`, then add a dedicated final slice integrating `packages/human` so `human.Active.steer` consumes `nav.NavIntent` and handles off-mesh `Step` / `Vault` / `Reach` traversal handoffs cleanly while keeping its local physical edge-guard reflex.

## Context

Today Sausage's only navigation code lives in [packages/human/src/navigation.blood](../../packages/human/src/navigation.blood): three forward capsule casts coupled directly to `human.Active`, `platform.Physics`, and `human.Traversal`. That works for dodging a single post on an open field, and cannot handle rooms, corridors, doorways, multi-floor stairs, destructible grids, or crowds.

Meanwhile, Sausage already has strong Ring 0 foundations that general navigation should build directly on:
- [world.SpatialGrid2D](../../packages/world/src/grid2d.blood) ([ADR 0078](0078-a-state-machine-and-a-grid-for-neighbours.md)): deterministic neighbor search sorted by distance then ID, zero allocations after `new`.
- [packages/geo](../../packages/geo/package.blood) ([ADR 0038](0038-procedural-geometry-and-parametric-layout.md)): 2D polygons, ear-clipping triangulation, `Path2D`, `Obb2`, `Aabb`, and `geo.LineSegment` debug lines.
- [packages/human](../../packages/human/src/steering.blood): physically driven active-ragdoll characters with real inertia, bounded turn rates, reversal braking, stumble/knockdown states, and physical traversal (`Step`, `Vault`, `Reach`, `Hang`).

### Lessons from other engines

| What works in production | What burns teams in production |
| --- | --- |
| **Clean split between baking, graph query, corridor tracking, and local steering** (Detour `dtPathCorridor` + `dtLocalBoundary`; Bevy `rerecast` / `vleue_navigator` / `landmass`). | **Global `agentRadius` tuning trap & voxel leaks** (Recast): tweaking radius globally eats doorways; large voxels bleed through thin walls or silently kill staircases when one riser exceeds `maxClimb`. |
| **Supporting Grid & Layered Grid alongside NavMesh** (why Unity devs pay for Aron Granberg's *A\* Pathfinding Project*): instant runtime cell edits, true clearance for multi-radius agents, and zero baking delay for destructible/tile/RTS games. | **Polyanya as a sole NavMesh backend:** Exact Euclidean paths shine on unweighted 2D meshes, **but terrain cost weights (mud/road/hazard) break straight-line interval propagation (Snell's Law)** and dynamic radii hurt performance. |
| **3-tier dynamic obstacles:** (1) `O(1)` area flags/costs for doors & hazards, (2) local steering for movers, (3) dirty-chunk or tile rebuilds only for structural walls. | **Full dynamic navmesh rebuilds on the main thread** (Unreal) cause frame spikes and silent `MoveTo` failures; `dtTileCache` is subtractive-only (cannot add bridges); Godot `sync()` seam matching hits float tolerance pain. |
| **Factorio FFF #317 chunk-perimeter components (HPA\*)** and **Elijah Emerson tiled byte-sized Flow Fields** (*SupCom 2*): O(1) steering lookup for 100–10,000 shared-goal units at 2 bytes/cell. | **Raw ORCA/RVO2 as the only local solver:** Symmetric head-on deadlocks in doorways, **"ice-skating" that ignores active-ragdoll/vehicle inertia**, crashing into stationary/player actors without `locked` hacks, and shoving agents off navmesh edges. |
| **Andrew Fray's Context Steering** (GDC / *Game AI Pro 2*): zero vector-cancellation deadlocks, natural inertia/turn-rate bias, clean gameplay composition, and trivial 3D/Tape inspection. | **Black-box off-mesh link coroutines** (Unity `NavMeshLink`, UE `NavLinkProxy`, Godot `NavigationLink3D`): orphaned `isOnOffMeshLink` flags permanently freeze AI when ragdolled/tackled mid-vault, and crowds pile onto one ladder. |
| **Explicit velocity/intent handoff + actual-velocity feedback** (UE `RequestDirectMove` + physics feedback): cleanly separates navigation from kinematic vs. active-ragdoll locomotion. | **Naive XZ flattening:** Breaks on overlapping bridges/stairs during nearest-poly lookup and funnel string-pulling. **C++ float queries:** Non-deterministic across platforms/compilers. |

## Decision

`packages/nav` is **Ring 0 and optional** ([ADR 0074](0074-core-and-optional-modules.md)): `caps: []`, zero `needs`, zero FFI. It depends only on `core`, `world`, and `geo`.

All hot-path queries, corridor steps, flow-field lookups, and local steering evaluations are **deterministic** and **allocate zero heap memory** (`@budget(max_heap_allocs: 0)`).

### 1. Shared Vocabulary, Determinism & Zero-Alloc `QueryScratch`

Every graph backend shares one set of Ring 0 contracts:

- **`AgentProfile`:** `radius`, `height`, `max_climb`, `max_slope_deg`, `capability_mask: u32` (for off-mesh links, e.g., `STEP | VAULT | CLIMB | DROP`), `area_mask: AreaMask` (32-bit include/exclude mask), and `area_costs: AreaCosts` (32 multipliers from 1/256 to 1000, `1.0` default).
- **`NavVersion`:** A `u32` in a struct of its own, compared only for equality, bumped whenever area flags, cells, or tiles change, allowing corridors and cached flow tiles to detect staleness in `O(1)`.
- **`QueryScratch` (caller-owned, reused across queries):**
  - Nodes stamped with a generation (never zero-fills between queries except on `u32` wrap).
  - Flat array-backed binary min-heap with **deterministic tie-breaking** `(f_cost, h_cost, node_id)` — zero hash maps anywhere in `packages/nav`.
  - One flat list of nodes with cost, `parent` and `via` (a link or a direction), and a bounded corridor. Costs are whole `u64` numbers: their sums are exact in any order.
  - Hard node-expansion limit (the field `max_nodes`, apart from the capacity, which must hold every node of the graph) so an unreachable goal on a huge graph degrades gracefully to `.Partial` (closest reached node) instead of spiking a frame.

### 2. `NavMesh`: Convex Polygons, Portals, Multi-Floor Lookup & Corridors

Where this section and [As built: slice 2](#as-built-slice-2) differ, the latter holds.

#### Representation (Canonical & Serializable)
- **Convex polygons** (3–8 vertices per polygon, counter-clockwise in XZ viewed from +Y) referencing a shared `Vec<core.V3>` vertex pool, organized into optional **tiles** (`tile_id: u32`) so structural updates can swap one tile without touching the rest.
- **Pre-wound portal edges:** Every shared edge stores `neighbor_poly`, `left_vert`, `right_vert` (canonical left/right ordering looking from `poly` into `neighbor_poly`, eliminating funnel winding bugs), and **`portal_width: f32` / `min_clearance: f32`** for cheap per-agent radius filtering.
- **Vertical layer awareness:** Every polygon stores `(min_y, max_y)`, `layer: u16`, `area_id: u8`, and `flags: u32`. Horizontal lookup indexes polygon AABBs in a Ring 0 spatial grid (`XZ`), then resolves vertical overlap strictly against `(min_y, max_y)` and agent `height` / `max_climb` — never flattening stacked floors or bridges.
- **Off-mesh links (`OffMeshLink`):** Stored directly on the `NavMesh` (and addable/toggleable dynamically at runtime, avoiding Unreal `NavLinkProxy` spawning pain) with `start_pos`, `end_pos`, `start_poly`, `end_poly`, `kind: LinkKind`, `capability_bit: u32`, `cost: f32`, `bidirectional: bool`, `slot_capacity: u16`, `timeout_ticks: u16`, and `enabled: bool`.
- **Canonical serializable format (`NavMesh.encode` / `decode`):** Pure Ring 0 data that can be built at runtime from `geo` polygons **or** loaded from a cooked offline asset (future pure-Blood voxel baker in `packages/cook`).

#### Pure-Blood 2D/2.5D Polygon Builder (Ring 0)
- `nav.build_from_polygons(walkable_polys, obstacles, opts)` takes `geo` 2D outlines (and optional height/slope + holes), resolves holes via bridge cuts, triangulates using `packages/geo` ear-clipping, merges adjacent triangles into convex polygons via **Hertel-Mehlhorn** (guaranteed ≤ 4× minimum convex count, dramatically fewer nodes than raw triangles), computes portal adjacency + widths + clearance, and validates winding/finiteness with `core.Diagnostic`.
- Instant, zero voxelization artifacts, ideal for procedural arenas, sports fields, indoor floorplans, and top-down levels.

#### Corridor Pathfinding & Hardened SSFA
- **A\* over polygons** using portal-edge-midpoint + LOS-aware heuristic (reducing long-thin-triangle bias while preserving full `AreaCosts` support and `OffMeshLink` traversal).
- **`NavCorridor` (fixed-capacity ring/array per agent):**
  - Tracks the active polygon sequence (`polys[0..len]`), current index, cached target, and `nav_version`.
  - **Local advancement:** Moves the corridor head as the agent crosses portals; triggers a global A\* replan only when the agent leaves the corridor, the goal drifts past threshold, a remaining polygon's `area_mask`/`flags` become invalid, or a staggered replan budget fires.
  - **Hardened 3D-projected SSFA (Simple Stupid Funnel Algorithm):** Walks strictly along the corridor's pre-wound portals (never projecting across disconnected vertical layers), guards collinear/degenerate portals with explicit epsilon checks, and re-projects output corners onto the originating polygon planes for accurate `Y` elevation.
  - **Local boundary & corridor clamping:** Extracts nearby non-portal wall edges from the current and next polygons (`LocalBoundary`, fixed cap 16 segments) and clamps/projects steering outputs so local avoidance **never** pushes an agent off walkable space.
  - **Sliced `optimize_topology`:** Periodically short-circuits unnecessary detours when avoidance pushes an agent into an adjacent polygon.

### 3. `NavGrid`, `LayeredNavGrid`, Tiled `FlowField` & Chunk-Perimeter HPA\*

For genres where grids beat NavMeshes (destructible worlds, tile tactics, roguelikes, RTS swarms):

- **`NavGrid` (2D dense):** Flat row-major cells storing `area_id: u8`, `flags: u32`, `elevation: f32`, and **Harabor-Botea clearance** (the largest walkable square with this as its lowest cell, up to 32). One grid serves bodies of 1 to 32 cells across, in `O(1)` per neighbor expansion on even ground without closed areas, and by a look at the body's own cells otherwise. Supports 4-way and corner-cut-safe 8-way A\* plus instant cell edits (`set_cell`, `set_rect`, `set_area`, `set_flags`) that bring the clearance up to date themselves, bump `NavVersion` and stamp the affected chunks with it.
- **`LayeredNavGrid` (multi-floor, Slice 4):** Sparse column-stacked layers per `(x, z)` cell (Aron Granberg *A\*PP* style) for multi-story modular/destructible levels without voxel NavMesh baking.
- **Tiled Byte-Sized `FlowField`:**
  - A fixed pool of `N × N` tiles (default `16 × 16` cells). To be read by walkers there is **1 byte** for each cell: 3 bits for one of 8 directions, and the flags `leads`, `sees_goal` and `is_goal`.
  - One wave from the goal, cell by cell in order of cost, over the whole field. It stops when the **budget of the tick** is spent and goes on in the next one. Each cell is settled once, and its answer is then final.
  - The field has two layers of bytes. Until the new wave gets somewhere, the last finished one answers there.
  - Every agent heading toward a shared goal reads `flow_field.sample(pos)` in `O(1)` and feeds that vector straight into local steering.
- **Chunk-Perimeter HPA\* (Factorio FFF #317 pattern, Slice 4):**
  - Partitions large grids into `32 × 32` chunks with portals where two of them touch, refreshes only chunks whose `chunk_version` changed or whose gaps to one of those did, and uses the graph of portals both for quick reachability queries and hierarchical A\* refinement. A graph is for one `AgentProfile`.

### 4. Three-Tier Dynamic Obstacles

`packages/nav` enforces a clean 3-tier dynamic policy instead of expensive per-tick global rebuilds:

| Tier | Examples | Mechanism | Cost |
| --- | --- | --- | --- |
| **Tier 1: Toggles & Zones** | Doors, gates, fire, mud, team/restricted areas | Flip `area_id` or `flags` bit on polys/cells (`set_area`, `set_flags`), bump `NavVersion`. | `O(1)`, zero rebuild |
| **Tier 2: Moving Actors & Small Props** | NPCs, players, vehicles, kicked crates | Local steering (`ContextSteer16` / Predictive TTC) over `world.SpatialGrid2D`. | `O(k)` per agent |
| **Tier 3: Structural Geometry** | Destroyed walls, built barricades, collapsed bridges | Instant cell mutation + dirty-chunk refresh on `NavGrid`/`LayeredNavGrid`, or tile swap (`replace_tile`) on `NavMesh`. | Localized to dirty chunk/tile |

### 5. Layered Local Steering: `ContextSteer16` + Predictive TTC + Corridor Clamping

Where this section and [As built: slice 3](#as-built-slice-3) differ, the latter holds.

Instead of forcing raw ORCA onto every character (which causes symmetry deadlocks and fights physical inertia), `packages/nav` provides a composable, zero-alloc steering toolkit over `world.SpatialGrid2D`:

1. **`ContextSteer16` (Primary Tactical & Physical Solver):**
   - Two fixed stack arrays (`interest: [f32; 16]`, `danger: [f32; 16]` — 128 bytes total) over 16 unit directions around the XZ plane.
   - **Zero raycasts in Ring 0:** Analytical projections write into the two rings:
     - **Path interest:** Corridor look-ahead corner (or `FlowField` vector) with arrival slowdown near goal.
     - **Inertia / heading interest:** Weighted alignment with `feedback.heading` and `feedback.actual_velocity` so physical/active-ragdoll or wheeled bodies turn smoothly instead of demanding instant 180° snaps.
     - **Hysteresis & symmetry breaking:** Small bonus on the previous tick's winning slot + deterministic ID-seeded right-hand side-pass bias eliminates frame-to-frame flip-flops and head-on sidestep dances.
     - **Wall & edge danger:** Projected from `NavCorridor`'s `LocalBoundary` segments with sharp falloff so narrow corridors don't stall forward movement.
     - **Neighbor TTC / Velocity-Obstacle danger:** Iterates `SpatialGrid2D` neighbors (deterministic distance-then-ID order, capped at `MAX_NEIGHBORS = 12`), projecting predicted Time-to-Collision cones into `danger` weighted by neighbor `AgentRole` (`External` players and `Locked` stationary actors get full yield responsibility `1.0`; equal `Steered` peers share `0.5`).
     - **Game tactic hooks:** Game code can write extra domain interest/danger biases (cover, flanking, spacing, hazards) into the exact same `[f32; 16]` arrays before `solve()` without leaking gameplay into Ring 0.
   - **Subslot gradient interpolation:** Combines masked `interest` and `danger`, selects the peak slot, and interpolates with its two neighbors' gradients for continuous smooth 360° output.
   - **Corridor clamping:** Projects the final desired velocity against `LocalBoundary` wall normals so avoidance never directs an agent into or through a navmesh edge.
2. **Lightweight Predictive TTC Separation (Crowds & Swarms):**
   - For medium/large crowds (dozens to thousands of agents on `FlowField` or `NavCorridor`), `nav.ttc_separate(agent, neighbors, boundary)` computes Karamouzas Power-Law / UE5 MassAvoidance-style anticipatory separation forces directly from `SpatialGrid2D` in `O(k)`, clamped to `LocalBoundary`.
   - Optional **PBD overlap-pushback hint** (`push_out: core.V2`) resolves extreme crush/doorway stacking without exploding velocities — emitted purely as a hint, never silently teleporting a physics body.

### 6. Off-Mesh Traversal Link Protocol (Interruptible State Machine)

Built, with changes: see [As built: slice 5](#as-built-slice-5).

To eliminate orphaned `isOnOffMeshLink` flags, frozen knocked-down AI, and ladder pile-ups:

```text
Approaching ──▶ ReadyForHandoff ──▶ Traversing ──┬──▶ Complete(actual_pos) ──▶ re-attach corridor
                                                 └──▶ Abort(reason, actual_pos) ──▶ release slot + re-project + replan
```

- **Explicit Ring 0 state:** Every link traversal lives in a plain `LinkTraversal` struct (zero hidden coroutines, trivially serializable in `GameState` / checkpoints).
- **Slot reservations:** Links with `slot_capacity > 0` use a fixed-capacity reservation table; if full, `Approaching` agents wait outside `queue_radius` or replan around a congested link.
- **Mandatory abort & watchdog:** While `Traversing`, `nav` suspends normal steering and corridor clamping and increments `elapsed_ticks`. If the agent gets tackled, stunned, knocked down, or `elapsed_ticks >= link.timeout_ticks`, calling `abort_link(reason, actual_pos)` (or automatic watchdog expiry) immediately frees the reservation, re-projects `actual_pos` onto the nearest valid polygon (or emits `.OffNav`), and flags a replan.

### 7. Controller Decoupling & `packages/human` Integration

`packages/nav` never mutates transforms, capsules, or physics motors. Every tick uses one symmetric data handoff:

- **Controller → `nav` (`NavAgentFeedback`):**
  - `id: u64`, `pos: core.V3`, `actual_velocity: core.V3`, `heading: core.V3`, `radius: f32`, `max_speed: f32`, `role: AgentRole` (`Steered`, `Kinematic`, `Locked`, `External`, `Suspended`).
  - Feeding **`actual_velocity`** (e.g., `human.Active`'s pelvis velocity) ensures TTC/VO projections predict where the physical body *will* be, not where `nav` wished it went.
  - Players register as `role = .External` so `nav` never steers them and NPCs yield with full responsibility.
- **`nav` → Controller (`NavIntent`):**
  - `desired_velocity: core.V3`, `desired_facing: core.V3`, `speed_ratio: f32`, `brake_hint: f32`, `push_out: core.V2`, `active_link: Option<LinkHandoff>`, `status: NavStatus` (`Idle`, `Moving`, `Arrived`, `OffMeshHandoff`, `Blocked`, `Stuck`, `OffNav`), and `trace: NavDecisionTrace`.
- **Active-ragdoll-aware stuck detection** (built differently, see [As built: slice 5](#as-built-slice-5)):
  - Measures net progress along the corridor over a sliding tick window (default 45–90 ticks), **pausing** while `role == .Suspended` (stumbling/knocked down) or `Traversing` an off-mesh link.
  - Records `desired_vs_actual_lag` (angle + speed shortfall) in `NavDecisionTrace` so Game Tape distinguishes *"AI steered into a corner"* from *"active ragdoll couldn't turn fast enough."*
- **`packages/human` integration** (built as `packages/human_nav`, see [As built: slice 7](#as-built-slice-7)):
  - Add a clean helper (`human.steering_from_nav(intent, base_steering)`) mapping `NavIntent` into `human.Steering` (direction, effort, pace slowdown on `brake_hint`) and bridging `OffMeshHandoff` (`Step`, `Vault`, `Reach`) to `human`'s existing physical traversal in [traversal.blood](../../packages/human/src/traversal.blood), while keeping `human`'s local edge-guard physics probe as a physical reflex rather than the pathfinder.

### 8. Observability, Game Tape & Debug Overlays

- **`NavDecisionTrace` (`@derive(Copy, std.Json)`):** Compact per-agent tick record: `status`, `reason` (`Clear`, `CorridorWall`, `NeighborYield`, `LinkWait`, `LinkTimeout`, `StuckReplan`, `OffNav`), `dominant_blocker_id`, `stall_ticks`, `desired_vs_actual_angle`, `corridor_remaining`, and optional `ContextSteer16` snapshot (`interest[16]`, `danger[16]`, `chosen_slot`).
- **JSON views:** `NavMesh.view()`, `NavGrid.view()`, `FlowField.view()`, and `NavCorridor.view()` serialize cleanly for `sausage tape` and bridge inspection.
- **3D debug lines (`geo.LineSegment`):** `NavGrid.debug_lines`, `FlowField.debug_lines`, `nav.mesh_debug_lines`, `nav.corridor_debug_lines`, `nav.context_debug_lines` (draws the 16-spoke interest/danger flower ring around an agent), and `nav.links_debug_lines` (color-coded by free/reserved/disabled). Ring 1 callers copy directly into `platform.DebugLine`.

## Public API

Slices 1 (`types`, `scratch`, `grid`, `flow`), 2 (`mesh`, `build2d`, `corridor`, `codec`) and 4 (`layered_grid`, `hpa`) are as built. The rest is an uncompiled draft for Blood 0.0.19. Private fields and full derives are omitted. No type derives `bind.Pack` any more, since [ADR 0101](0101-hot-state-save-and-load.md), and the code below has lost it.

```blood
namespace nav

// types.blood
@derive(Copy, Eq, std.Json, core.HotState)
pub struct AreaMask { pub include: u32 = 0xffff_ffffu32, pub exclude: u32 = 0u32 }

pub fn AreaMask.allows(m: AreaMask, area_id: u8) -> bool
pub fn AreaMask.without(m: AreaMask, area_id: u8) -> AreaMask

pub struct AreaCosts { pub by_area: [f32; 32] = [1.0f32; 32] }      // Json and HotState by hand
pub fn AreaCosts.with(c: AreaCosts, area_id: u8, cost: f32) -> AreaCosts

@derive(Copy, Eq, std.Json, core.HotState)
pub struct AgentProfile {
    pub radius: f32 = 0.35f32
    pub height: f32 = 1.80f32
    pub max_climb: f32 = 0.35f32
    pub max_slope_deg: f32 = 45.0f32
    pub capability_mask: u32 = 0u32
    pub area_mask: AreaMask = AreaMask {}
    pub area_costs: AreaCosts = AreaCosts {}
}
pub fn AgentProfile.check(p: AgentProfile) fails { core.Diagnostic }
pub fn AgentProfile.is_valid(p: AgentProfile) -> bool

pub struct NavVersion { pub n: u32 = 1u32 }
pub fn NavVersion.next(v: NavVersion) -> NavVersion

pub const FLAG_BLOCKED: u32 = 1u32                                 // of cells and polygons; other bits are the caller's
pub enum QueryStatus { Found, Partial, Unreachable, InvalidStart, InvalidGoal, InvalidProfile, OutOfScratch }
pub enum LinkKind { Step, Vault, Climb, Drop, Jump, Door, Custom }

pub struct OffMeshLink {
    pub id: u32 = 0u32
    pub start: core.V3 = core.V3 {}
    pub end: core.V3 = core.V3 {}
    pub kind: LinkKind = .Step
    pub capability_bit: u32 = 0u32
    pub cost: f32 = 1.0f32
    pub bidirectional: bool = true
    pub slot_capacity: u16 = 0u16                     // 0 = unlimited
    pub width: f32 = 0.0f32                           // its slots are lanes side by side; 0 = all in the middle
    pub timeout_ticks: u16 = 180u16
    pub enabled: bool = true
}
pub fn OffMeshLink.admits(l: OffMeshLink, p: AgentProfile) -> bool

// To be added to types.blood by slices 3 and 5
@derive(Copy, Eq, std.Json)
pub enum AgentRole { Steered, Kinematic, Locked, External, Suspended }

@derive(Copy, Eq, std.Json)
pub enum NavStatus { Idle, Moving, Arrived, OffMeshHandoff, Blocked, Stuck, OffNav }

@derive(Copy, Eq, std.Json)
pub enum TraceReason { Clear, CorridorWall, NeighborYield, LinkWait, LinkTimeout, StuckReplan, OffNav, WayShut }

// scratch.blood — caller-owned, zero-alloc across queries
pub struct QueryScratch { pub max_nodes: u32 = 0xffff_ffffu32, .. }
pub fn QueryScratch.with_capacity(nodes: u32, max_corridor: u32) -> QueryScratch
pub fn QueryScratch.reserve(mut s: QueryScratch, nodes: u32, max_corridor: u32)
pub fn QueryScratch.clear(mut s: QueryScratch)                      // packs to almost nothing; keeps the memory
pub fn QueryScratch.begin(mut s: QueryScratch, nodes: u32) -> bool  // false = .OutOfScratch
pub fn QueryScratch.offer(mut s: QueryScratch, node: u32, cost: u64, left: u64, parent: u32, via: u32) -> bool
pub fn QueryScratch.take(mut s: QueryScratch) -> Option<u32>
pub fn QueryScratch.nearest(s: QueryScratch) -> u32                 // and has_seen, is_taken, cost, parent, via of a node
pub fn QueryScratch.trace(mut s: QueryScratch, node: u32) -> u32    // fills corridor()
pub fn QueryScratch.corridor(s: QueryScratch) -> [u32]
pub fn QueryScratch.stats(s: QueryScratch) -> QueryStats
pub fn whole_cost(metres: f64) -> u64                               // for maps that measure in metres

// build2d.blood — outlines to convex polygons
pub struct NavSurface { pub outline: Vec<core.V2>, pub at: core.V3, pub slope: core.V2, pub area_id: u8, pub flags: u32, pub layer: u16 }
pub fn NavSurface.flat(outline: [core.V2], y: f32) -> NavSurface
pub fn NavSurface.ramp(outline: [core.V2], from: core.V3, to: core.V3) -> NavSurface
pub struct NavObstacle { pub outline: Vec<core.V2>, pub layer: u16 }
pub fn NavTile.build(id: u32, surfaces: [NavSurface], obstacles: [NavObstacle]) -> NavTile fails { core.Diagnostic }

// mesh.blood — the convex polygon navmesh
pub struct NavTile { pub id: u32, pub vertices: Vec<core.V3>, pub corners: Vec<u32>, pub polys: Vec<TilePoly> }
pub struct MeshOptions { pub join_step: f32 = 0.5f32 }  // the highest step between two that are joined
pub struct NavPortal { pub from: u32, pub to: u32, pub left: core.V3, pub right: core.V3, pub width: f32, pub clearance: f32, pub step: f32, pub edge: u8 }
pub struct WallSegment { pub a: core.V3, pub b: core.V3 }  // the ground is on the left of a to b, from above
pub fn NavMesh.build_2d(walkable: [[core.V2]], obstacles: [[core.V2]], y: f32) -> NavMesh fails { core.Diagnostic }
pub fn build_from_polygons(surfaces: [NavSurface], obstacles: [NavObstacle], opts: MeshOptions = ..) -> NavMesh fails { core.Diagnostic }
pub fn NavMesh.from_tiles(tiles: [NavTile], opts: MeshOptions = ..) -> NavMesh fails { core.Diagnostic }
pub fn NavMesh.version(m: NavMesh) -> NavVersion
pub fn NavMesh.set_poly_area(mut m: NavMesh, poly: u32, area_id: u8, flags: u32) -> bool
pub fn NavMesh.add_link(mut m: NavMesh, link: OffMeshLink) -> u32 fails { core.Diagnostic }
pub fn NavMesh.set_link_enabled(mut m: NavMesh, link_id: u32, enabled: bool) -> bool
pub fn NavMesh.link(m: NavMesh, link_id: u32) -> Option<PlacedLink>      // and links(m)
pub fn NavMesh.replace_tile(mut m: NavMesh, tile_id: u32, tile: NavTile) fails { core.Diagnostic }
pub fn NavMesh.find_nearest(m: NavMesh, pos: core.V3, extents: core.V3, profile: AgentProfile) -> Option<PolyHit>
pub fn NavMesh.nodes(m: NavMesh) -> u32                                  // what a QueryScratch needs room for
pub fn NavMesh.poly(m: NavMesh, poly: u32) -> Option<NavPoly>            // and poly_count, corners, portals, walls
pub fn NavMesh.view(m: NavMesh) -> MeshView                              // and inspect, inspect_text
pub fn mesh_debug_lines(m: NavMesh, lift: f32, mut out: Vec<geo.LineSegment>)

// codec.blood
pub fn NavMesh.encode(m: NavMesh) -> Vec<u8>
pub fn NavMesh.decode(bytes: [u8]) -> NavMesh fails { core.Diagnostic }

// corridor.blood — a way over the mesh, and following it
pub fn NavMesh.find_corridor(m: NavMesh, start: core.V3, goal: core.V3, profile: AgentProfile, mut scratch: QueryScratch, mut out: NavCorridor) -> QueryStatus
pub struct NavCorridor { .. }
pub enum CorridorState { Following, Empty, Left, OffMesh, Changed }
pub struct CorridorStep { pub state: CorridorState, pub poly: u32, pub pos: core.V3 }
pub fn CorridorStep.needs_way(s: CorridorStep) -> bool
pub fn NavCorridor.with_capacity(max_polys: u32) -> NavCorridor          // and clear, is_empty, remaining, poly, goal
pub fn NavCorridor.advance(mut c: NavCorridor, m: NavMesh, pos: core.V3, profile: AgentProfile) -> CorridorStep
pub fn NavCorridor.move_goal(mut c: NavCorridor, m: NavMesh, goal: core.V3) -> bool
pub fn NavCorridor.next_link(c: NavCorridor, m: NavMesh) -> Option<LinkAhead>  // link_id, back, enter, leave
pub fn NavCorridor.funnel_corners(c: NavCorridor, m: NavMesh, pos: core.V3, mut out: [core.V3]) -> u32
pub fn NavCorridor.local_boundary(c: NavCorridor, m: NavMesh, pos: core.V3, radius: f32, mut out: [WallSegment]) -> u32
pub fn NavCorridor.clamp_velocity(c: NavCorridor, m: NavMesh, pos: core.V3, vel: core.V2, radius: f32, dt: f32) -> core.V2
pub fn NavCorridor.optimize_topology(mut c: NavCorridor, m: NavMesh, pos: core.V3, profile: AgentProfile, mut scratch: QueryScratch) -> bool
pub fn NavCorridor.view(c: NavCorridor) -> CorridorView                  // and inspect, inspect_text
pub fn corridor_debug_lines(c: NavCorridor, m: NavMesh, pos: core.V3, lift: f32, mut out: Vec<geo.LineSegment>)

// grid.blood & flow.blood — 2D/Layered grid, true clearance, tiled byte-sized flow fields, HPA*
pub struct NavGrid { .. }
pub fn NavGrid.new(width: u32, height: u32, cell_size: f32, origin: core.V2) -> NavGrid fails { core.Diagnostic }
pub fn NavGrid.set_cell(mut g: NavGrid, x: u32, y: u32, area_id: u8, flags: u32, elevation: f32) fails { core.Diagnostic }
pub fn NavGrid.set_rect(mut g: NavGrid, x: u32, y: u32, width: u32, height: u32, area_id: u8, flags: u32, elevation: f32) fails { core.Diagnostic }
pub fn NavGrid.set_area(mut g: NavGrid, x: u32, y: u32, area_id: u8) fails { core.Diagnostic }
pub fn NavGrid.set_flags(mut g: NavGrid, x: u32, y: u32, flags: u32) fails { core.Diagnostic }
pub fn NavGrid.set_diagonals(mut g: NavGrid, on: bool)
pub fn NavGrid.version(g: NavGrid) -> NavVersion
pub fn NavGrid.chunk_version(g: NavGrid, x: u32, y: u32) -> Option<NavVersion>
pub fn NavGrid.cell(g: NavGrid, x: u32, y: u32) -> Option<NavCell>  // and cell_at, center_of, clearance, width, height, cell_size, origin
pub fn NavGrid.find_nearest(g: NavGrid, pos: core.V2, reach: f32, profile: AgentProfile) -> Option<core.V2>
pub fn NavGrid.find_path(g: NavGrid, start: core.V2, goal: core.V2, profile: AgentProfile, mut scratch: QueryScratch, mut out: [core.V2]) -> (QueryStatus, u32)

pub struct FlowField { .. }
pub fn FlowField.new(tile_pool_cap: u32, tile_size: u32) -> FlowField fails { core.Diagnostic }
pub fn FlowField.step_budget(mut f: FlowField, g: NavGrid, goal: core.V2, profile: AgentProfile, max_tiles: u32) -> QueryStatus
pub fn FlowField.sample(f: FlowField, pos: core.V2) -> FlowSample
pub fn FlowField.distance(f: FlowField, pos: core.V2) -> Option<f32>
pub fn FlowField.clear(mut f: FlowField)
pub enum FlowStatus { Flowing, Goal, Stale, Pending, NoWay, Outside }
pub struct FlowSample { pub dir: core.V2 = core.V2 {}, pub status: FlowStatus = .Pending, pub sees_goal: bool = false }
// NavGrid and FlowField have view, inspect, inspect_text, map_text and debug_lines

// layered_grid.blood — floors above each other; which floor a position is on is said by its height
pub struct LayeredNavGrid { .. }
pub fn LayeredNavGrid.new(width: u32, height: u32, layers: u32, cell_size: f32, origin: core.V2) -> LayeredNavGrid fails { core.Diagnostic }
pub fn LayeredNavGrid.set_cell(mut g: LayeredNavGrid, x: u32, y: u32, layer: u32, area_id: u8, flags: u32, elevation: f32) fails { core.Diagnostic }
pub fn LayeredNavGrid.set_rect(mut g: LayeredNavGrid, x: u32, y: u32, layer: u32, width: u32, height: u32, area_id: u8, flags: u32, elevation: f32) fails { core.Diagnostic }
pub fn LayeredNavGrid.set_area(..), set_flags(..)                   // of ground that there is
pub fn LayeredNavGrid.remove_rect(mut g: LayeredNavGrid, x: u32, y: u32, layer: u32, width: u32, height: u32) fails { core.Diagnostic }
pub fn LayeredNavGrid.cell_at(g: LayeredNavGrid, pos: core.V3, climb: f32) -> Option<(u32, u32, u32)>
pub fn LayeredNavGrid.find_nearest(g: LayeredNavGrid, pos: core.V3, reach: f32, profile: AgentProfile) -> Option<core.V3>
pub fn LayeredNavGrid.find_path(g: LayeredNavGrid, start: core.V3, goal: core.V3, profile: AgentProfile, mut scratch: QueryScratch, mut out: [core.V3]) -> (QueryStatus, u32)
// and version, chunk_version, set_diagonals, cell, center_of, width, height, layers, cell_size, origin

// hpa.blood — long ways over either grid
pub trait CellMap { .. }                                            // NavGrid and LayeredNavGrid; nothing in it is for others
pub struct HpaGraph { .. }
pub fn HpaGraph.new(profile: AgentProfile) -> HpaGraph fails { core.Diagnostic }
pub fn HpaGraph.refresh<G: CellMap>(mut h: HpaGraph, g: G, max_chunks: u32) -> QueryStatus     // .Found = up to date
pub fn HpaGraph.is_up_to_date<G: CellMap>(h: HpaGraph, g: G) -> bool                           // and refreshed, waiting, profile, clear
pub fn HpaGraph.find_path<G: CellMap>(h: HpaGraph, g: G, start: core.V3, goal: core.V3, mut s: HpaScratch, mut out: [core.V3]) -> (QueryStatus, u32)
pub fn HpaGraph.can_reach<G: CellMap>(h: HpaGraph, g: G, start: core.V3, goal: core.V3, mut s: HpaScratch) -> QueryStatus
pub struct HpaScratch { pub max_nodes: u32 = 0xffff_ffffu32, .. }
pub fn HpaScratch.new(h: HpaGraph, max_corridor: u32) -> HpaScratch // and reserve, clear, corridor, stats
// LayeredNavGrid and HpaGraph have view, inspect, inspect_text, map_text and debug_lines

// steer.blood — ContextSteer16 + Predictive TTC separation + PBD hint. All of these structs are plain values with
// @derive(Copy, Eq, std.Json, core.HotState), but ContextSteer16, which has arrays and is made anew in each tick.
pub struct NavClaim { pub ahead: core.V3 = core.V3 {}, pub errand: u64 = 0u64, pub steps: u8 = 0u8 }
pub struct NavAgentFeedback {
    pub id: u64 = 0u64
    pub pos: core.V3 = core.V3 {}
    pub actual_velocity: core.V3 = core.V3 {}
    pub heading: core.V3 = core.V3 {}
    pub claim: NavClaim = NavClaim {} // From the last NavIntent.
    pub radius: f32 = 0.35f32
    pub height: f32 = 1.8f32
    pub max_speed: f32 = 5.0f32
    pub role: AgentRole = .Steered
}
pub struct NavDecisionTrace {
    pub status: NavStatus = .Idle
    pub reason: TraceReason = .Clear
    pub blocker: Option<u64> = .None
    pub stall_ticks: u32 = 0u32
    pub lag_angle: f32 = 0.0f32
    pub lag_speed: f32 = 0.0f32
    pub remaining: f32 = -1.0f32
    pub slot: u8 = 255u8
}
pub struct LinkHandoff { pub ahead: LinkAhead = LinkAhead {}, pub kind: LinkKind = .Step }
pub struct NavIntent {
    pub desired_velocity: core.V3 = core.V3 {}
    pub desired_facing: core.V3 = core.V3 {}
    pub claim: NavClaim = NavClaim {}
    pub speed_ratio: f32 = 0.0f32
    pub brake_hint: f32 = 0.0f32
    pub push_out: core.V2 = core.V2 {}
    pub active_link: Option<LinkHandoff> = .None
    pub link_slot: Option<u16> = .None                // the lane that it holds
    pub status: NavStatus = .Idle
    pub trace: NavDecisionTrace = NavDecisionTrace {}
}
pub enum SteerSolver { Context, Separate }
pub struct SteerOptions { solver, horizon_s: 2, turn_rate: 6, accel: 25, arrive_s: 0.25, arrive_radius: 0.1, margin: 0.08, patience_s: 1 } // and is_valid, check
pub struct SteerTarget { pub dir: core.V2, pub left: f32 = std.f32.INFINITY, pub ahead: core.V2 } // and SteerTarget.to(from, goal), .along(dir)
pub struct SteerMemory { velocity, slot, there, moving, stall_ticks, best, idle_ticks } // One for each body, in the game's state.

// All of it at once: the ring or the separation, claims, queues, turn rate and walls.
pub fn NavCorridor.steer(c: NavCorridor, m: NavMesh, self_fb: NavAgentFeedback, neighbors: [NavAgentFeedback], opts: SteerOptions, dt: f32, mut memory: SteerMemory, mut ring: ContextSteer16) -> NavIntent
pub fn NavGrid.steer(g: NavGrid, target: SteerTarget, self_fb: NavAgentFeedback, neighbors: [NavAgentFeedback], profile: AgentProfile, opts: SteerOptions, dt: f32, mut memory: SteerMemory, mut ring: ContextSteer16) -> NavIntent // LayeredNavGrid too.
pub fn steer(self_fb: NavAgentFeedback, target: SteerTarget, neighbors: [NavAgentFeedback], walls: [WallSegment], opts: SteerOptions, dt: f32, mut memory: SteerMemory, mut ring: ContextSteer16) -> NavIntent
pub fn FlowField.target(f: FlowField, pos: core.V2) -> SteerTarget
pub fn neighbors_of(grid: world.SpatialGrid2D, all: [NavAgentFeedback], me: u64, reach: f32, mut near: Vec<world.Near>, mut out: [NavAgentFeedback]) -> u32
pub fn NavGrid.local_boundary(g: NavGrid, pos: core.V3, profile: AgentProfile, radius: f32, mut out: [WallSegment]) -> u32 // LayeredNavGrid too.
pub fn NavGrid.clamp_velocity(g: NavGrid, pos: core.V3, vel: core.V2, profile: AgentProfile, dt: f32) -> core.V2 // LayeredNavGrid too.

pub struct ContextSteer16 {
    pub interest: [f32; 16] = [0.0f32; 16]
    pub danger: [f32; 16] = [0.0f32; 16]
    pub bias: [f32; 16] = [0.0f32; 16] // The game's own.
    pub prev_slot: u8 = 255u8
}
pub fn ContextSteer16.clear(mut cs: ContextSteer16)
pub fn ContextSteer16.add_goal(mut cs: ContextSteer16, dir: core.V2, weight: f32)
pub fn ContextSteer16.add_inertia(mut cs: ContextSteer16, heading: core.V2, weight: f32)
pub fn ContextSteer16.add_walls(mut cs: ContextSteer16, pos: core.V2, radius: f32, walls: [WallSegment])
pub fn ContextSteer16.add_neighbors_ttc(mut cs: ContextSteer16, self_fb: NavAgentFeedback, neighbors: [NavAgentFeedback], horizon_s: f32)
pub fn ContextSteer16.solve(mut cs: ContextSteer16, self_id: u64) -> (core.V2, u8)

pub fn ttc_separate(self_fb: NavAgentFeedback, neighbors: [NavAgentFeedback], walls: [WallSegment], horizon_s: f32) -> (core.V2, core.V2)

// debug.blood — NavStatus.word, TraceReason.word, NavDecisionTrace.is_news and inspect_text, NavIntent.inspect and inspect_text,
// ContextSteer16.view, inspect and inspect_text
pub fn context_debug_lines(cs: ContextSteer16, pos: core.V3, size: f32, mut out: Vec<geo.LineSegment>)
pub fn intent_debug_lines(i: NavIntent, pos: core.V3, lift: f32, mut out: Vec<geo.LineSegment>)

// links.blood — who has a slot of a link, and who waits for one. `NavAgent.follow` calls it; a game only looks
pub enum LinkPhase { None, Approaching, ReadyForHandoff, Traversing }
pub struct LinkSeat { link_id, agent_id, since, seen, held, on, held_since, behind }
pub fn LinkPool.with_capacity(bodies: u32) -> LinkPool
pub fn LinkPool.tick(mut lp: LinkPool, m: NavMesh)                              // NavCrowd.tick does this
pub fn LinkPool.reserve(mut lp: LinkPool, link_id: u32, agent_id: u64) -> bool  // in every tick, until it is on the link
pub fn LinkPool.begin(mut lp: LinkPool, link_id: u32, agent_id: u64) -> bool
pub fn LinkPool.release(mut lp: LinkPool, link_id: u32, agent_id: u64) -> bool
pub fn LinkPool.forget(mut lp: LinkPool, agent_id: u64)
// also: now, seats, holds, count, view, inspect, inspect_text

// intent.blood — one body from where it is to its goal
pub struct CrowdOptions { queue_radius: f32 = 1.5, enter_radius: f32 = 0.25, stuck_s: f32 = 3.0, turn_s: f32 = 0.8 }
pub fn NavCrowd.with_capacity(bodies: u32) -> NavCrowd
pub fn NavCrowd.new(bodies: u32, opts: CrowdOptions) -> NavCrowd fails { core.Diagnostic }   // nav.bad_crowd
pub fn NavCrowd.tick(mut c: NavCrowd, m: NavMesh, dt: f32)
pub fn NavCrowd.forget(mut c: NavCrowd, id: u64)
pub struct LinkTraversal { phase, ahead, kind, held, elapsed_ticks, misses, avoid, avoid_until }
pub fn NavAgent.with_capacity(max_polys: u32) -> NavAgent
pub fn NavAgent.follow(mut a: NavAgent, m: NavMesh, goal: Option<core.V3>, self_fb: NavAgentFeedback, neighbors: [NavAgentFeedback], profile: AgentProfile, opts: SteerOptions, dt: f32, mut crowd: NavCrowd, mut scratch: QueryScratch, mut ring: ContextSteer16) -> NavIntent
pub fn NavAgent.begin_link(mut a: NavAgent, mut crowd: NavCrowd) -> bool
pub fn NavAgent.end_link(mut a: NavAgent, mut crowd: NavCrowd) -> bool
pub fn NavAgent.abort_link(mut a: NavAgent, m: NavMesh, pos: core.V3, profile: AgentProfile, mut crowd: NavCrowd) -> Option<PolyHit>
pub fn NavMesh.nearest_footing(m: NavMesh, pos: core.V3, profile: AgentProfile) -> Option<PolyHit>
pub fn links_debug_lines(m: NavMesh, c: NavCrowd, lift: f32, mut out: Vec<geo.LineSegment>)
// also: view, inspect and inspect_text of NavCrowd and NavAgent
```

## Rollout

Every slice ships with Ring 0 deterministic unit tests, seed sweeps, and `@budget(max_heap_allocs: 0)` verification on its hot loops.

| Slice | Files | Needs | Proof |
| --- | --- | --- | --- |
| **1. Core Contracts, `QueryScratch` & `NavGrid` + `FlowField`** (built) | `packages/nav/package.blood`, `types.blood`, `scratch.blood`, `grid.blood`, `flow.blood`, `workspace.blood` | — | Deterministic A\* & `true_clearance` across multi-radius agents; instant cell edit invalidation; 1,000-unit `FlowField` benchmark + `@budget(max_heap_allocs: 0)` on `find_path`, `step_budget`, and `sample`. |
| **2. `NavMesh`, 2D/2.5D `geo` Builder, Corridor & Hardened SSFA** (built) | `mesh.blood`, `build2d.blood`, `corridor.blood`, `codec.blood` | 1 | Rooms, corridors, holes, and stacked multi-floor bridges: Hertel-Mehlhorn convex merge, exact pre-wound portals, 3D-projected SSFA against collinear/degenerate/bridge cases, `NavMesh.encode`/`decode` round-trip, zero-alloc `find_corridor` & `funnel_corners`. |
| **3. Local Steering (`ContextSteer16`, TTC Separation & Clamping)** (built) | `steer.blood`, `debug.blood` | 1, 2 | Head-on 1v1 and narrow-doorway stress tests (zero symmetry deadlock); `External` player yielding (`α = 1.0`); corridor clamping never emits off-mesh velocity; 200-agent `SpatialGrid2D` + TTC crowd test with identical output across shuffled input orders; `@budget(max_heap_allocs: 0)`. |
| **4. `LayeredNavGrid` & Chunk-Perimeter HPA\*** (built) | `layered_grid.blood`, `hpa.blood` | 1 | Multi-floor stacked tile map + 256×256 dynamic destructible grid with Factorio-style dirty-chunk perimeter refresh; macro reachability matches ground-truth flood fill across 50 seeded wall edits. |
| **5. Off-Mesh Traversal Link Protocol & Stuck Watchdog** (built) | `links.blood`, `intent.blood` | 2, 3 | Capacity reservation & queuing on single-slot ladder/vault; mid-traversal `abort` (simulating tackle/knockdown) cleanly frees slot, re-projects to nearest poly, and replans; timeout watchdog prevents soft-lock. |
| **6. Acceptance Lab (`examples/sandbox_nav`)** (built) | `examples/sandbox_nav`, `compat/checks.toml` | 3, 5 | Visual 3D lab with rooms, doorways, toggleable door area flag, multi-floor ramp/bridge, 100-unit flow-field swarm, player-controlled `External` actor, and live `ContextSteer16` flower + corridor + flow-arrow debug overlays captured via headless filmstrip. |
| **7. `packages/human` Integration** (built) | `packages/human_nav`, `packages/human/src/navigation.blood`, `packages/human/src/steering.blood`, `examples/sandbox_human` | 5, 6 | Physical active-ragdoll `human.Active` navigates rooms, detours cleanly around moving obstacles, yields to an `External` player, executes `Step`/`Vault`/`Reach` via off-mesh link handoff, and recovers cleanly if knocked down mid-vault — verified with filmstrip + `NavDecisionTrace` Game Tape check. |

```text
1 ──┬── 2 ──┬── 3 ──┬── 5 ── 6 ── 7
    └── 4   │       │
```

**In parallel:** Slices 2 and 4 run side by side once Slice 1 lands; Slice 4 does not block Slices 5–7.

## As built: slice 1

What a draft without code could not know, or said in two ways:

- **`AreaCosts` is a struct, not a bare array.** Blood 0.0.19 derives neither `std.Json` nor `bind.Pack` for arrays, and `core.HotState` refuses them. It has ~~all three~~ `std.Json` and `core.HotState` by hand (no `bind.Pack` since [ADR 0101](0101-hot-state-save-and-load.md)): in text it is the list of areas whose cost is not 1.
- **Everything can be in a game's state,** for a simulation with no other place to keep memory. `clear` a scratch or a field at the end of the tick, and a checkpoint has nothing of it.
- **`max_nodes` and the capacity are two numbers.** Without a hash map a scratch needs a slot for each node of the graph, however few a query may look at.
- **Costs are whole numbers.** A* then costs exactly what Dijkstra says, on every machine. On a grid a straight step costs 70 and a diagonal one 99, times the mean multiplier of both cells, in 256ths. That is the same both ways, which a field needs.
- **A body is a square of whole cells, and stands for the square's middle.** So a body two cells wide goes along the middle of a gap of two. A clearance around a middle cell would ask for three. The middle cell says what the place costs.
- **A mask can shut out what clearance knows nothing of.** When the grid has areas closed to the body, or uneven ground, all cells of the body are looked at. So a wide body does not brush a closed area or a ledge.
- **Clearance ends at 32 cells, which is a chunk.** An edit then changes at most 32 by 32 cells of it. A wider body fits nowhere: the grid is too fine for it.
- **There is no `rebuild_dirty`.** An edit that takes effect at once and a call that makes it take effect cannot both be. `chunk_version` tells any number of readers what changed; the refresh of slice 4 is a function in `hpa.blood`.
- **`set_cell` can fail,** as the grid's edge and area 32 are mistakes at an authoring boundary. A change to what is there already changes no version.
- **`.Partial` and `.Unreachable`:** an unreachable goal is `.Partial`, with a way to the nearest cell. It is `.Unreachable` when the search saw all there is and nothing is nearer than the start. A goal inside a wall is `.InvalidGoal`, found out without a search; `find_nearest` gives one that is not. `.InvalidProfile` is new.
- **A position counts as the nearest place where the body fits, if that is less than a cell away,** so who is pushed a little into a wall still has a way out of it. This holds for `find_path` and for `sample`.
- **The field has no portals, no LRU and no tile-by-tile integration.** A field has one goal, so nothing in its pool is worth more than the rest, and `sample` does not write. Tiles integrated one by one are done again whenever a neighbour turns out cheaper. One wave in order of cost does each cell once and is exact. When the pool is full the field ends there, and `step_budget` says `.OutOfScratch`.
- **A cell takes 51 bytes, not 2.** Two are the layers that walkers read. The rest is the wave, which must last from tick to tick, so fields cannot share it; 24 of these are the heap's and hardly ever touched.
- **A wave that has begun is finished,** also when the goal or the grid changes meanwhile, and the next one begins after it. With a change in every tick the field is up to two waves old, but never empty.
- **`sees_goal` is set where the whole rectangle to the goal is free,** of one area, and nothing else is cheaper. That is less often than it could be, and right for every position in the cell.
- **A grid does not look at `height` and `max_slope_deg`.** It has no ceilings, and between two cells a slope and a step look the same; `max_climb` is what counts.
- **`AgentRole`, `NavStatus` and `TraceReason` come with slices 3 and 5,** which are the first to use them. `OffMeshLink` is in `types.blood`, as links are not only the mesh's.

Release build, cells of 1 m, a body one cell wide, medians of three passes of 15 samples, on a Ryzen 9 7950X with a load of 8 to 10 on its 32 threads:

| Search | 64 × 64 | 256 × 256 |
|---|---|---|
| A\*, nothing in the way, corner to corner | 6.3 µs | 27 µs |
| A\*, a maze of long rows, all of it walked | 0.16 ms | 2.8 ms |
| A\*, a wall across the middle, so the whole near half is searched | 0.13 ms | 3.4 ms |

| 256 × 256 | |
|---|---|
| One cell shut or opened in the open, with clearance | 1.5 µs |
| A whole field, open ground | 5.3 ms |
| A whole field, the maze | 1.9 ms |
| One tick of it with a budget of 16 tiles | 0.30 ms |
| 1,000 units sampling it | 15 µs |

So a search for a goal that cannot be reached costs most: on large grids set `max_nodes`. `blood bench packages/nav` measures all of it again.

**For the slices built on this:** slice 2 owns `mesh.blood`, `build2d.blood`, `corridor.blood` and `codec.blood`; slice 4 owns `layered_grid.blood` and `hpa.blood`. Neither needs to change a file of slice 1.

- A search is `begin`, `offer`, `take` and `trace`. The guess for a node may differ from offer to offer, as with portal midpoints, and a node comes back when a cheaper way to it turns up.
- A mesh turns metres times a multiplier into a cost with `whole_cost`. HPA\* over a `NavGrid` uses the grid's own unit, `COST_PER_CELL`, so that its costs can be compared with A\*'s.
- Within the package, `grid.blood` has `body_for` (a profile made ready for any map of cells), `steps_among` (corners), `steps_from`, `step_cost` and `free_cost`.
- `chunk_version` is of the chunk that a cell is in. A body wider than one cell, whose place is in the chunk before in x, y or both, may cover that cell too: refresh those as well.

## As built: slice 2

The builder:

- **It has its own triangulation, not `geo.triangulate` with bridge cuts.** `geo` refuses outlines that touch or overlap, which is the usual case for things that stand against a wall. Here all corners are moved to a grid of 1/1024 m, where the question which side of a line a point is on has an exact answer. Edges are cut where they cross, a constrained Delaunay triangulation is made, and what is inside of which outline is counted over its edges. So any outlines that do not cross themselves are taken.
- **A mesh covers what the outlines say to within about a millimetre,** and goes no further than 16,384 m from 0. Beyond that an `f32` does not have the grid.
- **Hertel-Mehlhorn with a limit of 8 corners.** The bound of four times the least number of polygons is for no limit, and does not hold with one.
- **Ground is a list of `NavSurface`** (an outline, a plane, an area, flags and a layer), and obstacles are of their own. Within a layer the later surface wins, and an obstacle wins over all. Floors above one another are layers.
- **An outline that crosses itself is refused,** as is one without area. One that is given twice, turns the other way, repeats corners or touches itself is not.

The mesh:

- **A portal may be a part of an edge,** as where a tile ends in the middle of another one's edge. In one layer of one tile, only edges with the same two corners are joined: what is thin between two others there is a wall. Edges of other tiles and layers are joined when they are within 2 mm of one another.
- **Heights are not welded.** A portal has a `step`, and each side has its own height. `join_step` (0.5 m) is the highest that is joined at all, and `max_climb` decides for each body.
- **`min_clearance` is `clearance`,** and is an upper bound: no wider body gets through. Whether a narrower one does is looked at in the query.
- **Polygons are found by a tree of boxes,** not a spatial grid. It needs no cell size, and `nav` no dependency on `world`.
- **`replace_tile` copies the mesh, changes the copy and puts it in place,** so a tile that is refused changes nothing. It takes time for the whole mesh and is not for every tick. A door is `set_poly_area`, which costs a few nanoseconds.
- **The first version of a mesh is a checksum of it,** so that a corridor of one mesh is not taken for one of another. It is not in the file.
- **Links whose ground is gone stay, asleep,** and work again when there is ground.
- **The file has the tiles, `join_step` and the links.** Portals and walls are worked out again, so a file cannot be wrong about them. That makes `decode` about as slow as building.

Ways:

- **A body is a circle, and each piece of a way is checked against the walls near it.** Neither the width of a portal nor its clearance is enough: a wall may end just behind a portal. The mesh is not made smaller for any body, so one mesh serves all widths. A body counts as at least 1 cm to each side.
- **A\* goes over portals, not polygons.** The cost of a polygon depends on where it was entered. So a scratch needs room for `m.nodes()`. Where a portal is crossed is the best place for the straight line, not its middle.
- **Not always the shortest way.** On 480 random rooms with up to 40 things in them, 1,283 ways for radii of 0, 0.3 and 0.7 m were held against a visibility graph. On average they were 0.18% longer than the shortest, 13 of them more than 2%, and the worst 17.5%. No goal that can be reached was missed; where a gap is within 4% of the body's width, either answer counted as right.
- **`funnel_corners` gives turns around a post in pieces of 30 degrees or less,** outside of the circle around it. It returns 0 after any change of the mesh until `advance` has looked at the way.
- **`advance` returns a `CorridorStep`,** and empties the corridor in every state but `Following`. `move_goal`, `next_link`, `remaining`, `poly` and `goal` are new. A way that holds is kept when a better one opens; `optimize_topology` finds one only nearby. After a change, what is behind the body is forgotten.
- **`clamp_velocity` takes `dt`,** as what is safe depends on how far the body goes.
- **A way longer than the corridor's capacity is `.Partial`** and leads to where it was cut.
- **There are no ceilings.** `height` only says which floor somebody is on.

Release build, medians of three passes of 15 samples, on a Ryzen 9 7950X with a load of 12 to 16 on its 32 threads. The ground is a square full of boxes and round things, one on each 32 m²; the body has a radius of 0.3 m:

| | 32 m, 97 polygons | 256 m, 5,710 polygons |
|---|---|---|
| Building it | 1.1 ms | 81 ms |
| `decode` | | 57 ms |
| `find_corridor`, three quarters of the way across | 18 µs | 0.96 ms |
| The same with one polygon shut somewhere | 27 µs | |
| `find_corridor`, 20 m along x and z | | 47 µs |
| `find_corridor`, goal on an island, so all is searched | | 21 ms |
| `find_nearest` | | 0.26 µs |

| One body in one tick, 256 m | |
|---|---|
| `advance` and the next four turns | 3.6 µs |
| The same with one polygon shut somewhere | 4.0 µs |
| The first of these, with `local_boundary` and `clamp_velocity` | 3.8 µs |
| `replace_tile`, one of 256 tiles with a thing in each | 0.35 ms |

**For slice 3:** `local_boundary` gives the nearest walls first, 16 at most, with the ground on the left of a to b. `clamp_velocity` is the last word before the body moves: it keeps the radius for `dt`. Both need a corridor that holds, so call `advance` first.

**For slice 5:** `funnel_corners` ends at the `enter` of the next link, and `next_link` says which link, which way, and where it is left. Afterwards call `advance` with a position near `leave`. A link that is disabled makes `advance` say `Changed` for whoever has it ahead. `slot_capacity` and `timeout_ticks` are stored and not read.

## As built: slice 3

### What is different

- **The ring alone does not get two crowds through a door.** With equal shares of `0.5`, two bodies in a doorway stood for ever, or danced. So each body tells the others, in `NavIntent.claim`, what ground it needs next; the controller gives it back in `NavAgentFeedback.claim`. Who stands in it and goes later makes room, and asks for more room on behalf of the first: the request goes through a crowd, over at most 16 steps. Who goes first is decided by a goal before none, then by the lowest `id`. So a low `id` is a right of way, and a game chooses who has it.
- **Two steered bodies do not touch by construction.** Each uses at most half of the room between them in a tick. The ring chooses the direction, and these limits have the last word, before the walls. `Locked`, `Kinematic`, `External` and `Suspended` ones get the whole of the work from the others.
- **`NavAgentFeedback` also has `claim` and `height`.** Bodies whose heights do not overlap are no neighbours: a bridge is not a crowd.
- **32 neighbours, not 12,** the nearest ones: requests go from body to body, and in a dense crowd more than 12 are within two seconds. It was not measured against 12.
- **What a body keeps is `SteerMemory`,** apart from the ring: arrays cannot be in a `HotState`, and one ring serves all bodies.
- **`steer` does all of it at once,** for a corridor, a `NavGrid`, a `LayeredNavGrid`, or any walls. The parts of the ring are public as planned. A game writes its own wishes into `ContextSteer16.bias`, as `steer` clears the other two.
- **Grids have `local_boundary` and `clamp_velocity` too,** as a `FlowField` has no corridor that could give them.
- **Who has got no nearer to its goal for half a second, with somebody ahead who goes first, stands.** Else a crowd at a shut door mills about: each found a way around the next, for ever.
- **Hysteresis holds only where there is danger.** In the open, the direction is that of the goal exactly.
- **`heading` is not used.** Inertia goes by `actual_velocity`.
- `nav` does not depend on `observe`. `NavDecisionTrace.is_news`, and `word()` of its status and reason, are what a game needs for `observe.decide`.

### Measured

The scenes run at 60 ticks a second with bodies 0.7 m wide and 5 m/s fast. "Straight" is without looking at one another: they go through each other, with an overlap of 0.70 m. The door is 0.8 m wide. Times are until all have arrived, median and worst.

| 999 seeds, or 600 where marked | Straight | `Context` | Overlap | Not there after 60 s |
|---|---|---|---|---|
| Two head-on, 12 m | 2.8 s | 2.9 / 3.0 s | 0 | 0 |
| One around somebody who stands (600) | 2.8 s | 3.0 / 3.0 s | 0 | 0 |
| 16 in two streams that cross (600) | 3.2 s | 5.4 / 7.7 s | 0 | 0 |
| 12 in a circle change places (600) | 3.6 s | 4.4 / 5.9 s | 0 | 0 |
| 24 in a circle change places | 3.6 s | 5.4 / 7.3 s | 0 | 0 |
| A door for one, one from each side | 6.5 s | 3.3 / 3.7 s | 0 | 0 |
| The same, three from each side | 6.5 s | 6.5 / 8.9 s | 0 | 0 |
| The same, ten from each side | 6.5 s | 18.2 s | 0 | **2** |

The straight walkers slow down at each corner, so at doors their times say little.

- **`Separate`** (200 seeds, 300 for the last door): the open scenes are all done, the circle of 24 in 10.0 / 13.3 s. Ten from each side at a door: 3 of 300 are not through, and up to 0.03 m of overlap in some.
- **Bodies that follow with a delay of 0.15 s** (200 seeds): open scenes 6.4 / 8.6 s with up to 0.09 m of overlap. At the door, 3 of 200 crowds of six and 6 of 200 of twenty are not through after 60 s, with up to 0.13 m of overlap. They sway in front of it.
- **Somebody else's body** at 2 m/s through a crowd with 0.4 m between two: it is never slowed, the crowd opens and closes again. In 26 of 100 runs somebody could not be gone in time, and it walked through them by up to 0.16 m.
- **200 to one place** with a `FlowField` and `neighbors_of`: all there after 14.6 s, without overlap.
- **Changes of direction:** walking freely, none on a straight way, and at most two for each corner. In a queue of ten in front of a door that is taken, all stand after 15 s in 19 of 20 runs; in the others one body behind the rest walks up and down. In the crossing, and with three from each side at a door, the busiest body turned back 7 times in a second.

`blood bench`, -O3, on a desktop that did other work too (load 10 to 35 of 32 threads). Medians of three runs, from the least to the most:

| One body, with `advance` and the walls of its corridor | `Context` | `Separate` |
|---|---|---|
| Nobody near | 3.8 to 6.1 µs | 2.7 µs |
| 8 near | 4.4 to 6.6 µs | 3.0 to 3.5 µs |
| 32 near | 6.4 to 7.0 µs | 4.2 to 4.5 µs |

| A crowd for one tick, with grid, field and walls | `Context` | `Separate` |
|---|---|---|
| 200 | 0.63 to 0.78 ms | 0.43 to 0.58 ms |
| 1,000 | 2.5 to 3.1 ms | 1.8 to 2.7 ms |

### What to know

- **For whoever steers a crowd to one goal:** nobody can stand where another stands. Give `SteerOptions.arrive_radius` the size of the crowd, about `0.6 * sqrt(n)` metres.
- **For slice 5** (done): `NavStatus`, `TraceReason`, `NavDecisionTrace`, `LinkHandoff` and `NavIntent` are in `steer.blood`, and final. Nothing sets `OffMeshHandoff`, `Stuck`, `active_link`, `LinkWait`, `LinkTimeout` or `StuckReplan` yet. `Blocked` comes after `patience_s` of wanting to go on and standing, with `stall_ticks` and `blocker`; who waits in a queue is `Blocked` too, so a watchdog that acts on it has to look at `blocker`. It is needed: two in 999 dense doorways do not resolve by themselves.
- **For slice 6:** draw `context_debug_lines` right after `steer`, as the next body uses the same ring. The scenes above are in `steer_tests.blood`.
- **For slice 7:** give `NavIntent.claim` back in the next feedback, or people do not make room for each other. `actual_velocity` is the pelvis; a body that follows late works best with `turn_rate` and `accel` that it can really do. A player is `External`, somebody who fell `Suspended`. `push_out` is only a hint.

## As built: slice 4

**`LayeredNavGrid`**

- **A layer is a place in a column, not a storey.** Heights alone say what is joined, so a ramp may begin in one layer and end in another. Heights go up with the layers of a column; what would not is refused with `nav.bad_stack`.
- **The next cell above is the ceiling,** and `height` of the profile counts here. Ground has no thickness. A low beam is a blocked cell at its underside. For a step there must be room under the lower ceiling and above the higher ground.
- **Of several floors that a step could lead to, the nearest in height counts,** and only if it is so both ways. This matters for bodies that are lower than twice their climb. For the others there is never more than one.
- **A position between floors is over the lower one.** One within `max_climb` of a floor, above or below, is on that floor. Below all ground is `.InvalidStart` or `.InvalidGoal`.
- **What is left to the goal counts the height too:** nobody gets up faster than one climb with each step. So to be right under the goal is not to be near it, and a search does not fill the wrong floor first.
- **Memory is taken by squares of 32 × 32 cells of one layer,** 9 bytes a cell, when the first cell in one gets ground. It is not given back. Changes elsewhere take none.
- **There is no stored clearance.** All cells under a body are looked at, as on uneven ground of a `NavGrid`. A step of a wide body costs more here.
- **With one layer it answers as a `NavGrid`,** position for position. A test holds that.

**HPA\***

- **One graph is for one profile,** as a `FlowField` is. One graph with a least clearance for each portal cannot be right for other masks, climbs and heights: they change which cells are joined within a chunk, not only which gaps are wide enough.
- **Portals and costs instead of components alone.** A gap is a row of steps over a border whose neighbours can also be walked between on both sides. It has a portal for every 8 cells. A chunk keeps the costs between all its portals, and which of them are joined. With components alone, all ways through a chunk would look equally long.
- **Diagonal steps over a border are not in the graph.** Such a step needs both straight ways around the corner, so nothing is cut off.
- **What is refreshed:** a chunk whose cells changed, for a body wider than one cell also those before it in x, in y and in both, and a neighbour if the gaps between the two came out different. A change inside a chunk is one chunk. `refreshed()` counts them.
- **`refresh(g, max_chunks)` spreads the work over ticks,** in turn, so changes in one place do not keep the others waiting.
- **The last word has the map, not the graph.** The start, the goal and each piece of the way are worked out on the cells as they are now. On an old graph a way ends before what has been shut since. A way that has opened since may be missed, so there the answer is `.Partial` and never `.Unreachable`.
- **Near ones are searched over the cells first,** when start and goal are less than 32 cells apart in x and in y, in those around them up to 16 cells out. This needs no graph.
- **A short `out` ends the work early:** a walker who needs only the next few turns does not pay for the rest.
- **Positions are `core.V3` for both grids.** On a `NavGrid` the height of start and goal is not looked at.
- **When the goal cannot be reached** the way ends at the nearest place in the chunk of the portal nearest to it. A search over all cells may find a nearer one.
- **`HpaScratch` is its own type:** it holds one scratch for portals and one for the cells of a few chunks. When a graph has grown beyond it, a query says `.OutOfScratch`, and `reserve` makes room. `refresh` asks for memory only when a chunk has more portals than it ever had.

How much more a way costs than the cheapest, over random maps with walls, rooms, areas, heights, masks and bodies of 1 to 3 cells:

| | Ways | Median | 99 of 100 | Worst |
|---|---|---|---|---|
| 600 flat maps of 20 to 100 cells across | 1,734 | 0 % | 6.2 % | 13.5 % |
| 250 maps of 2 or 3 floors, 20 to 70 cells across | 903 | 0 % | 8.1 % | 22.6 % |
| 60 maps of 256 × 256, start and goal at least 64 cells apart | 1,419 | 1.2 % | 3.7 % | 6.6 % |

The tests hold 35 % for each way and 3 % for the median.

Release build, medians of 9 or 15 samples, a body one cell wide, on a Ryzen 9 7950X with a load of 5 to 9 on its 32 threads. *Walls* is a quarter of all cells, thrown at random; *maze* is a wall in every fourth row.

| Corner to corner | 256 × 256 | 1024 × 1024 |
|---|---|---|
| Open: A\* over cells / HPA\* | 27 µs / 30 µs | 0.12 ms / 0.18 ms |
| Walls: A\* over cells / HPA\* | 2.1 ms / 0.33 ms | 39 ms / 3.5 ms |
| Maze: A\* over cells / HPA\* | 2.6 ms / 1.5 ms | 41 ms / 23 ms |
| Maze, only the first 16 turns | | 0.64 ms |
| Walls, no way there: A\* over cells / HPA\* / `can_reach` (with a way) | | 103 ms / 3.5 ms / 0.07 to 0.11 ms |

| The graph | 256 × 256 | 1024 × 1024 |
|---|---|---|
| Built, open / maze / walls | 0.76 / 3.1 / 69 ms | 13 / 51 / 1,240 ms |
| One cell changed, with its refresh, open / walls | 0.39 / 1.2 ms | 0.51 / 1.9 ms |
| Memory of the graph, open / walls | 0.44 / 0.48 MB | 5.9 / 6.8 MB |
| Memory of a scratch: `HpaScratch`, open / walls | 0.29 / 0.36 MB | 1.5 / 2.7 MB |
| Memory of a scratch: `QueryScratch` for A\* | 3.1 MB | 50 MB |

Three floors of 256 × 256 with rooms of 16 and 128 ramps, a body two cells wide: A\* 28 ms, HPA\* 3.1 ms, built in 0.28 s, one cell changed 18 ms, as that is four chunks.

So HPA\* pays off where walls make A\* search widely, and not in the open. In a winding maze most of its time goes into the cells of the way itself, which a short `out` saves. A chunk of a map with three floors takes 4 to 5 ms: spread larger changes over ticks.

**For later slices:** `CellMap` in `layered_grid.blood` is what a search needs of any map of cells; a `FlowField` over floors could be built on it, but is not.

## As built: slice 5

`links.blood` has the slots of links, and `intent.blood` one body on its way: it looks for the way, follows it, takes the links on it and gets out of a jam. This is all that a game needs for one body:

```blood
// In the game's state: `crowd: NavCrowd`, one for the mesh, and `nav: NavAgent` for each body. Shared and not in it: `scratch` and `ring`.
crowd.tick(mesh, dt)                                          // once in each tick, before all bodies
let intent = a.nav.follow(mesh, .Some(goal), me, near, profile, opts, dt, mut crowd, mut scratch, mut ring)
me.claim = intent.claim
if a.nav.link.phase == .Traversing {
    // The game moves the body to `a.nav.link.ahead.leave` in its own way, and then:
    if over { let _ = a.nav.end_link(mut crowd) }
    // Or, when it fell, was carried off, or cannot: `abort_link(mesh, pos, profile, mut crowd)`, which says where the ground is.
} else if intent.status == .OffMeshHandoff { let _ = a.nav.begin_link(mut crowd) }
else { /* move by intent.desired_velocity */ }
```

### How it works

- **In a tick bodies only ask.** `NavCrowd.tick` works out the answers for all at once, at the start of the next tick. So the order in which bodies are asked does not matter, to the last bit.
- **Slots.** Who comes within twice `queue_radius` of a link is in its line. The line is by the tick in which they came, then by `id`, and both directions share it. Nobody leaks a slot: who says nothing for 30 ticks is out of the line; who falls, turns back or has another way gives it back in the same tick; and a slot is held for `timeout_ticks` at most, once for walking up and once more for the link itself. A `timeout_ticks` of 0 means 180.
- **After two timeouts in a row at one link** a body looks for a way without that link for 1,800 ticks. If there is none it tries again.
- **Who is stuck.** A body that got no polygon and no 0.1 m nearer for `stuck_s` stands. It names whom it waits for, and `NavCrowd.tick` follows these names. When they lead to somebody who gets on, it is a queue and is left alone. When they lead around in a circle or to nobody, one goes first for `turn_s` and the others step back. The one to go is who went least often, then the lowest `id`. When it does not help, the next turn is longer, up to four times. Who is held by somebody that is not steered here looks for another way.
- **Searches.** Four at once and then one in two seconds, so at most 36 in a minute, whatever changes.

### What is different

- **`LinkPool.complete` and `abort` are `NavAgent.end_link` and `abort_link`.** The way, the memory and the slot of a body have to change together, and only the body has all three. `begin_link` is new: the controller says when it takes over. There is no `reason`, as nothing would read it.
- **`NavCrowd` is new.** Who holds whom cannot be seen by one body alone.
- **Nobody goes around a link only because others wait there.** A body waits, and looks for another way only after two timeouts. To weigh a line against a detour needs to know how long each link takes.
- **`abort_link` returns the nearest ground, and does not move the body.** Ground below comes before ground overhead, up to 16 m to the side and 64 m up or down.
- **Progress is not measured in a window of 45 to 90 ticks,** but as the time since the body was last nearer to its goal than ever. A window cannot tell a slow line from a jam. The measure stands still while a body waits for a link, and begins anew after a fall, a link or a turn. It does not begin anew when a goal moves by less than 1 m in a tick. Otherwise whoever follows somebody could never be stuck.
- **The usual `stuck_s` of 3.0 and `turn_s` of 0.8 are the best of those swept.** Everybody got through the doors with them, and dense crowds that need no help are as fast as without.
- **`arrive_radius` is not used before a link.** With that of a crowd nobody walked up to it.
- **Small changes to earlier files:** `find_corridor` has a private form that leaves out one link, `NavCorridor.steer` is in two private parts, and `steer` has a private form with another errand. What the public functions do is the same.

### Measured

Circles with a radius of 0.35 m on flat ground at 60 ticks a second. "Without" is without the watchdog.

| A door for one, opposite crowds | Runs | Not through, without | Not through, with | Slowest | Mean |
|---|---|---|---|---|---|
| 10 on each side | 999 | 5 | 0 | 29.6 s | 18.3 s |
| 3 on each side | 999 | not measured | 0 | 8.9 s | 6.4 s |
| 3 on each side, who follow with a delay of 0.15 s | 200 | 4 | 0 | 27.8 s | 11.3 s |
| 10 on each side, with that delay | 200 | 9 | 0 | 42.5 s | 24.5 s |
| 10 on each side, `Separate` | 300 | not measured | 0 | 31.5 s | 19.1 s |
| The five above with other seeds | 8,500 | not measured | 0 | 72.8 s | |

The slowest one is a crowd of 20 with the delay. It is the only one of 2,000 that took more than a minute.

| A gap with links, 39 runs each, 1 s on the link | Slowest | Longest wait |
|---|---|---|
| 12 bodies, one slot | 26.6 s | 21.9 s |
| 20 bodies, one slot | 43.9 s | 37.5 s |
| 30 bodies, three slots | 33.0 s | 19.9 s |
| Two links, each with its line where the other one ends, 1,000 runs | 15.5 s | |
| The same in a passage of 1.6 m, 1,000 runs | 32.0 s | |

Waiting must not begin the measure anew: with that, 28 of the 1,000 runs in the passage stood for ever.

### What to know

- **Call `NavCrowd.tick` once in each tick, and `follow` for every body in every tick,** also for who fell or is steered by others: that is how they give their slot back. `NavCrowd.forget` is for who is no more, and is only quicker.
- **On a link the controller has the body.** When `link.phase` is not `.Traversing` any more and you did not end it, the time was up or the link was shut. Stop moving it, and put it on the ground with `nearest_footing`. A body that is carried off a link while its role stays `.Steered`, `.Kinematic` or `.Locked` keeps its slot until `abort_link` or the timeout.
- **A line behind somebody who never moves can stir.** Two in it may name each other, and that looks like a jam. In 184 of 1,500 runs with six behind a body that stands in a door, some stepped back now and then, for 37% of their time in the worst one. Nobody got through, and all did when the door was free. A rule against it would also leave alone real jams beside a player.
- **Bodies press into each other more when they follow with a delay:** by up to 0.19 m, and 0.14 m without the watchdog. Without a delay it is up to 0.005 m with `Context` and 0.03 m with `Separate`.
- **On a link with more than one slot** bodies may go through each other, unless it has a `width`: then each has [a lane](#as-built-lanes-and-doors-that-open-in-turn).
- **The watchdog is only for ways on a `NavMesh`.** Bodies on a grid or a `FlowField` call `steer` themselves and have none.
- **For slice 6:** `links_debug_lines` draws links, slots, lines and who holds whom. `NavCrowd.inspect_text` says it in one line. The scenes are in `intent_tests.blood`. Show the 0.8 s in which a crowd steps back, as only the eye can say whether it looks right.
- **For slice 7:** a fall is `role = .Suspended`, which frees the slot, and `follow` finds a new way after it. Fallen on a link it is `.Suspended` too, or `abort_link`. `timeout_ticks` has to be longer than the slowest climb. `NavIntent.active_link` has the `kind` and both ends of the link, and `desired_facing` looks along it.

## As built: slice 6

[`examples/sandbox_nav`](../../examples/sandbox_nav/README.md) is a house on two floors with a yard: rooms, two doors that open and shut, a ramp, a bridge over walkable ground, a ladder for one, a wall for three, 100 bodies on a `FlowField`, and a player whom others avoid. It has ten scenes. `tools/proof.ts` plays them without a screen, checks them, plays a take again and makes filmstrips. The tick asks for no memory.

### What it changed in `packages/nav`

- **Who steps back goes 2 m at most, at half speed, and keeps looking ahead.** Before, bodies turned around and walked off at full speed for the whole turn, 3 to 12 m. It looked as if they fled. Two metres are also a little quicker, see below. Such a body does not count as arrived.
- **`NavAgent.look_again`** looks for a way anew. A way is kept as long as it holds, so without this nobody noticed that a door had opened beside it, or that the one ahead had become dear.
- **`NavMesh.clamp_velocity`** keeps a body without a way off the walls, such as a player's.
- **`NavMesh.empty`** is for a state before there is a level. **`NavCrowd.reserve` and `NavAgent.reserve`** take the spare memory again after a state was loaded. Without them the first ticks of a take ask the heap.

### What it looks like

- **Turning about 7 times a second.** In the open it cannot be seen: the trails are smooth. At a door for one it can. Who waits there shuffles by 10 to 30 cm, as the lane pushes it aside and its goal pulls it back. A body that follows with a delay of 0.15 s, as real ones do, shows much less of it: it seems to shift its weight.
- **Stepping back** now looks like making room.
- **At a ladder or a wall** the line is a half circle that looks at the link, and one after the other goes. It looks natural.
- **Behind somebody who stands in a door** and never moves, seven of eight stand still, and now and then one takes a step back and returns.

| Scene | Runs | Mean | Slowest | Turns in a second, mean / worst |
|---|---|---|---|---|
| 16 on all floors | 20 | 15.5 s | 22.3 s | 0.7 / 9 |
| 16 in two streams that cross | 20 | 5.7 s | 6.4 s | 2.5 / 15 |
| 20 at a door for one | 12 | 20.4 s | 22.4 s | 5.3 / 30 |
| The same with a delay of 0.15 s | 12 | 23.0 s | 26.2 s | 1.2 / 7 |
| 100 on a `FlowField` | 2 | 29.5 s | 32.1 s | 7.5 / 28 |
| The same with a delay of 0.15 s | 2 | 28.5 s | 30.5 s | 1.5 / 8 |

Everybody arrived. Ways to calm the solver itself were tried: less acceleration, smoothed velocity, hysteresis, a speed limit for who gets no nearer. Those that took 10 to 20% of the shakes away made doors 11 to 25% slower, so none was taken.

| Stepping back, a door for one, delay of 0.15 s, 0 late | Runs | Mean, before / now | Slowest, before / now |
|---|---|---|---|
| 10 on each side | 300 | 25.4 / 25.0 s | 60.3 / 45.2 s |
| 3 on each side | 500 | 10.7 / 10.4 s | 24.1 / 22.5 s |
| 10 on each side, other seeds | 200 | 25.2 / 24.8 s | 56.7 / 48.9 s |
| 3 on each side, other seeds | 400 | 10.6 / 10.3 s | 23.2 / 19.4 s |

Without a delay nothing changed. The numbers of slice 5 are from before.

### What to know

- **Move bodies with some inertia,** 0.1 to 0.15 s, and turn them smoothly. `desired_velocity` is for a controller, not for a picture.
- **Somebody who stands in a door is for the game to notice.** The lab makes a door dear when the player has stood in it for a second, and calls `look_again` for all. Then all of 20 crowds went by the other door, in 8.3 s on average. Without it nobody got through.
- **A flow field needs an `arrive_radius` that grows** with those who are there. With a fixed one the first to arrive are a cork.
- **On a link give the real velocity in `NavAgentFeedback`.** Others then see where the body goes: 9.0 s and not 10.2 s at the wall. Bodies overlapped by up to 0.36 m where they landed, which [lanes](#as-built-lanes-and-doors-that-open-in-turn) put an end to.
- **`find_nearest` does not find ground that is shut.** Look up the polygon of a door while it is open.
- **`NavIntent` does not say how high the ground is.** The lab asks `find_nearest` in each tick.
- **Doors can be switched so that nobody gets through while it lasts:** two doors 7 m apart, one open when the other is shut, changing every 45 or 90 ticks. Bodies turn around each time, and run out of searches. All arrived within seconds after the doors stayed open. With 60, 120, 150, 240 and 360 ticks all arrived. This is solved now, [see below](#as-built-lanes-and-doors-that-open-in-turn).

## As built: slice 7

`packages/human_nav` leads a `human.Active` over a `NavMesh`: through rooms and doors, around what moves and players, and over links by the figure's own `Step`, `Vault` and `Reach`. For one figure a game writes this:

```blood
// Once: who it is, and links where its movements fit.
let (profile, opts) = (human_nav.profile_of(figure), human_nav.options_of(figure))
let _ = mesh.add_link(human_nav.rail_link(foot, across, 0.22f32)?)?      // also curb_link and ledge_link
let w = human_nav.Walker.new(id, at, heading, figure, .Run)              // plain values, for the game's state

// In each tick, for all, also those who fell:
crowd.tick(mesh, dt)
let _ = w.think(mesh, .Some(goal), near, profile, opts, dt, mut crowd, mut scratch, mut ring)      // NavAgent.follow
let b = w.act(mut active, figure, mut motion, mesh, profile, base, dt, mut crowd)?                 // human.Active.steer, and the links
platform.Physics.step(dt)
active.capture(figure, motion.pose)?
w.look(active, b)                                                        // where the body really is, for the next tick
```

Ways on a grid or a `FlowField` have no links. For them `steering_from_nav(figure, intent, heading, base)` is all there is to do.

### Why a package of its own

`human` and `nav` do not know of each other. `sausage sync` takes everything that a game's packages need, so with `human → nav` each game with a figure would carry `nav` and `world`, also one that only draws the figure. `nav → human` is not possible, as Ring 0 knows no Ring 1. `scene_physics`, `options_ui` and `input_ui` join two packages in the same way ([ADR 0074](0074-core-and-optional-modules.md)). So the helper is `human_nav.steering_from_nav`, and not `human.steering_from_nav` as in section 7.

### What became of the way-finding in `packages/human`

- **Kept, for whoever has no map:** the three sweeps that go around one post or stop at a wall. A player on open ground needs them. Nothing changes for a caller who does not set `routed`.
- **Kept as a reflex:** the edge guard. It looks at the real ground, and a map can be out of date.
- **New: `human.Steering.routed`.** Who sets it knows the way. Then there are no sweeps, as two that go around things pull a figure two ways. The edge guard stops as far from an edge as the speed needs, 0.46 to 0.88 m, and not always at 0.88 m. Otherwise nobody could walk beside an edge, or stand near one.
- **Nothing is removed**, and no caller had to change.

### How it works

- **The map asks for more than a body can do.** A body is late as it is. With a `turn_rate` and an `accel` that it can really do, as slice 3 advised, it was late twice, and gave way too late. With 6 rad/s and 12 m/s², and the quickest response of the gait, the last of a crowd was there in about half the time (see below).
- **A figure steps aside to give way,** since [ADR 0091](0091-steps-of-figures.md). For a way that leads elsewhere it turns. The more it has to turn, the slower it goes meanwhile; from about 70 degrees on it stands and turns.
- **Climbable things are ground, but for links.** So nobody jumps at a rail only because the way leads past it.
- **A link has three parts:** turn, run, and back for another run. Who does not get over, or comes to a rail too slowly to jump, walks back and tries once more, and keeps the slot meanwhile. Before, it gave the slot to the next one and stood in their way: in 60 queues 13 tries were lost, and now 1.
- **After the second miss** it calls `NavAgent.give_up_link`, new in `nav`. It is `abort_link`, but counts like a timeout, so that a body looks for another way after two of them. Without it, who gives up in time would try the same link for ever.
- **The times of the links are for two tries:** 10, 12.5 and 15 s.

### Measured

Jolt at 120 ticks a second, 60 seeds each. `there` is within 90 s.

| Scene | There | Last one, median | Last one, slowest | Falls |
|---|---|---|---|---|
| Three rooms, 2 against 2 through two doors | 240 of 240 | 18.9 s | 25.7 s | 14 |
| Three things that slide across the way of 3 | 179 of 180 | 16.7 s | 24.1 s | 1 |
| A player who walks through 4 others | 300 of 300 | 13.3 s (the player) | 13.7 s | 0 |
| A door for one, 3 against 3 | 360 of 360 | 19.7 s | 40.3 s | 5 |
| A curb of 0.12 m | 60 of 60 | 6.9 s | 13.1 s | 0 |
| A rail of 0.34 m | 60 of 60 | 5.7 s | 5.9 s | 0 |
| A ledge of 1.68 m | 60 of 60 | 7.3 s | 7.3 s | 0 |
| Knocked down in the jump over the rail | 60 of 60 | 11.3 s | 18.4 s | 61 |
| Knocked off the ledge | 60 of 60 | 14.0 s | 21.6 s | 62 |
| 5 at a rail for one | 300 of 300 | 22.5 s | 32.9 s | 1 |

- **After each knockdown the slot was free in the next tick,** and none was left taken at the end. Of those knocked down over the rail, the 30 who were thrown back jumped again.
- **The one who did not arrive** was run over by a sliding box and rolled off the ground, which has no wall there. No map helps against that.
- **Alone** a figure needs 10 s for the rooms and 4 s for the door. The rest is meeting others.
- **The player** was touched for 0.07 s in a run on average.
- **How sharply the map asks,** 12 runs each, median of the last one: with 2.6 rad/s and 3.6 m/s² 43 s in the rooms and 31 s at the door, and 75 s in the slowest run. Between 12 and 25 m/s², and a horizon of 1.2 to 3 s, there is no clear difference.
- **Not needed any more** with that: a smaller radius for the others to see, and a longer `turn_s`.
- **No memory** is asked for in a tick, with all of the figures, the map, the links and the physics.
- **A take with every `NavDecisionTrace`** and the place of each body is the same when it is played again, for the door and for a fall in the middle of a jump.

### What to know

- **The numbers above are from before [ADR 0091](0091-steps-of-figures.md),** which has the ones since. Steps of up to 0.15 m are ground of the mesh now and need no link, no curb asks for a second try, and figures step sideways and back to give way.
- **At a door for one two groups still push a little,** about half as long as before.
- **There is no way down from a ledge.** `ledge_link` goes up only.
- **`crowd` and `Walker` belong into the game's state,** `scratch` and `ring` do not.

## As built: lanes, and doors that open in turn

Two weak points of slice 6 are gone: bodies that overlapped where they came down from a link for several, and doors that open in turn and held everybody up.

### Lanes

```blood
// A wall that three can vault at once, in lanes of 0.8 m.
let _ = mesh.add_link(nav.OffMeshLink { start, end, kind: .Vault, slot_capacity: 3u16, width: 2.4f32 })?
// Each body walks to its own `enter` and comes down at its own `leave`. The game does nothing for that.
let link = a.nav.link.ahead
```

- **`OffMeshLink.width`** is new. The slots of a link with a width are lanes of the same width, side by side, the same ones from both ends. Without one everybody goes along the middle, as before.
- **`NavIntent.link_slot`** is the number of the slot that a body holds, from when it gets it until it is over. `LinkAhead.enter` and `leave`, in `NavAgent.link` and in `active_link`, are those of its lane.
- **Who is wider than a lane has several.** Who is wider than the link, or has no room in any lane, has all of them and goes in the middle, alone. The one who waits longest is still the first, also when it needs more than is free.
- **A lane is given only where the body has room at both ends** and can get there straight from the middle of the link. So lanes that end in a wall or beside the ground are left out. What is between the ends is not looked at, as there `nav` knows no ground.
- **Who is on a link claims the ground where it comes down,** before all others. Bodies that are late touched there by up to 0.22 m without that, and by 0.06 m with it.
- **Who waits keeps `queue_radius` from all lanes,** and not only from the middle.
- **Figures:** `human_nav.side_by_side(link, width, figure)` makes a rail, curb or ledge as many lanes as have room. `Walker` needed no change.

### Doors that open in turn

- **A way whose door has shut is kept.** The body looks for another way at once, as before. When there is none all the way, or it may not search now, it goes up to the door and waits there, with `.WayShut` for a reason. As soon as the door opens it goes on, without a search. Before, the way was forgotten: bodies stood where they were until they could search again, and walked to where the wall is nearest to their goal.
- **Who has turned around twice stays with its way,** for 2 s, and for twice as long after each further time, up to 16 s. The first time costs nothing, so in all other scenes nothing changes. After 30 s without a turn all is forgotten.
- **Both are needed.** Without the first, the numbers of the lab are as before. Without the second, a body goes to and fro for ever between two doors 18 m apart that change every 120 ticks. With both, bodies got through in all of 72 such cases: doors 7, 12 and 18 m apart, one open while the other is shut, changing every 30 to 300 ticks, for one body and for eight.

### Measured

`sausage x lab sweep` with seeds from 100 on, for 90 s at most.

| Scene | Runs | Mean, before / now | Slowest, before / now | Deepest overlap, before / now |
|---|---|---|---|---|
| `vault`, a wall for three | 60 | 9.1 / 8.3 s | 9.7 / 9.1 s | 0.36 / 0.00 m |
| `vault`, delay of 0.15 s | 60 | 8.9 / 9.3 s | 11.7 / 11.3 s | 0.50 / 0.06 m |
| `free`, on all floors | 20 | 15.5 / 15.6 s | 22.3 / 22.4 s | 0.36 / 0.00 m |
| `free`, delay of 0.15 s | 20 | 15.9 / 15.9 s | 23.5 / 23.3 s | 0.47 / 0.00 m |
| `ladder` | 20 | 29.6 / 29.6 s | 30.0 / 30.0 s | 0.00 / 0.00 m |
| `door`, `crossing`, `circle`, `jam`, `stander`, `swarm` | 2 to 20 each | the same | the same | the same |

With a delay the wall is 5% slower: what was quicker was going through each other.

| `door`, both doors change every | Late after 90 s, of 40, before / now | Mean, before / now | Slowest, before / now | Searches in a run, before / now |
|---|---|---|---|---|
| 20 ticks | 0 / 0 | 66.2 / 11.6 s | 77.0 / 15.8 s | 402 / 124 |
| 45 ticks | 39 / 0 | 89.2 / 11.5 s | 90.0 / 12.5 s | 316 / 122 |
| 60 ticks | 0 / 0 | 21.0 / 13.2 s | 25.1 / 16.0 s | 145 / 122 |
| 90 ticks | 36 / 0 | 82.9 / 12.0 s | 90.0 / 13.3 s | 174 / 111 |
| 120 ticks | 0 / 0 | 22.2 / 14.0 s | 31.0 / 20.1 s | 128 / 98 |
| 150 ticks | 0 / 0 | 18.8 / 14.9 s | 27.1 / 19.7 s | 119 / 93 |
| 240 ticks | 0 / 0 | 12.5 / 12.7 s | 17.3 / 19.0 s | 54 / 52 |
| 360 ticks | 0 / 0 | 14.1 / 14.6 s | 17.4 / 17.3 s | 47 / 43 |

Seeds from 1000 on say the same: 70 of 320 were late before, and none now.

| Five figures at one rail, 40 runs each | There | Last one, median | Last one, slowest | Falls | Touching, in a run |
|---|---|---|---|---|---|
| One slot (`queue`) | 200 of 200 | 22.3 s | 34.5 s | 5 | 1.7 s |
| Three slots without a width | 200 of 200 | 16.0 s | 25.5 s | 4 | 3.0 s |
| Three lanes in 3 m (`wide`) | 200 of 200 | 9.1 s | 15.7 s | 0 | 1.6 s |

### What to know

- **States and takes from before.** `OffMeshLink`, `LinkSeat`, `LinkTraversal`, `NavAgent` and `NavIntent` have new fields. A state that is carried over as text, as `sausage dev` does when a layout has changed, is read, and they get their defaults: no width, slot 0, no turns. Packed states of another layout are not read, as ever. A take has to be recorded anew if it is to play again to the same end: ways, waiting and landing are not what they were.
- **Meshes from before.** `NavMesh.encode` puts the width where two bytes were 0. So old files are read as before, with no width, and a mesh without widths gives the same bytes and the same version. An engine from before refuses a mesh that has one.
- **Who cannot get through a door that has just shut is `.Blocked` with `.WayShut`,** at the door, and not `.Stuck` with `.OffNav` near its goal. A body that never had a way there is as before.
- **Who has turned around often can wait up to 16 s** at a door that stays shut, although another one is open.
- **Where doors are shut for long, it is a little slower:** by 2 to 4% at 240 and 360 ticks, and by 12% at 360 ticks with a delay of 0.15 s, in 20 runs. The door that a body waits at is not always the first to open.
- **Before it begins, the game should still look whether somebody stands at `leave`.** The claim asks them to go, and does not make them.

## Left out

- **Fixed-buffer Asymmetric ORCA / RVO2:** Left out of v1. `ContextSteer16` + Predictive TTC separation + corridor clamping cover active-ragdoll, action, sports, and swarm games better without ORCA's inertia and symmetry-deadlock traps. `NavAgentFeedback` (`role`, `actual_velocity`, `radius`) and `SpatialGrid2D` already provide the exact inputs needed to add Asymmetric ORCA later as an opt-in strategy without breaking any API.
- **Offline 3D arbitrary triangle-soup voxel NavMesh baker (`packages/cook`):** Deferred to a dedicated follow-on ADR when a complex 3D level-authored game needs arbitrary polygon-soup baking. Committed to a pure-Blood `rerecast`-style baker in `packages/cook` emitting this ADR's `NavMesh` binary format.
- **Polyanya exact unweighted 2D polygonal search:** Deferred as an optional specialized query mode for unweighted fixed-radius 2D meshes if a competitive top-down/RTS game needs exact Euclidean optimality over corridor A\* + SSFA.
- **Dynamic moving NavMesh islands (`landmass`-style local frames for ships/elevators):** Deferred; `NavMesh` tile/link seams leave room to add transform-frame islands later.
- **Full 3D volumetric navigation (flying/swimming octrees/SVOs):** Out of scope; `packages/nav` is 2.5D (XZ + vertical layer spans + off-mesh links).
- **Gameplay tactics (cover selection, flanking, formations, squad orders):** Belong in game `sim/`; games feed those desires cleanly into `ContextSteer16`'s `interest`/`danger` slots or `AreaCosts`.

## Rejected

- **Wrapping C++ Recast & Detour in Ring 0 or Ring 2 for runtime queries:** Violates Ring 0 zero-FFI isolation, brings cross-platform float non-determinism (`findNearestPoly` butterfly desyncs), and exposes DetourCrowd's hardcoded `MAX_NEIGHBOURS=6` / `separationWeight` limits.
- **Polyanya as the sole NavMesh algorithm:** Breaks under weighted terrain areas (mud/fire/hazards violate straight-line interval optimality) and degrades on varying agent radii.
- **Raw ORCA/RVO2 as the primary steering solver:** Holonomic assumption fights active-ragdoll inertia (`packages/human`), deadlocks symmetrically in doorways, and obscures why an agent chose a velocity in Game Tape.
- **Naive XZ flattening for nearest-poly lookup and SSFA:** Corrupts multi-floor rooms, bridges, and spiral stairs.
- **Black-box coroutine off-mesh links:** Cause permanent AI freezes when a physical character is tackled, stunned, or knocked down mid-traversal.
- **Global `agentRadius` baking compromise:** Erodes doorways or causes wall clipping when agent sizes differ; solved instead via `true_clearance` on grids, `portal_width` filtering on clean meshes, and discrete `NavMeshSet` tiers for complex 3D levels.
- **Hash maps or per-query heap allocations:** Break determinism and `@budget(max_heap_allocs: 0)`.

## Limits & Where Evidence Is Thin

- **Measured so far:** grids, `FlowField` ([slice 1](#as-built-slice-1)), meshes and corridors ([slice 2](#as-built-slice-2)), steering, also of crowds ([slice 3](#as-built-slice-3)), floors and HPA\* ([slice 4](#as-built-slice-4)), links and jams ([slice 5](#as-built-slice-5)), a whole level ([slice 6](#as-built-slice-6)), and real bodies ([slice 7](#as-built-slice-7)).
- **2D/2.5D builder scope:** `NavMesh.build_2d` handles outlines that touch and overlap, holes, ramps and layers of floors; messy overlapping 3D artist triangle soup waits for the offline pure-Blood voxel baker in `packages/cook`.
- **Single-radius polygon erosion on complex 3D meshes:** `portal_width` filtering handles wide vs. narrow doors cleanly on convex meshes, but agents whose radii differ by > 2× in cluttered 3D spaces still benefit from baking 2–3 discrete `NavMesh` size tiers (`Small` / `Medium` / `Large`) once the offline baker exists.
- **Dense doorways:** the watchdog of [slice 5](#as-built-slice-5) brought all of 11,198 crowds through a door for one, the slowest in 72.8 s. That is no proof that none can stand for ever. The numbers are from circles on flat ground; [slice 6](#as-built-slice-6) shows what a house with doors, floors and links does. With real bodies 60 of 60 groups got through ([slice 7](#as-built-slice-7)), the slowest in 40.3 s.
