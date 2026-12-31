# Blueprints and Scenes: packages/scene

A blueprint says what a thing is, a scene where things stand. Both are text in assets/, and `sausage cook` makes one flat list of each, in which nothing is inherited any more. The game reads that list and makes its own things of it. Add a Dep on scene to the packages that read them.

assets/props/crate.bp.toml:

  extends = "props/base"              # one base, and traits = ["traits/lit"] for what goes across; the ending may stay away
  tags_add = ["cover"]
  [params]
  wood = { kind = "color", default = "#b5835a" }
  [mesh]
  asset = "kit.glb#Crate"
  tint = "$wood"
  [collider]
  box = 1.0                            # or [w, h, d]; sphere, capsule, hull, mesh
  motion = "dynamic"                  # by physics; static, kinematic (by the game), or upright: by physics, never tipping over
  mass = 25.0                          # kg; also friction, restitution (bounce, 0 to 1), swept = true for what is shot, layer, sensor
  [variants.broken.mesh]
  asset = "kit.glb#CrateBroken"
  [data]                               # your own, checked by your schema
  kind = "container"
  hp = 40

assets/yard.scene.toml:

  [placements.crate_1]
  bp = "props/crate"
  at = [3.5, 0.0, -1.2]
  turn = 25                            # degrees
  params = { wood = "#335577" }
  [placements.start]
  marker = "spawn_point"
  [subscenes.office]
  scene = "rooms/office"
  at = [12.0, 0.0, 0.0]

- In on_reload, and `draw` shows what was read:

  let yard = scene.ResolvedScene.read_cooked(platform.Assets.read("yard.scene.toml").view_of())?
  for e in yard.entries {
      if e.marker is .Some(m) && m.kind == "spawn_point" { start = e.world.pos }
      if e.data<Container>("container")? is .Some(c) { chests.push(Chest { at: e.world.pos, hp: c.hp }) }
      if e.mesh is .Some(m) {
          let mesh = platform.Render.load_mesh(platform.Assets.read(m.asset))
          things.push(platform.DrawMesh { tint: m.tint.packed(), ..platform.DrawMesh.at(mesh, e.world) })
      }
  }

