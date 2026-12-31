# ADR 0017: Asset Files

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0004](0004-consumer-dependencies-and-sync.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0008](0008-build-run-dev.md)

## Context
A game could not load a file. Its art was bytes in its code, so an edit of a picture built and reloaded the code, and a shader had to be cooked by hand first.

## Use
Files live in the game's `assets/`. `on_reload` reads them by name:

```blood
pub fn on_reload(mut s: sim.GameState) needs { platform.Render, platform.Assets } {
    let picture = platform.Render.load_png(platform.Assets.read("hero.png"), true, true)
    let glow = platform.Render.add_surface(platform.Assets.read("glow.saus.wgsl"))
    ...
}
```

| File | What the game reads |
|---|---|
| `*.png` | the same bytes, once they are seen to be a whole PNG |
| `*.jpg`, `*.jpeg` | the picture as a PNG: [ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md) |
| `*.data.*` | a file of the game's own, byte for byte: [ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md) |
| `*.mesh` | the same bytes, once they are seen to be a mesh in the engine's format |
| `*.glb`, `*.gltf` | the mesh by the file's name, the skeleton with its clips as `hero.glb#anim`, the sockets as `hero.glb#sockets`: [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md). One mesh alone is `hero.glb#NAME`: [ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md) |
| `*.ogg`, `*.wav` | the same bytes, once every page or chunk is seen to be whole and of a kind the mixer plays |
| `*.vfx.toml`, `*.fx.toml`, `*.sfx.toml`, `*.synth.toml`, `*.mix.toml`, `*.cam.toml`, `*.theme.toml`, `*.face.json` | the file itself, once its package has read it without a mistake: [ADR 0043](0043-show-and-data-assets.md) |
| `*.font.toml` | the measures and the atlas of the font it names, as one file; see [ADR 0037](0037-typography-precision-font-cooking-and-studio-harness.md) |
| `*.icons.toml` | the measures of the icons it names and one picture with all of them, in the same kind of file as a font; see [ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md) |
| `*.rig.toml` | the figure for `rig.load`, once it is seen to be one that can stand: [ADR 0024](0024-figures-as-text-files.md) |
| `*.saus.wgsl` | the compiled surface shader. It may include `surface`, and `.part.saus.wgsl` files of its own: [ADR 0035](0035-wgsl-shaders.md) |

`sausage build`, `run`, `test` and `dev` cook first. `sausage cook` does only that, and lists what there is.

| Measured on one machine, headless, RTX 3070 | median | worst of 50 |
|---|---|---|
| A saved picture is in the running game | 33 ms | 46 ms |
| A saved shader | 50 ms | 61 ms |
| A saved mesh, once | 33 ms | |

This is from before the save until the runner says it has the file; the next frame shows it. About 13 ms of it is the proof's own save, which waits for the disk.
`sausage cook` takes about 1 ms when none of 200 pictures (40 MB) changed, and 32 ms for all of them.

