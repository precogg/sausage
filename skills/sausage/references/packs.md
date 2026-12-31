# Packs: Which Assets Ship Together

`sausage build` makes a program and a folder: build/my_game and build/my_game.packs/, with the assets in files that end in .patty. Whoever gets the game gets both, as they were built: the program finds the folder beside itself, wherever the two are moved to, also when it is started through a link. The licences go along too (`sausage guide licenses`). In an app for macOS, put the packs into Contents/Resources/packs.

A game that says nothing here has two packs, boot and base, and needs no more. Divide them when a part is bought or loaded later, or should not ship. In sausage.toml:

  [project]
  name = "my_game"
  id = "my_studio.my_game"              # what its packs know it by; see below
  version = "1.0.0"                      # needed once there are packs or mods

  [content.packs.boot]                   # the first pack: what the first picture needs. There is always one
  include = ["ui/**", "boot.scope.toml"]

  [content.packs.arena_frost]
  install = "optional"                   # a game has to do without it
  include = ["arenas/frost/**"]

  [content.packs.workshop]
  install = "exclude"                    # never ships, as [assets] leave_out = ["lab/**"]
  include = ["lab/**"]

  [content.packs.base]                   # all the rest. There is always one
  fallback = true

- install is boot, required (always there), optional, exclude, or patch, with patches = "base" for the pack that it changes. depends = ["arena_ice"] names packs that are there whenever this one is; boot and the required ones always are.
- Patterns are as for leave_out: * is any letters in a folder, ** any folders, and a folder takes all below it. A model goes whole, with its meshes, clips and sockets.
- What stays out goes first, then the packs with patterns, then the fallback. Two packs that want the same file are a mistake (pack.overlap), and so is a pattern that matches nothing (pack.unused_pattern). A patch may take what its own pack has.
- `sausage pack plan` cooks, and says for each asset which pack it goes into and which pattern put it there. With --json, `assets` has a line for each, with pack, ships and rule. The exit code is 1 when `sausage build` would refuse the packs.
- A file may name only assets that are there whenever it is: of its own pack, of boot and the required ones, or of those that its pack depends on (build.cross_pack_ref). That holds for .scope, .bp, .scene, .look, .fx, .vfx and .sfx.toml, and for fields of [data] that your schema says are assets. A file of your own, such as level.data.json, is not looked at.
- Code that names an asset of an optional pack asks platform.Assets.has("arenas/frost/ice.png") somewhere, or stat, try_read or read_range, or the build refuses it (build.optional_named). stat(name).availability is .Unavailable for a file of an optional pack that is not there, with the pack in pack_id, and .Missing for one that is in no pack: enough to offer the pack. Where the code knows from elsewhere that the pack is there, write optional_refs = ["arenas/frost/**"] under [content]. A name made in code is not seen.
- id under [project] is small letters, digits and _, with dots between its parts if you like, 64 at most. Without it the name is used, made to fit. Set it before the game ships and never change it after: a program takes only the packs of its own id, and whoever has an older one would have another game.
- A program and its packs are of one build, and it reads nothing from those of another. `sausage pack inspect build/my_game.packs/base.patty` shows what is in one, and `sausage pack diff OLD NEW` what players have to load again. New code alone changes no pack.
- An optional pack may come or go while the game runs. How a player gets one that was not installed, and how to sell one as a DLC on Steam: `sausage guide delivery`. app/ looks for that when it suits the game, such as in a menu, and always between two frames: if loader.follow(files) { .. } runs when there are other files. It is files.stage() and then loader.publish(files), and keeps what goes wrong in files.pack_problems(); call the two yourself to have the error at once. stage looks at the folder and checks what is new, as a start does; publish makes it the game's files in one step, for reading and for loading in the background. When a new pack is wrong, stage or publish fails and the game keeps what it has. Read again what depends on it then, as on_reload does, and give the store the new list: store.set_catalog(files.files()). What a scope holds already stays as it is until no scope needs it. A pack that the game cannot do without stays open even when its file goes. files.view().format() shows the packs, each with how many files are read from it.
- When a pack is gone or damaged, the program does not start, and says so: content.missing_pack, content.damaged_pack or content.build_mismatch (a pack of another build). While an update replaces the files one after the other, or after one that was cut short, it is the last of these. sdl3.tell_player(TITLE, d), as app/ of a new game has it, shows that in a small window. Only an optional pack may be missing; its patches, and the packs that depend on it, then count as missing too. One that is there but of another build, or without its patch, counts as missing as well: the game starts, and says content.build_mismatch or content.missing_pack once as a warning (`sausage guide delivery`). One damaged file in a pack is assets.damaged, once the game reads it.
- `sausage build --single-file`, or layout = "single-file" under [content], puts everything into the program, for a jam or a friend. Do not sign or strip such a program: that changes its end, where the assets are. Optional packs and patches are refused there, unless you add --bundle-optional. `sausage run` takes both words too.
- [content] also takes compression ("none" or "lz4"), bucket_depth, and cosmetic_only: patterns of what two players may have differently. All else has to be the same for an online game (`sausage guide mods`). For [content.mods] see `sausage guide mods`.
- bucket_align says where the folders of a pack begin. A store sends an update in pieces of 1 MiB, and gaps keep the change of one folder out of the pieces of the next. Without it, a pack of less than 32 MB has its folders at every 4 KiB, so that it stays small, and a larger one at every 1 MiB. `sausage pack plan` shows which. When a pack passes 32 MB, all of its folders move and players load all of it again, once; from 26 MB on the build warns of it (pack.grows). Write bucket_align = "1 MiB" or "4 KiB" to have it your way.
- See docs/decisions/0089 in the engine.