- `Container` there is a struct of yours with the fields of [data]: @derive(std.Json) struct Container { hp: u32 = 50u32 }. An entry of another kind gives none. Without the helper, look at data_kind first: data_json of a thing without [data] is {}, which decodes too.
- An entry also has path ("office.desk"), a key that stays the same as long as its names do, local, parent, tags, sockets, and rig, collider, area, light and audio where the file has them. `blood show scene.ResolvedEntry` and `blood show scene.ColliderFacet` have all fields. Parents come before what is on them.
- DrawMesh defaults to Standard PBR. Try platform.Standard { metallic: 1.0f32, roughness: 0.3f32 }.desc(), platform.Stylised {}.desc() or platform.MaterialDesc.unlit(). Set render.Look { finish: .Stylised } when opening the session and finish = "stylised" under [dev.render] in sausage.toml to change the default for the app and tools. For a surface, or pictures: material: platform.Render.add_material(platform.MaterialDesc { tex_0: picture.raw }).raw.
- Helpers: yard.by_key(scene.InstanceKey.of("office.desk")) is its place in entries. yard.place("crate_9", blueprint, transform)? puts in one more, from scene.ResolvedBlueprint.read_cooked, for things that the game makes while it plays. yard.static_batches() has what never moves, for keep_meshes. scene.instantiate_transforms(yard, mut graph, mut links, mut nodes)? fills a world.TransformGraph, for things that carry others; scene.apply_socket_links and scene.joint_place then keep what is on a joint in place. After an edit, scene.diff(old, new, mut delta) says what came, went and changed, and scene.merge_local and scene.merge_data keep what the game has moved or used up. yard.inspect() is all of it as JSON.
- What [data] may hold is said once, in Blood: pub fn schema() -> scene.Schema { scene.Schema { kinds: [scene.DataKind.of("container", [scene.Field.int("hp", 1, 100, 50)])] } }, also Field.flag, float, str, one_of, color, v3 and asset, and [targets] schema = "sim.schema" in sausage.toml. sim/package.blood then needs a Dep on scene. The cooker asks that function again when the code behind it changes. Only a mistake in its package, or in one that this needs, stops the cooking (scene.no_schema), so keep it in a small one such as sim. Notes that no program reads go to [meta].
- tint under [mesh] reaches the picture when your code hands it on: platform.DrawMesh { tint: m.tint.packed(), .. }, and the same for a KeptMesh. The engine's own look shows it. A surface of your own has to multiply by s.color, or the tint does nothing.
- `sausage dev` cooks a scene again when any file behind it changes, a base or a trait too, and runs on_reload. A mistake is told with its file, line and field, and the game keeps the last good scene.
- To rename a file: rename it, write assets/redirects.toml with [blueprints] "props/crate" = "props/chest" (scenes too; [assets] is for models, sounds and the like, [fields] for names in [data]), and all goes on with a warning. `sausage cook --fix` writes the new names into the files and changes nothing else in them. Then delete redirects.toml.
- Bodies and areas: add a Dep on scene_physics, keep a scene_physics.ScenePhysics.new() and a time.AreaSpace in the state, and call take(yard, graph, nodes, mut areas, words)? in on_reload, for the first time and after each edit. Words says what the layers in the files mean. In a tick: drive(graph, nodes), platform.Physics.step(dt), read_back(nodes, mut graph), graph.propagate(). carry_places before a take keeps what physics moved where it is. examples/sandbox_scene/game/src/level.blood has all of it.
- `sausage cook --show yard` lists the things of a scene or blueprint; with --json also which file each value is from.
- To look at a scene without a game that runs, `sausage edit` (add --json for tools). Without SCENE it is the only one that is in no other. It cooks first, and tells what is wrong with the scene besides the answer:

  sausage edit discover [SCENE]          # the blueprints with their parameters and sizes, the scenes, the kinds of [data]
  sausage edit query yard --text lamp    # also --tag, --facet light, --kind container, --within X,Y,Z,X,Y,Z, --offset, --limit
  sausage edit query --near 4,0,1 --radius 2.5     # the nearest first, measured to the box around each thing
  sausage edit inspect office.desk       # all about one thing: its size, the file of each value, the tables that can change it
  sausage edit pick --xy 640,360 --view 1280,720 --cam 0,4,8,0,0,0     # what is under a pixel; the camera is where it is and what it looks at

  A mesh counts as large as its box, and a light, marker, sound or area without a mesh as a ball of 0.25 m. Pick goes by the triangles of a mesh, so what is seen through a door is found.
- To change a scene from there, give the doc_rev of the last answer about it. When a file of the scene was changed since, nothing is written. Comments and all else in the file stay as they are:

  sausage edit place yard props/crate --key box --at 3,0,1 --base-rev REV     # also --turn 90, --parent PATH, --stand-on PATH, --param NAME=VALUE, --data NAME=VALUE
  sausage edit move yard box west.lamp --at 0,0,1 --relative --base-rev REV   # --stand-on PATH puts it on top of another thing
  sausage edit set yard west.lamp light.range 4 --base-rev REV                # for this one thing; --target source writes the file it is from
  sausage edit clear|dup|delete|reparent yard PATH --base-rev REV
  sausage edit batch yard --file changes.json --base-rev REV                  # all of them or none; - is the standard input
  sausage edit undo --tx ID                 # takes back one change and leaves what others did since; `redo` makes it again

  changes.json is a list: [{"op": "place", "bp": "props/crate", "key": "box", "at": [3, 0, 1]}, {"op": "set", "path": "west.lamp", "field": "light.range", "value": 4}]
  With --json the answer has the tx_id, the new doc_rev for the next change, and where everything is now. --dry-run writes nothing. A request with an --id can be sent again, and is carried out once.
  While `sausage dev` plays the scene, each of these also takes --look after.png --frame affected, for a picture of what it made, or --wait: `sausage guide edit`.
- A blueprint that is only there to be a base may lack what a thing needs, such as a mesh without an asset. `sausage cook` says so, and only placing it is a mistake.
- In code: scene.Blueprint.new() and scene.Scene.new() make the same, and to_toml() writes them.

## Ground to walk on

