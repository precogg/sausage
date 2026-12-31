# Mods: What Players May Add

A mod is one .patty file with pictures, models, sounds and data that somebody else made, and never code. A game looks for none until its sausage.toml says so:

  [content.mods]
  enabled = true
  allow_add = ["skins/**", "arenas/*.scene.toml"]    # where mods may put files that the game does not have
  allow_override = ["skins/**"]                       # which of the game's files they may replace or hide
  protect = ["skins/default.png"]                    # what no mod touches, whatever the two above say

What a game may do:

- Each mod always has a folder of its own, mods/ID/. All else is up to the game. Patterns are as in `sausage guide packs`, and platform.Assets.list("arenas/*.scene.toml") finds what mods added.
- app/ of a new game is ready for them: assets.Session.open_own(start.mods(folders), ..) looks in content/mods of the player's own data folder. Older games: compare app/src/main.blood with that of `sausage new`. A mod there is taken at the next start, or by files.stage() as a pack is.
- Nothing that is wrong with a mod ends the game. files.last_error() has the faults of the game, files.mod_problems() those of mods, each with the id of the mod; take_mod_problems() gives what is new since the last time. A file that is broken is left out, and the one below it shows: that of another mod, or of the game. files.forgive(d)? keeps the game going when the renderer refuses something while there are mods.
- Mods from the Steam Workshop go through the same checks. app/ needs a few lines for them: `sausage guide delivery`.
- A start that ended before files.mods_worked() makes the next one go without mods, once. The player can ask for that with --no-mods.
- start.mods(folders, order) takes the ids in the player's own order, the last on top. What a mod needs lies below it in any case.
- files.view() has all of it as a value: the mods from the bottom up, what each replaces, hides and had to leave out, which were refused and why, and sim_digest and cosmetic_digest over all that the game sees. files.view().format() is the same for people. In `sausage dev` it is assets.vfs in .sausage/dev/state.json.
- cosmetic_only under [content] names what two players may have differently. The shaders are among it by themselves. All else counts for sim_digest. Two players who play together have to have the same of that, so say here what cannot change a rule: `cosmetic_only = ["skins/**", "mods/**/*.png", "mods/**/*.wav"]`. A model counts, as it may have joints and clips that rules read.
- Online, name the files in both options, files: platform.sim_files(), and call host.watch_files() and guest.watch_files() after each hear. A guest with other mods is not let in, and guest.problem() is netcode.files_differ: its fix says which mods to get, to change and to take out, and guest.files_differ() has the same as lists for a screen of your own. A mod that breaks while the game runs is lost, and with it the rules are others: the session ends on that machine with netcode.files_changed. The host tells the names of its mods to whoever knows the code. This keeps friends from a game that cannot work, and no cheat out.
- An optional pack of the game is compared too, unless it can only be seen or heard: who lacks one that the host has is told to get it. For one that comes while others are in the game see `sausage guide delivery`.
- Whoever replaces a model or a figure of the game keeps its joints, clips, sockets and parts, or that file is left out: code that asks for one by name would find nothing.
- The game reads its own data from a mod as from anybody: a level.data.json may say anything. Look at each number before you use it.

How to make one: a folder with pack.toml and assets/.

    id = "community.big_heads"              # who made it, a dot, and what it is: small letters, digits, _
    name = "Big Heads"
    version = "1.0.0"
    game_compat = ">=1.0.0 <2.0.0"          # the versions of the game that it is for
    depends = ["community.core_kit 1.2"]    # not without these. base is the game itself
    load_after = ["community.colors"]       # above these, where they are there
    conflicts = ["community.old_heads"]
    hide = ["skins/hat.png"]                # files of the game that it takes away

- Only id and version have to be there. Its own files go into assets/mods/community.big_heads/, and those that replace one of the game under the name that they have there.
- `sausage pack big_heads -o big_heads.patty --sdk my_game.mod_sdk.json` cooks and packs it, and says what this game would not take. `sausage build` writes that .mod_sdk.json beside a game that takes mods; it has no assets in it. Hand it to whoever makes mods. Cooked files stay in big_heads/.sausage/.
- In a mod: no shaders, and sounds as .wav, not .ogg. A picture has 16384 pixels a side at most and takes 256 MiB unpacked, a file 64 MiB, a mod 2 GiB.
- `sausage dev --mods FOLDER` plays your project with the mods of that folder over it. A mod that is packed into it again shows at once, and so does a change of [content.mods].

When a mod is refused, all that need it are refused with it, and each says which one was at fault: mod.missing_dep, mod.dep_version, mod.dep_cycle, mod.conflict (the one that comes later is refused), mod.duplicate_id, mod.game_version, mod.kind_version (packed for another version of the engine), mod.shader, mod.ogg. A mod cannot change where figures walk: mod.nav is a mod with ground of its own (a scene with [nav]), and mod.nav_scene one that replaces a scene of yours that has [nav]. mod.not_allowed is about one file, and mod.gone_bad about a mod whose file changed while the game had it open.

See docs/decisions/0089 in the engine.
