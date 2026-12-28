# ADR 0064: Asking Whether an Asset Is There, Shader Parts From Another Folder, and Assets That Do Not Ship

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0017](0017-asset-files.md), [ADR 0027](0027-scoped-assets-and-transitions.md), [ADR 0035](0035-wgsl-shaders.md), [ADR 0043](0043-show-and-data-assets.md), [ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md)

## Context
The first full game ran into three limits of `assets/`:
- **It could not ask whether a file is there.** `read` gives a stand-in and a diagnostic for a missing one. A game that brought over only some of its arenas had its tests let that diagnostic pass.
- **A shader could include only parts next to it.** A game that makes shaders from a script had to write them into the folder of the parts they share.
- **All of `assets/` went into the program.** Arenas that were not used came to 1.1 GB, in one file for players.

## Use
```blood
if platform.Assets.has("arenas/old.glb") { s.old = platform.Render.load_mesh(platform.Assets.read("arenas/old.glb")).raw }
```
```wgsl
#include "surface"
#include "common/noise"   // assets/common/noise.part.saus.wgsl
```
```toml
# sausage.toml
[assets]
leave_out = ["lab/**", "arenas/old_*.glb"]
```
```
$ sausage build        # Ragball, with leave_out = "venue/*.wav"
ok: built app.main -> build/ragball
left out 3 asset files of 640 kB by [assets] leave_out: venue/frost.wav, venue/meadow.wav, venue/neon.wav
build/ragball: 17.8 MB, of which 528 kB are 106 assets
```

## Decision
1. **`platform.Assets.has(name) -> bool`** says whether `read` would give the file itself. It reads nothing and tells of no problem. Names are spelled as for `read`, model parts included (`kit.glb#Post`); one that leaves the folder is not there.
   - It is in every layer: `assets.Live` over a library, the guest's table (`asset_has`, API version 22) and the runner.
   - **In `sausage dev` a file the game asked after runs `on_reload` again when it comes or goes,** and its name is in the swap's `changed`. Only the game knows what it does without it.
2. **A shader may include a part from any folder of `assets/`.**
   - **A name with a folder is from the top of `assets/`,** as asset names are: `"common/noise"`. `assets/common/noise` and `/common/noise` mean the same. A name alone is next to the file that includes it, then in the engine's `shaders/`: a part in `common/` that includes `"hash"` gets `common/hash.part.saus.wgsl`. For parts next to their shader, nothing changed.
   - **Every part is an input of the shader,** with its stamp, wherever it is. So the cooker cooks every shader that has a part again when the part is saved, and `sausage dev`, which follows all of `assets/`, shows them at once. So is the place of the game's where a name alone would be found before the engine's: a part that appears there is an edit too, and is told as `shader.part_name` without another file being touched.
   - **Refused, with a diagnostic:** a path that leaves `assets/`, by `..`, a drive or a link, also a link next to the part that includes it by its name alone, hidden or not (`shader.part_place`); parts that include each other in a circle, itself too (`shader.part_cycle`, with the circle in `actual`); a part in a folder with the name of one of the engine's (`shader.part_name`, as the name says what a shader is); one that is not there (`shader.no_part`, with the parts of that folder). A shader that is no asset, such as the engine's own, has no `assets/` to name.
3. **`[assets] leave_out` in `sausage.toml` keeps files out of the program that `sausage build` and `sausage run` make.** `sausage dev`, `sausage test` and `sausage cook` still have them all.
   - **A pattern matches a whole name below `assets/`:** `*` is any letters in a folder, `**` any folders, `?` one letter. One that matches a folder takes all below it, so `lab` is `lab/**`. A model goes whole, with its parts. `./lab/`, `assets/lab` and `lab\` are `lab`, one pattern may be given as text, and one that leaves the folder is refused when the manifest is read (`assets.bad_pattern`).
   - **The build says what it left out,** and how big the program is and how much of it is assets.
   - **The build fails for a pattern that leaves out nothing** (`build.leave_out_unused`, with the nearest asset), as a typing error would ship what was meant to stay out.
   - **It fails for a name of a file left out, in quotes, in what ships** (`build.left_out_named`): in a text file of `assets/` that ships (any `Kind.Data`, such as a look that names its panorama), or in the Blood code of the game's own packages that ship, tests and comments aside. A file that is missing is found on the machine that builds, not by a player. A quoted name in any format is a name, so no format needs a rule of its own; the escapes a path can have in "..." (`\\`, `\"`, `\/`) are read first.
   - **Code may name a file left out that it asks about:** where the game's shipped code has `has("lab/a.png")` with the name in quotes, its other mentions in code are taken to be guarded. A text file that ships may still not name it, as nothing there can ask.
   - It looks only at files that are left out. A name in quotes of a file that was never there is not looked for: `read` tells of it while the game runs, as before.

## Limits
- **A name made in code is not seen,** such as `"arenas/${key}.glb"`. Such code asks `platform.Assets.has` first.
- **There is no flow analysis:** once any shipped code asks `has` about a name, a `read` of it elsewhere that does not ask is not caught.
- A quoted name in a text file that ships is a name, also in a comment of that file.
- `has` in the runner answers from the cooked list. A cooked file deleted from `.sausage/assets` by hand still counts, and `read` then gives `assets.damaged`.
- `sausage check` does not look at the patterns. `sausage build` does, after cooking.

## Verification
- `packages/assets`: `has` for every spelling, outside names and model parts, with no diagnostic; patterns, their spellings and refusals; a plan with shared bytes, patterns of no use and patterns that match what another took; names in quotes with their escapes; a pack without what was left out.
- `packages/runner`: `has` through the runner, with names made plain once, and a file that comes and goes running `on_reload`.
- `packages/cook`: parts from other folders in every spelling, `assets/` before a part at the top included, an edit of a part cooking all five shaders that have it, errors in a part's own lines, the refusals above, a link out of `assets/` by a path and by a name alone, and a part that appears with an engine part's name, beside a shared part and beside the shader.
- `packages/cli`: the manifest, `assets` that is no table, the plan, both build failures, comments and `has` in code, and what the build tells.
- With a real guest (`sausage dev --headless --jsonl`, by a reviewer): `has` over API version 22, and `on_reload` when the file was made and removed.
- By hand: `sausage build` of Ragball with `leave_out = "venue/*.wav"` left out 640 kB, and `"vfx"` was refused as its effects name those files.