## Decision
1. **One method, `platform.Assets.read(name) -> bytes`.** The loaders of `platform.Render` already take bytes. `packages/assets` has it for tests and shipped programs, and `packages/guest` for `sausage dev`.
2. **A shipped program carries its assets in itself.** *(Until [ADR 0089](0089-content-packs-vfs-and-streaming.md): they are in packs beside it now, and in it with `--single-file`.)* `sausage build` puts them behind the end of the executable, with an index and a mark at the very end, and `assets.Session.open_own()` reads them from there. So one file still is the whole game: it cannot lose its assets or meet those of another version. Compiled-in arrays would make Blood build again for each picture. Memory holds only the index until a file is read.
3. **A wrong name shows.** The game gets a pink and black picture, a plain cube, a striped shader, two flat beeps or a figure that is a box, and goes on. A diagnostic has the nearest name. The scaffolded `app/` and tests stop on it.
4. **Names stay in the folder.** `..`, absolute paths and drive letters are refused, and the cooker refuses links that lead out.
5. **Cooked files are named by their content** and live in `.sausage/assets/`, next to an index. A file is made under another name and then renamed, and the index comes last, so a crash leaves the old state. Time, size and inode say which files to look at, and a hash of the content says which to cook.
6. ~~A cooked shader is also kept next to its source.~~ Not since [ADR 0035](0035-wgsl-shaders.md): the shader compiler is a part of `sausage`, so everyone has it.
7. **One way to compile a shader:** `packages/cook/src/shader.blood`. `tools/build_shaders.ts` calls it for the engine's own.
8. **In `sausage dev`, a new version takes the id of the old one,** whose memory is freed. The runner knows which file each texture, mesh and surface came from. `on_reload` runs again, in the same library and a new instance, only when a file has nothing under an id: the game made something else of its bytes, or two files had the same content. Every id made of the file changes, whoever has it ([ADR 0071](0071-each-load-its-own-across-reloads.md)).
   A sound goes on in its new version from where it is. The old samples are freed when the audio thread has let go of them: each sound counts the orders and voices that use it.
9. **A loop starts again after an edit of an asset,** as after one of the code. `sausage loop wait` answers with a pass only when the runner has confirmed the newest files. Each message has a number for that.
10. **A broken file keeps the version before it,** in the folder and on the screen, under the amber bar. The state file has it as `stale`. `sausage dev` looks at a broken or missing file once more after 50 ms, as an editor may still be writing it.

## A new kind of asset
Add a value to `assets.Kind`, its ending and its stand-in (`packages/assets/src/kinds.blood`), and an arm to `make` in `packages/cook/src/kinds.blood`. The compiler names what is missing. To change it in place, add an arm to `show` in `packages/runner/src/assets.blood`; without one, `on_reload` runs again.

## Protocol
- To the runner: `{"cmd":"assets","id":N,"message":"..."}`. The message says that a file could not be cooked. `--assets DIR` names the folder.
- From it: `assets` with `swap`: `id`, `ok`, `changed`, `on_reload` and `diagnostics`.
- `sausage dev --jsonl` adds `cook_failed` with a diagnostic for each broken file.

## Checks
- `examples/dev_proof -- --assets`: edits of all five kinds, a broken picture and a broken shader, 50 edits of a texture and of a shader with the GPU's counts, eight edits in a loop with a look at the color each pass shows, and the shipped program alone in another folder without a `PATH`.
- `packages/assets/src/assets_tests.blood`, `packages/cook/src/cook_tests.blood`, `packages/cli/src/assets_tests.blood`.
- Two faults put in on purpose were found. When the old version of a shader is not freed, the proof counts 63 pipelines in place of 13. When passes with older files count, `assets_tests.blood` fails; the proof does not see that one, as the moment is too short to hit by chance.
- By hand in a virtual window: the amber bar, and the filmstrip of an edit in a loop.

## Limits
- **Vulkan only.** Shaders are cooked to SPIR-V, as in ADR 0007.
- **Pictures are decoded when the game loads them,** not when they are cooked. Many large ones will need a cooked format.
- ~~There is no exporter for meshes.~~ Any program that writes glTF is one, since [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md).
- **`read` waits for the disk.** Call it in `on_reload`, not in `tick`. ~~There is no loading in the background.~~ Since [ADR 0027](0027-scoped-assets-and-transitions.md), `platform.AssetLoader` reads and decodes in the background.
- **An asset that the code no longer loads stays on the GPU** until `sausage dev` ends, as does one whose bytes are in the code.
- **A build of the code holds up an asset** saved during it, for as long as the build takes.
- ~~A tool that cuts off or signs the end of the program loses the pack.~~ Since [ADR 0089](0089-content-packs-vfs-and-streaming.md) the assets are in packs beside the program. It is still so with `sausage build --single-file`, and the program then says `content.damaged_pack`.
- **The engine's own shader parts are not watched.** Restart `sausage dev` after an edit in `shaders/`.
