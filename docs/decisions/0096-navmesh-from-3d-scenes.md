# ADR 0096: A NavMesh Out of a 3D Scene (`packages/nav_bake`)

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0082](0082-navigation-and-pathfinding.md) (`NavMesh`, `NavTile.build`, links, doors), [ADR 0091](0091-steps-of-figures.md) (steps of 0.15 m are ground), [ADR 0081](0081-blueprints-and-scenes.md) (scene files, facets), [ADR 0088](0088-scene-physics.md) (what a collider is), [ADR 0074](0074-core-and-optional-modules.md) (tiers), [ADR 0017](0017-asset-files.md) (cooking)
- **Extends:** [ADR 0082](0082-navigation-and-pathfinding.md). It left "an offline voxel baker in `packages/cook`" to an ADR of its own. This is that ADR. It moves the core of the baker out of `packages/cook` (question 1).

## Open questions (all answered as recommended)

1. **Where does the baker live?** ADR 0082 says `packages/cook`, which never ships, so a level made in code could not use it. *(Recommended: a new Ring 0, Optional package `packages/nav_bake` of plain functions, which `packages/cook` calls.)*
2. **Is ground that nobody can reach left out?** Tops of tables and the inside of hollow walls become ground too. Dropping them gives a smaller mesh, but one wrong marker can drop half a level. *(Recommended: keep and report all of it. Leave it out only when the settings name the markers where people start.)*
3. **After a level is saved, does the game show it at once and get the mesh later, or both together?** Together, nobody walks into a wall that is new; but a large level shows up a few seconds later. *(Recommended: together. Kept tiles, slice 5, make the wait short.)*
4. **May the queries of `NavMesh` allow 1 mm and 0.1 degrees more than a profile says?** Without it a step of exactly 0.15 m stops a body that climbs 0.15 m, as a file rounds. This changes all meshes, also those of today; flat grids go on comparing exactly. A figure would get 0.156 m and 30.1 degrees, and its feet take steps of up to 0.19 m (ADR 0091). *(Recommended: yes.)*
5. **How much is built now?** ADR 0082 waits for "a complex 3D level-authored game". *(Recommended: slices 1 to 3: the baker, doors, scene files. Each is of use without the next. Slice 4 when a level needs links, 5 when a bake takes over a second.)*

## Context

### What is there

- **`NavMesh` has no way in from 3D.** `NavMesh.build_2d`, `build_from_polygons` (`packages/nav/src/mesh.blood`) and `NavTile.build` (`build2d.blood`) take outlines that somebody wrote. `examples/sandbox_nav/sim/src/level.blood` has its house twice: as boxes for physics and the picture, and as outlines. Nothing says so when they disagree.
- **The hard part of the polygons is done.** `NavTile.build` puts corners on a grid of 1/1024 m, where every side test is exact, cuts crossing edges, triangulates and merges. Outlines may touch and overlap. A polygon is flat. Two neighbours are joined where their edges lie on one another within 2 mm and their heights within `join_step`.
- **The mesh is not shrunk by a radius.** Each query brings its own radius, climb and slope. What the mesh alone can know is headroom.
- **Steps are ground for figures** (ADR 0091): `profile_of` in `packages/human_nav/src/gait.blood` climbs 0.155 m and 30 degrees, and is about 0.35 m wide to each side. Steps of up to 0.15 m on treads of 0.30 m or more are walked, one or a flight. So a bake for figures has to get stairs right, and needs no rule that looks for curbs.
- **Links** have a `width` with lanes since ADR 0082's last part. **Doors** are ground that `set_poly_area` shuts, and bodies walk up to a shut one and wait. It takes the number of one polygon, which no level maker knows.
- **Colliders in scenes** (`ColliderFacet` in `packages/scene/src/resolved.blood`) are boxes, spheres, capsules, hulls or meshes, with a motion and a layer. `packages/scene_physics/src/shape.blood` works out scale and mirroring.
- **Cooking** (`packages/cook/src/cook.blood`) is one thread. It writes all files of a round, and then the one index that names them. A file that fails keeps its last good version.

### What others do