With a table [nav] in a .scene.toml, `sausage cook` makes ground for packages/nav out of all colliders that stand still, for each body in it:

  [nav]
  bodies.person = { height = 1.8, radius = 0.35, max_climb = 0.35, max_slope_deg = 45 }   # metres and degrees; what is not said is as here
  areas = { door = 8, mud = 3 }        # names for the numbers 0 to 31 of nav
  ignore_layers = ["camera_only"]    # colliders that nobody who walks meets
  [placements.rug]
  bp = "props/rug"
  nav = "ignore"                       # as if it were not there; also "block": nobody walks on top, and "ground": the mesh of a thing without a collider counts
  [placements.marsh]
  bp = "ground/marsh"
  nav.area = "mud"                     # its own ground is of this area
  [placements.front_door]
  at = [2.0, 1.0, 5.9]
  nav = { area = "door", size = [0.9, 2.2, 0.4] }   # the ground in a box around `at`, which the game can shut

- Read it in on_reload, with a Dep on nav: nav.NavLevel.decode(platform.Assets.read("yard.scene.toml#nav/person").view_of())? has the mesh, and a sheet with the body and the doors by name. level.mesh.set_zone(level.sheet.zone("front_door")?, 8, nav.FLAG_BLOCKED) shuts one; the key is the whole path, such as house_2.front_door. After a reload the mesh is new, so shut again what the game has shut, and look for each way again.
- `nav` works in blueprints, variants and overrides like every other table, and in Blender as a custom property: nav = ignore, nav.area = door. Only the [nav] of the scene itself counts, not those of the scenes in it.
- What a game or physics moves is never part of the ground: a door is a doorway that stands still, a leaf that slides, and nav with a size on the doorway.
- Scene and ground come in the same reload. When one cannot be made, both stay as they were and `sausage dev` says why. A new color bakes nothing; a large level takes some seconds, while the game plays on.
- Floors have to touch: a slit of more than a tenth of the body's radius can end the ground, though a foot would not notice. For stairs, a ramp as the collider walks best (nav.short_treads).

## A level out of Blender

level.glb#scene is a scene too: the objects of the model, as things. Mount it in a .scene.toml, and change there what Blender does not know:

  [subscenes.level]
  scene = "level.glb#scene"
  [subscenes.level.overrides.Crate_001]
  tags_add = ["loot"]                  # or at, mesh.tint, remove = true ...

The cooker only reads the .glb and never writes to the .scene.toml, so export as often as you like. The order of the objects does not matter. An override whose object is gone is an error, and the last good scene stays.

- Export as glTF Binary with Include > Custom Properties ticked and Transform > +Y Up on. Meshes, empties, parents and collection instances come along; lamps, cameras, and figures with bones do not, with a warning.
- The name of an object is its key: letters, digits, _ and - stay, a dot or a space is _ (Crate.001 is Crate_001). Rename an object, and it is another thing. Objects that share a name, as copies of a collection do, have the names above them in front: Set_001-Chair.
- An object with a mesh is a thing with that mesh. Objects that share a mesh share it in the game too, so use linked copies (Alt+D).
- An empty with something in it is a group, which moves what is in it. An empty with nothing in it is a socket of the object it is parented to, for attach = "top". One on no object is a marker, named after it: spawn_point.003 is a spawn_point.
- Custom properties of an object (Object Properties > Custom Properties) are fields of a placement, with dots in the name: bp = props/crate places a blueprint where the object is, and its mesh is then only for you to see. collider = box, hull or mesh is made from the object's own mesh, and so is area = box. mesh = false hides the mesh, for a wall that is only a collider. tags, marker, marker.radius, light.range, data.kind, data.hp, params.wood and the others work as in the text. A name that is no field is told and left out; names that start with _ or meta are notes.
- Apply uneven scale before you turn what is in it (Ctrl+A > Scale). A skewed mesh is not possible: the thing gets the nearest turn and scale, with gltf.skewed. Scaled to 0 is an error.
- `sausage cook --show level.glb#scene` lists the things and their keys. meshes = "scene" in level.model.toml leaves out the meshes that no scene places, level.glb as one and level.glb#Crate, which makes a level smaller and many times quicker to cook.