[Recast](https://github.com/recastnavigation/recastnavigation) is under Unity, Unreal, Godot and O3DE: voxels, shrunk by the radius, regions, contours, polygons and a second mesh for heights. Its [`rcConfig`](https://github.com/recastnavigation/recastnavigation/blob/main/Recast/Include/Recast.h) has more than 13 numbers in two units. [Unity](https://docs.unity3d.com/Packages/com.unity.ai.navigation@2.0/manual/NavMeshSurface.html) and [Godot](https://docs.godotengine.org/en/stable/tutorials/navigation/navigation_using_navigationmeshes.html) take meshes or colliders, [Unreal](https://dev.epicgames.com/documentation/en-us/unreal-engine/optimizing-navigation-mesh-generation-speed-in-unreal-engine) colliders. [rerecast](https://github.com/janhohenheim/rerecast) for Bevy takes colliders, and its settings from an agent.

- **People like** colliders as the source, one object per level that needs no numbers, areas painted onto things, and seeing the mesh while they edit.
- **They fight with settings:** Recast's author wrote [a post to explain them](http://digestingduck.blogspot.com/2009/08/recast-settings-uncovered.html), and Unity says of the voxel size "[generally you should not need to adjust](https://docs.unity3d.com/2021.3/Documentation/Manual/nav-AdvancedSettings.html)" it.
- **With tight doors,** as the shrinking is in whole voxels ([off by a cell](https://forum.godotengine.org/t/navigationmesh-size-issues/63212)), **and with stairs** ([spikes](https://github.com/recastnavigation/recastnavigation/issues/773), [polygons that do not follow them](https://github.com/recastnavigation/recastnavigation/issues/854)).
- **With islands and ground inside of solids.** Dropping small regions [does not work across tiles](https://github.com/recastnavigation/recastnavigation/discussions/674).
- **With stale meshes** ("[needs to be rebuilt](https://forums.unrealengine.com/t/navmesh-needs-to-be-rebuilt-ue-5-6/2655054)") and [bakes that differ from run to run](https://forums.unrealengine.com/t/non-deterministic-navigation-build-on-world-partition-map-with-dynamicmodifiersonly/2686692). In Recast the [order of the triangles](https://github.com/recastnavigation/recastnavigation/issues/232) matters.
- **[Van Toll et al. 2016](https://webspace.science.uu.nl/~gerae101/pdf/comparative_study_of_navigation_meshes_main.pdf)** compared builders. Voxels alone cover over 90% but do not always keep ground connected. The most exact one uses voxels only to find the floors.

**Thin evidence:** forum threads show what hurts, not how often.

**We adopt** colliders first, settings from the body, tiles, areas on things, and the same bytes everywhere. **We reject** shrinking by the radius, a cell height, a second triangulator, a second mesh for heights, and a "rebuild" button.

## Decision

| | |
| --- | --- |
| `packages/nav_bake` | New. Ring 0 (`caps: []`, no `needs`, no FFI), **Optional**. Depends on `core`, `geo`, `nav` |
| `packages/nav` | Ring 0, Optional. Gets `NavBody`, `NavPaint`, `NavZone`, `NavSheet` and `NavLevel`: what a game needs without the baker |
| `packages/scene` | Ring 1. The facet and the table `[nav]`, and the size of a shape after scale and mirroring, for physics and the baker alike |
| `packages/cook` | Ring 1, **Dev**. Reads scenes, calls the baker, tells what it found |
| Reload tier | **Tier 0** (data and assets) |

No name in here is of a game (invariant 1), and nothing runs in a tick (invariant 4), except that `set_zone` may, and allocates nothing.

### 1. Voxels find, exact outlines cut

For each tile of 256 by 256 cells, and one cell around it:

1. **Pieces.** Each triangle is cut by the columns of cells. A piece has its lowest and highest point and its extent *inside* of the cell to 1/1024 m. All pieces of one convex solid in a column become one that is full.
2. **Floors.** A piece is a floor if its triangle is flat enough and nothing stands between the climb and the height above it. Two floors within one step are one, the higher. Where the top of a convex solid can be reached from lower ground, no ground stays in the cells under that top if the solid begins within a climb of it. The solid still cuts the regions beside it, or thin walls would leak. This costs up to one cell of ground beside a ramp. Without it a strip of 1 cm stays under the ramp's foot, and a body does not get past it.
3. **Ways.** Two floors beside each other are joined if each is the other's nearest, the step is no more than the climb **at both ends of the side between them**, and there is headroom over the higher one. Every comparison with the climb allows one grain (1/1024 m) more, or steps that equal the climb come and go with the rounding. Where the step is low enough but the headroom is not, both outlines later stay 8 grains off, so that `nav` cannot join them.
4. **Regions.** Floors in one plane go together. One that is further than `flatness` from its best plane is cut in two along x or z, where that helps most. A region has at most one floor in a column: with two, a ramp that winds twice around a pole became one region, and its bake never ended. A region that is one face takes the plane of that face as it was given, so two tiles say the same about it.
5. **Borders.** The border between two regions is **one line, made straighter once, and given to both**. Each side of the tile counts as a neighbour of its own. The other parts of an outline know the real edge inside of each cell, and get straighter only towards the ground, never into a wall.
6. **Layers.** Two regions get different layers of `NavTile.build` if one is over the other, if they are beside each other without a way between them, or if a solid cuts one and only passes the other.
7. **Polygons.** Each convex solid becomes one `NavObstacle` with its exact outline between climb and head, at least 4/1024 m wide. Zones become `NavPaint`. `NavTile.build` cuts it all, exactly.
8. **The check** asks two questions of the finished mesh.
   - *Is every way there?* A mark is a way of step 3 between two regions, with ways beside it for two cells to both sides. It must be there in the polygons, over portals no higher than the climb. If more than two marks of one border are not, both regions are cut again with plainer outlines, up to three times. If that does not help either, the bake warns with `nav.lost_join`, the place, and the two things. Marks over the side of a tile are looked at when the tiles are joined.
   - *Does a body get over it?* For each border that has a place with room, `find_corridor` is asked there for a way from one side to the other, with the body's radius, height, climb and slope. A "no" is the same warning.

**What a builder needs to know,** for cells of 1/16 m, which are 64 grains:

| Rule | Value |
| --- | --- |
| What is still one step, between two floors or a floor and a piece | the climb and 1 grain, or what the ground itself rises: half a cell times its slope along x and z, for both floors, and 2 grains. The larger counts |
| A way at both ends of its side | the same and 1 grain, which is still under 2 mm in all; 8 grains are added to the step where the two slopes differ |
| Headroom of a way | only looked at where the step is over 24 grains. On a slope that goes on it is enough that each floor has its own |
| A region grows over a way | if the area is the same, the slopes along x and z differ by no more than 0.06 together, and the height is within 16 grains of where the last cell's slope leads |
| A region takes the plane of a face | if every floor of it is within 2 grains of that plane |
| Ground past the side of its cell | as far as the next cell has ground at about this height, at most one cell, and 8 grains short of loose triangles that are in the way |
| An outline is made straighter | by up to 48 grains where that takes ground away, and 7 where it adds some |
| A border between two regions is made straighter | by up to 64 grains to either side, always computed in the same direction. By 1 grain where within two cells something stands or the ground ends |
| Corners that always stay | where who is beyond changes, for either side of the border. A border begins and ends on corners of the grid. An outline without such corners keeps its lowest one, the one furthest from it, and the furthest on each side between them |
| Plainer tries | 1: no ground past its own cells. 2: also no more than half a grain taken away, also at its borders. 3: the bare cells |
| Obstacles | one for each solid **and layer**, around all that it cuts there, from 1 grain over what is a step up to 1 grain under the height; a `Block` counts from 8 grains up. Thinner than the grid can say, it is a strip of 4 grains |
| A hole | hangs on its outline by a line there and back, from the first corner to the first corner |
| A mark is there | if portals lead from the middle of one cell to that of the next, each within 2 mm of the line between, with steps up to the climb and 2 grains. Over a tile's side it needs whole ground beyond it, and goes 4 grains past the side |
| Where a border is asked | at the mark with the most room, if that is the radius and 0.15 m or more; from up to five cells before it to five behind, where there is that much room too |

So a wall made of a box is right to a millimetre at every angle. Only colliders of loose triangles feel the cell, and then the mesh loses ground at their edges.

**Why the check is part of the design.** The first draft had none, and its prototype left ramps in pieces at some angles. The next one had the first question only, and it failed at the foot of box ramps without a word: the ways were there, but no body fits past a strip of 1 cm. The second question sees 564 of the 1,012 shapes that go wrong with that prototype, where the first sees none of the ramps. It is a net for the next fault of the baker, with holes in it: of the 24 shapes that still go wrong it sees 2.

### 2. The only settings are those of the body

`NavBody` has height, climb, slope and radius, with the names, units and defaults of `nav.AgentProfile`. From them follow:

| | From | For a figure (0.35 m, climb 0.155 m) |
| --- | --- | --- |
| The width of a cell | the largest power of two that is no more than a fifth of the radius | 1/16 m, a tile is 16 m |
| `flatness`, how far ground may be from its polygon | the lesser of 3/4 cell and 0.4 of the climb, so that two errors never make a step | 0.047 m |
| `join_step` of the mesh | the climb and 1 cm, but no less than 0.5 m | 0.5 m |

There is no cell *height* and no table of raw numbers. The bake allows one grain and 0.1 degrees more than the body says, and the queries of `NavMesh` 1 mm and 0.1 degrees (question 4). A radius under 5/64 m, a climb of less than 0.02 m, a coordinate that is no number or beyond 16,384 m, more than 4,096 tiles, or more than 2^24 pieces in a tile is refused with `nav.limit`: which thing, the count, the bound, and what to do. So bad input ends in a message and not in a full memory.

### 3. In code

```blood
// packages/nav_bake
pub enum Role { Ground, Block }     // Block: nobody walks on it, and it stops a body also where it is lower than a step
pub enum Form { Convex, Mesh }      // Convex: full inside. Mesh: only what its triangles are
pub struct Solid { pub key: str = "", pub form: Form = .Convex, pub role: Role = .Ground, pub area_id: u8 = 0u8, pub points: Vec<core.V3> = [], pub corners: Vec<u32> = [] }
pub fn Solid.block(key: str, at: core.V3, size: core.V3, yaw: f32) -> Solid
pub struct Hand { pub key: str, pub link: nav.OffMeshLink }        // a link by hand, slice 4
pub struct BakeInput { pub solids: Vec<Solid> = [], pub zones: Vec<nav.NavZone> = [], pub links: Vec<Hand> = [] }
pub struct Baked { pub level: nav.NavLevel, pub warnings: Vec<core.Diagnostic> }
pub fn bake(input: BakeInput, body: nav.NavBody) -> Baked fails { core.Diagnostic }

// packages/nav
pub struct NavBody { pub name: str = "body", pub height: f32 = 1.8f32, pub max_climb: f32 = 0.35f32, pub max_slope_deg: f32 = 45.0f32, pub radius: f32 = 0.35f32 }
pub fn NavBody.check(b: NavBody, p: AgentProfile) fails { core.Diagnostic }   // nav.wrong_body
/// Another kind of ground, where there is ground already.
pub struct NavPaint { pub outline: Vec<core.V2> = [], pub layer: u16 = 0u16, pub area_id: u8 = 0u8 }
/// The ground inside of an outline and between two heights: a door, a bridge, a puddle.
pub struct NavZone { pub key: str = "", pub outline: Vec<core.V2> = [], pub low: f32 = 0.0f32, pub high: f32 = 0.0f32, pub area_id: u8 = 0u8 }
pub struct NavName { pub id: u32 = 0u32, pub name: str = "" }         // the key of a link
pub struct NavSheet { pub body: NavBody = NavBody {}, pub zones: Vec<NavZone> = [], pub links: Vec<NavName> = [] }
/// A mesh and its sheet in one file, so that they always fit.
pub struct NavLevel { pub mesh: NavMesh, pub sheet: NavSheet }
pub fn NavSheet.zone(s: NavSheet, key: str) -> NavZone fails { core.Diagnostic }   // nav.unknown_zone, with did_you_mean
/// How many polygons it changed or found so already. 0: there is no ground of this zone.
pub fn NavMesh.set_zone(mut m: NavMesh, zone: NavZone, area_id: u8, flags: u32) -> u32
```

A game shuts one door, whatever tiles it lies in, and opens it again:

```blood
let level = nav.NavLevel.decode(platform.Assets.read("levels/house.scene.toml#nav/person"))?
let door = level.sheet.zone("front_door")?
let n = level.mesh.set_zone(door, DOOR, nav.FLAG_BLOCKED)   // 0: no ground there, so a wrong height or another level
// Later:
let _ = level.mesh.set_zone(door, DOOR, 0u32)
for a in mut agents { a.look_again() }        // who is on a detour keeps to it until told
```

- **Zones are cut exactly** by `NavPaint`, a new last argument of `NavTile.build`. It only changes what is ground already. A region that is under or over the heights of a zone gets another layer, as with solids. A zone wins over the area of the thing below it. Two zones that overlap on one floor are refused (`nav.zones_overlap`), as shutting one would shut a part of the other.
- **`set_zone` takes the polygons whose middle is in the outline and between the heights,** and no numbers from the sheet. So it is right for any mesh. It raises the version of the mesh once, and not at all if nothing changes.
- **After `replace_tile` or a reload all zones are as the file has them, so open.** The game sets every shut zone again before the next tick.
- **It does not see who stands in the doorway.** A body there would stand on shut ground. The game shuts a door when nobody is in it, as it does for the leaf.
- **A shut door costs a little everywhere:** while any polygon is shut, no query on that mesh takes its short cut past the search for walls. Slice 2 measures it.
- **Saves keep keys, never numbers.** Polygons, links and `NavVersion` belong to one mesh. A game keeps which zones are shut by key, and sets them again after a reload. A replay to the tick needs the file it was recorded with.
- **Mesh and code agree about who fits:** a mesh is right for a body that is no taller and no thinner, and climbs and slopes at least as much. A game that also has a dog, for which more is ground, bakes a second mesh.

### 4. In scene files

```toml
# assets/levels/yard.scene.toml
[nav]                                  # this scene gets a mesh for each body
bodies.person = { height = 1.9, radius = 0.35, max_climb = 0.155, max_slope_deg = 30 }
areas = { door = 8, mud = 3 }          # names for the numbers 0 to 31 of nav
ignore_layers = ["camera_only"]

[placements.rug]
bp = "props/rug.bp.toml"
nav = "ignore"                         # as if it were not there

[placements.hedge]
bp = "props/hedge.bp.toml"
nav = "block"                          # stops a body, and nobody walks on top

[placements.marsh]
bp = "ground/marsh.bp.toml"
nav.area = "mud"                       # its own ground is of this area

[placements.front_door]
at = [2.0, 0.0, 5.9]
nav = { area = "door", size = [0.9, 2.2, 0.4] }   # a box around `at`: the ground in it is a zone with the key "front_door"
```

- **Static, solid colliders count.** Not what is dynamic, kinematic or upright, and no sensors. `nav = "ground"` lets the mesh of a thing without a collider count.
- **A zone always says its size.** It is never taken from an `[area]`: that of `examples/sandbox_scene/assets/kit/door.bp.toml` is 2 by 3 m, as it opens for who comes near. A blueprint for a door says `nav` once, on the frame and not on the leaf that slides. A box may be turned about the vertical only (`nav.tilted_zone`).
- **The facet** works in blueprints, variants and overrides like every other one. In a model the custom property `nav` does the same.
- **Mounted scenes** bring their things. Only the `[nav]` table of the scene that is baked counts. A key is the whole path, such as `house_2/front_door`.
- **Shapes:** boxes and hulls are convex, by a new `geo.convex_hull`. Spheres and capsules get 8 by 16 flat sides around the true shape, at most 2% larger. A mesh collider is always `Mesh`. Metres, y up, scaled and mirrored by the same function as physics; a mirrored thing keeps its faces outward.

**What comes out** is `levels/yard.scene.toml#nav/person`, one new `assets.Kind.Nav` with the next free number in packs (13 today, ADR 0089): the format of `NavMesh.encode` as it is, with the sheet and a version of its own in front. Only a `.scene.toml` with `[nav]` has such names, so a mesh called `nav` in a `.glb` cannot clash. The stand-in for a missing one is a level without ground; `NavMesh.decode` learns to read a mesh without tiles, while `from_tiles` goes on refusing one.

**When.** The bake is the last step of a cook. It reads what the new index names, and that index is written after it. So a game gets a scene and its mesh in one reload, or keeps both as they were: a scene whose bake fails counts as failed, under the amber bar. A running game does not bake. Bakes are cached whole, by the version of the baker, the body, and what counts in the scene; a new colour or friction bakes nothing.

### 5. What it tells

All are `core.Diagnostic` with the file as `path`, the placement and property as `field`, and a fix.

| Code | When |
| --- | --- |
| `nav.no_ground` (error) | No collider counts. If things have meshes but no colliders: "give the floor a collider" |
| `nav.upside_down` | The level faces of a mesh look down, and nothing in it is ground |
| `nav.short_treads` | A flight with treads of less than 0.30 m, or steps higher than the climb by up to 5 cm: "put a ramp as collider on it" |
| `nav.lost_join` | See the check |
| `nav.limit`, `nav.no_shape`, `nav.zones_overlap`, `nav.tilted_zone`, `nav.unknown_area`, `nav.unknown_use`, `nav.twice` (errors) | Bad input, a `size` that is missing, two things with one key |
| `nav.island` (slice 4) | Ground of over 1 m² that the largest part has no way to: where, how much, and the nearest place with the step or gap between. Smaller ones are counted. With `reach_from = ["spawn_a"]` in `[nav]` they are left out instead, with all zones counted as open |

`sausage cook --show NAME` prints the body, polygons, bytes, time, zones, links and warnings, and `--json` gives the same as data (invariant 6). `nav.mesh_debug_lines` draws the mesh as today, and `sausage look` shows what the game draws.

### 6. Links, by hand first (slice 4)

`nav.link = { to = "ladder_top", kind = "climb", width = 0.0, slots = 1 }` on a placement goes from it to another. Both ends move with their things. An end without ground is `nav.link_off_ground`, and the link is left out. Links get their numbers in the order of their keys, and the sheet has the keys. Links that are found by a rule wait for a game that wants them: only `human_nav` could write the rules, and a link that a figure cannot do is worse than none.

### 7. The same bytes

The same input gives the same file, in any order of solids and triangles. Triangles begin at their lowest corner, and are sorted by their corners on the grid; solids by key. After the grid there are only whole numbers, and `+ - * /`, `floor` and `sqrt` of `f64`. A tile follows from what is in it and one cell around it. That no processor joins `a * b + c` into one rounding in Blood has not been checked; an entry in `compat/checks.toml` compares a checksum on each platform.

## Measured

A throwaway baker of about 1,100 lines, outside of the repository, did all of part 1 except `NavPaint`. Ryzen 9 7950X, release build, one thread. **The machine was busy with other work, so times are rough.** The pathfinder is that of the branch `fix/nav-floors`, with question 4 answered yes.

**Does somebody get there, and only where they should?** Each shape is baked with boxes and with loose triangles, at 12 to 32 angles and places. Then `find_corridor` is asked for a way with a radius of 0.35 m. "Before" is the prototype without the last repairs of steps 2 to 4, asked the same.

| Shapes that are right | Before | Now |
| --- | --- | --- |
| Ramps 1.6 m wide, 10 to 30 degrees and one of 44; also a tile's corner at the foot, and below 0 | 941 of 1,440 | 1,440 |
| 10 steps of 0.12 and 0.15 m, also for a climb of exactly 0.15 m | 860 of 864 | 864 |
| Spiral stairs of one turn and of two | 192 of 192 | 192 |
| Steps of 0.1 to 0.4 m that equal the climb are walked, and are not with a climb of 2 mm less | 216 of 288 | 288 |
| Ramps that turn, half a turn to two | 159 of 192 | 190 |
| Stairs with a landing and a turn, 0.9 to 1.2 m wide | 375 of 384 | 379 |
| Beams and ceilings over ramps and steps, too low and high enough | 332 of 384 | 380 |
| Bridges, over and under | 130 of 192 | 192 |
| Ramps and steps 3 to 23 km from the middle | 742 of 960 | 960 |
| 3 to 12 slopes that meet | 335 of 336 | 336 |
| Rings of steps, pits, very large and very thin triangles | 504 of 504 | 504 |
| Rails, walls along a ramp, walls on the side of a tile with and without a door | 418 of 480 | 467 |
| **All** | **5,204 of 6,216** | **6,192** |

- **What is still wrong:** 13 loose walls that split a ramp of 1.6 m; 5 stairs with a turn; 4 beams at the foot of a flight; 2 loose ramps of two turns. In the stairs and beams that were looked at the ground is there and wide enough, a radius of 0.3 m gets through and 0.34 m does not: the pathfinder tries one place in each portal, and these are cut in several. This is likely, not proven.
- **The question "does a body get over it"** is asked at 190,000 borders. It says no at 6 of the 6,192 right shapes, where a way around exists. A first try with 0.05 m of room in place of 0.15 m said no at 51.
- **Marks:** in 160 heaps of tilted boxes 14 of 122,812 are missing, in two heaps more than two in one border.
- **Bakes end:** 48 loose ramps that wind twice. Without the rule of one floor in a column 15 of them do not.
- **Smooth hills,** 60 of them, grid 0.5 to 3 m, climb 0.05 to 0.35 m: over 99.9% of the ground is one piece over its portals. A cart with a climb of 0.025 m reaches 2,304 of 2,304 m² of other hills.
- **Order:** levels shuffled, and with other first corners: the same bytes. **Walls** from 2 mm let nobody through; on the side of a tile not even a radius of 0.01 m.
- **A door of 0.9 m** lets a radius of 0.447 m pass between boxes at 60 angles and places, and 0.40 to 0.44 m between walls of loose triangles. The repairs change nothing here.
- **On about 89,000 random places** on the mesh of 40 heaps, 2 were inside of something, by less than 2 cm; 0.1 to 0.5% were past an edge, 6 of them by more than a cell. 0.2% of the true ground is missing with boxes, and 2.6% with triangles.

| Level | Polygons | Bytes | Time with the check | Of this for the second question |
| --- | --- | --- | --- | --- |
| House of 20 x 20 m, 25 boxes, three angles | 91 to 243 | 5 to 12 KB | 44 to 48 ms | 1 ms |
| Flat, 128 x 128 m, 600 boxes at any angle | 14,895 | 690 KB | 2.0 s | 0.04 s |
| Hills 128 x 128 m, 32,768 triangles, 600 boxes | 27,678 | 1.8 MB | 3.3 s | 0.19 s |
| Flat, 256 x 256 m, nothing on it | 256 | 23 KB | 1.3 s | 0.03 s |

The repairs of steps 2 to 4 cost 10 to 19% more time, measured beside the prototype without them. A tile with one face over all of it is not looked at in cells. **Targets,** measured alone, with the check: the house 50 ms, the 128 m levels 3 s.

## Rollout

Each slice is one task.

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1. The baker | `packages/nav_bake` (part 1, one body, `Solid`s); in `packages/nav` the slack of question 4 and `NavBody`; `workspace.blood`, `AGENTS.md`, `docs/ARCHITECTURE.md`, `compat/checks.toml` | The branch `fix/nav-floors`: a floor above or below is not in the way of a body. Without it `find_corridor` gives up on a stair that winds around a pole, however good the mesh is | `find_corridor` takes a radius of 0.35 m up ramps of 10, 25 and 29 degrees, 10 steps of 0.15 x 0.30 m, spiral stairs of one and two turns, a bridge, and 5 slopes that meet, as boxes and as triangles, for `human_nav`'s profile, at 16 angles and 8 places, some with a tile's corner at the foot. **Both prototypes before this one fail this.** Low ceilings, low blocks, steps of 0.1 to 0.4 m at the climb and 2 mm over it. A loose ramp that winds twice bakes in a second. The check finds a portal that a test takes out, and a strip in the way that a test puts in. Hills, thin walls, doors, points in the house, shuffled order and a fixed checksum as measured above. 1,000 heaps bake; input that is no number or too much ends in `nav.limit` within a second. The boxes of `examples/sandbox_nav` give the same ways as its outlines by hand | built |
| 2. Doors | `NavPaint`, `NavZone`, `NavSheet`, `NavLevel`, `set_zone` in `packages/nav`; zones in `nav_bake`; `examples/sandbox_nav` from boxes, without outlines | 1 | Of two doors one is shut: a body takes the other, and with both shut waits at one and goes on when it opens; one on the detour turns back after `look_again`. The same with a door on a tile's corner, after `replace_tile`, and with a door on the floor above. A zone is exact to 1/1024 m, and gives no ground. A wrong height gives 0, and a second call with the same words changes no version. No allocation in `set_zone`. The benchmarks of `nav` with one door shut and with none. All scenes of `sandbox_nav`'s lab as before | built |
| 3. Scenes | Facet and table in `packages/scene`; shapes shared with `packages/scene_physics`; `geo.convex_hull`; `Kind.Nav`; `packages/cook`; the property `nav` in models; the guide; `nav.short_treads` in `packages/nav_bake` | 2 | The same level as `.scene.toml`, model and code gives the same bytes. Rays in the physics world hit ground within 5 cm under each of 1,000 places on the mesh of `examples/sandbox_scene`, also with scaled and mirrored things. A part of `dev_proof`: somebody walks through its house, and a wall that is moved in the running game changes the way in the same reload. A bake that fails leaves scene and mesh as they were. Every wrong word gives its `did_you_mean`. A game without `[nav]` cooks the same files as before Stairs with treads that are too short are told of once for each flight | built |
| 4. Links and reports | `nav.link`, `nav.island`, `reach_from` in `[nav]`, `--show` in full | 3 | A link follows its two things, in lanes if it is wide. An island over four tiles is reported once. With `reach_from`, ground behind a shut door and over a link in its direction stays, and a marker beside the ground drops nothing | planned |
| 5. Kept tiles | Tiles by key in `packages/cook`: version, signed place, body, and what is in it and one cell around | 3 | A moved crate bakes no more than the tiles it was in and is in, up to eight. With and without kept tiles the same bytes. A cook that is stopped half way leaves the last index. The game has a change in the 128 m level after 0.7 s | deferred |
| 6. Later | Links by rules; tiles on several threads; a picture of the mesh without a game; bodies that share a mesh; meshes for streamed worlds | 4 | An ADR or a part of this one when a game needs it | deferred |

## Alternatives considered

- **A port of Recast**, as ADR 0082 noted. It brings contours, polygons and a mesh for heights beside the builder that we have, and shrinks in whole cells, which our queries do not want.
- **Recast itself in C++.** It is FFI, so Ring 2, and `packages/cook` may not link it. Its results depend on the order of triangles.
- **Exact cutting of all triangles, no voxels.** Best for boxes, and part 1 keeps it for them. With triangles of artists every gap of 5 mm becomes a slit.
- **Voxels alone, as fine as needed.** A cell of 1 cm is about 40 times the work of one of 6 cm.
- **Rays into the physics engine.** Ring 2 at cook time, and results that differ between machines (ADR 0079).
- **A third question of the check: is there a portal where the cells have no way?** Tried: 303 right shapes were reported and no wrong one. The asks for ways that must *not* be there are proofs of slice 1 instead.
- **Numbers of polygons in the sheet for doors.** Faster to switch, but wrong after `replace_tile`, and nobody can check them.
- **The mesh in a second reload.** The scene shows at once, but until then bodies walk into what is new.

## Limits & risks

- **Pre-mortem.** *A year on, people write outlines by hand again. Why?*
  - *A stair came apart that nobody had tried.* It happened to both prototypes before this one. Hence the check, a warning with a place, and proofs that walk up things and do not count polygons.
  - *One strange model failed, and the level had no mesh.* An outline that `NavTile.build` refuses is made again, plainer, and on the grid alone at last. The hills with boxes needed 42 tries for 11,596 regions, and none of 160 heaps failed. No such try is proven to work always; slice 1 has 1,000 heaps for that.
  - *The mesh was late.* Until slice 5 a change in a level of 128 m waits 2 to 4 s for its mesh, and the picture waits too.
- **Loose triangles** lose up to 5 cm at each door post, and 2.6% of the ground in heaps. A door frame of 0.8 m made of them may stop a figure, and so may a loose wall that leaves 0.8 m of a ramp. Boxes and hulls do not have this.
- **11 of 6,216 shapes are still wrong** since slice 1, see [As built](#slice-1), and the bake warns at 2 of them. Somebody who builds a stair has to walk it.
- **Ground inside of hollow things** made of triangles is in the mesh. No way leads there, but a random place may lie in it.
- **A slanted edge without a wall** may be off by a cell, 6 cm, and was by up to 20 cm in 6 of 89,733 places.
- **A gap of up to one cell** counts as closed, and one of two cells at some angles. That is wanted for floors that nearly touch, and wrong for a grate.
- **A small climb is dear:** at 0.03 m the hills need four times the polygons.
- **Things that move are not in it.** A door is a zone, a lift a link. A wall that can fall is a zone in a level baked without it, shut until it falls. Loose things are for steering.
- **Large worlds.** 1 km² is about 3,900 tiles, over 120 s and 0.9 to 1.7 million polygons, where `nav` takes 1,048,576.
- **Not tried:** links, kept tiles.
- **A mod can put another model in the place of a collider's.** Physics then has the new shape and the ground the old one, see [As built](#slice-3).
- **It costs** a package, a kind of asset and a facet, and `packages/cook` gets to know `nav`.

## As built

### Slice 1

`packages/nav_bake` has part 1, in new code. `examples/nav_shapes` has the whole table of shapes and 1,000 heaps, and says no when more go wrong than are known to. Its `time` bakes whole levels. In `packages/nav` are the slack of question 4 and `NavBody`. **6,205 of 6,216 shapes are right,** and all heaps bake.

The baker was held against the prototype: apart from what is below, and one loose ramp that winds, the bytes were the same. What is not as in the draft, and why:

- **The stairs were the pathfinder's fault,** but not as guessed under Measured. Where the inner corner of a bend is cut off, two posts stand 3 cm apart, and a line that is pulled against the one goes through the other. The search now also tries the middle of a gap and the place as far on the other side. All 384 are right.
- **The beams were the baker's fault.** The room over a step was measured from the middle of the higher cell, and on a slope that is higher than where the step is. It is measured at the side between the two now. All 384 are right.
- **A floor is left out if any other one is within a step above it.** The prototype asked only those that it had kept, so the result depended on the order of the solids: with another name for the ground 150 stairs came apart.
- **Borders are asked over the sides of tiles too,** 196,000 in all. A no came at 38 borders of the shapes, all in ramps that wind, and at 4 of the heaps. Three right shapes are warned of.
- **`nav.upside_down` goes by the volume** of a closed mesh, as one that is turned inside out has level faces that look up as well.
- **When no try helps, all outlines of a tile are made plainer** once more, before the bake gives up. Slopes are taken in `f64`.
- **It needs `core` and `nav` only,** not `geo`. `Baked` has the mesh itself until slice 2 brings `NavLevel`, and a report in numbers besides.

Still wrong are 9 loose walls of 5 cm along the middle of a ramp of 1.6 m, and 2 loose ramps of two turns. `nav.short_treads` was in no slice's list, and came with slice 3.

Times of one thread, the quickest of three, beside other work. The machine was never quiet, so the target for the hills is neither met nor missed for certain:

| Level | Target | Time |
| --- | --- | --- |
| House of 20 m, the slowest of 3 angles | 50 ms | 34 to 47 ms |
| A loose ramp that winds, the slowest of 192 | 1 s | 0.2 s |
| Flat, 128 m, 600 boxes | 3 s | 1.7 s |
| Hills, 128 m, 600 boxes | 3 s | 3.0 to 3.3 s |
| Flat, 256 m, nothing on it | | 0.9 s |

The house of `examples/sandbox_nav` out of its boxes has a way wherever the one by hand has one. All ways together are a little shorter, as one can step on the low end of the ramp from its side; one way alone is up to a tenth longer, as the search goes by polygons. The checksums were only seen on Linux.

### Slice 2

`NavPaint`, `NavZone`, `NavSheet`, `NavLevel` and `set_zone` are in `packages/nav`, and `BakeInput.zones` and `Baked.level` in `packages/nav_bake`. `examples/sandbox_nav` bakes the boxes that it draws, and its outlines by hand are only left in the test that compares the two. What is not as in the draft, and why:

- **Painted ground always has polygons of its own,** also with the area that is there already. Else a door of area 0 would be one with the floor.
- **A zone may be on a part of a region,** as mud on the lower half of a ramp. The paint is then cut where the plane of the region leaves the heights of the zone.
- **The heights of a zone count with a grain more,** in the baker and in `set_zone`, as a box that stands on the floor begins at the height of the floor.
- **`nav.empty_zone`** is a new warning, for a zone without any ground: most likely its height is wrong. `NavZone.check` refuses a wrong one with `nav.bad_zone` or the code of its outline, and `NavZone.block` makes one out of a box.
- **Two zones that have ground in common are refused,** but for a strip of about 2 mm, as the grid makes one between two doors side by side.
- **`NavLevel` is a state type,** so a game can keep the whole level in its state. A level in bytes begins with `SGNAVL01`, and the bytes of `NavMesh.encode` are its end.

In the lab one can now walk under the high end of the ramp and step on its low end from the side. That showed a fault of the lab: who stepped on from the side stayed at the height of the floor. It bakes once, in 0.2 s, or 1.2 s in a build for tests. So its tests take longer, and `sim.trial` takes a level that is there already.

All 21 checks of `examples/sandbox_nav/tools/proof.ts` pass, one of them with another seed. Which seeds of the scene `jam` get stuck and step back hangs on the polygons of the ground: with bodies that follow 0.15 s behind it was 3 of the first 24 before, 2 among them, and is 5 of 24 now, without 2. So the check plays seed 8. In both all 24 got through, in 23.8 s on average.

**What a shut door costs,** medians beside other work:

| `blood bench packages/nav` | No door shut | One shut |
| --- | --- | --- |
| A way of 34 m in a yard of 97 polygons | 20 µs | 30 µs |
| A way of 29 m among 5,710 polygons | 49 µs | 94 µs |
| A way of 270 m there | 1.0 ms | 1.6 ms |
| One body that follows its way, in one tick | 3.9 µs | 5.4 µs |

`set_zone` itself takes 0.5 µs there, and no memory.

### Slice 3

A scene with `[nav]` has ground for each body after a cook, and `sausage dev` brings both in one reload. `geo.convex_hull` makes the hulls, `packages/scene` has the facet and the table, and what a collider is at a scale is now one function for physics and for ground. `packages/cook` bakes as its last step. `sausage cook --show` tells of the bodies, polygons, tiles and zones of a scene, and `sausage edit` finds, sets and explains `nav` as it does every other facet of a scene. What is not as in the draft, and why:

- **The word inside of the facet is `role`:** `nav = "ignore"` is short for `nav.role = "ignore"`. A wrong one gives `scene.bad_value` with its `did_you_mean`, as in every other facet, so there is no `nav.unknown_use`.
- **Keys have dots,** `house_2.front_door`, as the paths of things have in `packages/scene`.
- **`nav = "block"` takes the mesh of a thing without a collider too,** as `ground` does.
- **Round shapes have 8 to 64 sides,** so many that none is over 2 cm off, up to 64. With 8 by 16 on all of them a field of 3,000 posts took 8.7 s, and takes 4.5 s now, and a ball of 3 m to each side would be more than 5 cm off.
- **Two keys stand before a bake.** One is of the cooked files and saves reading them. The other is of the solids and zones, so that a new color or friction bakes nothing. The baker has a version of its own in both, `BAKE_VERSION`, so `COOK_VERSION` is still 14 and nothing is cooked again that has no `[nav]`.
- **A mod can neither bring ground nor change it.** A pack with a scene that has `[nav]` is refused with `mod.nav`, and one that replaces a scene of the game that has `[nav]` with `mod.nav_scene`. [ADR 0089](0089-content-packs-vfs-and-streaming.md) lets mods change how a game looks, and ground changes the game itself. `Kind.Nav` has the wire number 13, and is left out of `mod_sdk.json`, so that a game without `[nav]` has the same file as before.
- **To do, deferred by the user on 2026-12-25: mods and ground.** (1) Whether a mod may ever bring a level with ground of its own; until a game wants that, and there is a rule for online play, it may not. (2) A mod that replaces the model of a collider changes physics, but not the ground that was made of the old model, so figures can walk through what physics stops. Refuse such a mod.
- **`nav.bad_model`** is new, for a model that no solid can be made of.
- **A collider whose model is missing counts as the box that the game shows for it.** Else a level would lose its floor while a model is away.
- **How long a bake took is not in the report,** as the report and the index are the same for the same input.
- **`nav.short_treads`** goes by the cells and by the edges of the solids. It says the lowest solid of a flight, its place, and what was measured, of at most 8 flights in a level.

**Against physics.** `examples/sandbox_scene` drops a ray at 1,000 places on the ground of its house, and a test of `examples/nav_shapes` at 1,000 on that of its `slopes.scene.toml`, which has ramps, hulls, meshes, balls and capsules, some scaled and mirrored. Each has a collider within 5 cm. The largest difference in height is 0.05 cm in the house and 4.2 cm on the slopes. The places are chosen by area. Round things that are lower than a step are flatter in the ground than they are, by up to 15 cm on polygons of a few centimetres. At 4 places in the house, all within 2 cm of an edge without a wall, the ray straight down missed and one beside it hit.

**It found a fault in a level.** The floors of the three rooms ended 10 cm apart in the doorways, where a foot does not fall through but the ground ended. The doorways have sills now. Nothing warns of such a slit before slice 4 has `nav.island`.

**While a game runs,** by `blood run examples/dev_proof -- --ground`: somebody walks through a house to its far end and through no wall. A wall that is moved is in the game 140 ms later with its ground, in one reload, and they take the other way. A bake that fails leaves both as they were and says why, and the next good save brings both. A level of 160 m with 3,000 posts reaches the game after 6.1 s, in which the game goes on with 338 ticks, beside other work.

**The same files without `[nav]`,** by the cooker before and after this slice: `games/ragball` 111, `examples/sandbox_scene` as it was before 56, a new game of `sausage new` 22. None differs, the index included.

**Weak still:**

- A mod may replace a model that a collider is made of. Physics takes it, and the ground stays that of the game.
- When a bake fails, the scene and its ground stay, but a model that was saved with it arrives.
- A scene that cannot be baked is tried again in each cook until it is mended.
- `sausage edit` answers `cooked: false` when a bake fails, without the reason. That is in the output of `sausage dev`, and in `sausage cook`.
