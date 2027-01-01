# ADR 0097: Pictures as GPU Blocks, Made When a Game Is Built

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user, with the recommendation of both open questions: the design stands, and building it waits
- **Deferred until:** one scene of a real game holds over 500 MB of pictures, or a Steam Deck is too slow and a trial shows that pictures are why. The text was honed after one round of reviews that reshaped it, so it gets a second one before slice 1 starts.
- **Builds on:** [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0017](0017-asset-files.md), [ADR 0027](0027-scoped-assets-and-transitions.md), [ADR 0064](0064-asset-presence-shared-shader-parts-and-shipped-assets.md), [ADR 0069](0069-shaders-for-direct3d-12-and-metal.md), [ADR 0089](0089-content-packs-vfs-and-streaming.md)
- **Requires:** ADR 0089, slices 1 and 2 (packs and mounts), for slices 4 to 6
- **Amends:** ADR 0089: kind 13 in `.patty`, and what `Assets.list`, `sim_digest` and a `Community` pack do with it (§4 below)

## Open questions (both answered as recommended)

1. **Build this now, or when a game needs it?** With PNGs decoded in the background, blocks save about 20 ms once for each large picture, and three quarters of its GPU memory. The driver game holds about 65 MB of pictures in one place, which is little. The price is six tasks, and 101 MB more on disk, about 32 MB more to download, for its nine skies. *(Recommended: accept the design and wait. Start when one scene of a real game holds over 500 MB of pictures, or when a Steam Deck is too slow and a trial shows that pictures are why.)*
2. **Which pictures get blocks if nobody says anything?** Blocks lose a little, and the engine cannot see from a file whether that hurts. *(Recommended: only skies and plain color pictures on meshes that a cooked file names as such. All others stay exact until a line in `sausage.toml` names them.)*

## Context

### What we do now

- `packages/cook` passes on a PNG as it is, and makes one of a JPEG. The game decodes it to RGBA8 and makes mipmaps on the GPU.
- The game says how a picture is loaded, `load_png(png, srgb, mipmaps)` or the same flags in a scope. The cooker does not know it.
- **PNGs with mipmaps were decoded on the main thread, even in a scope.** Branch `fix/background-pictures` moves that to the loader's threads. It needs no ADR and is not part of this one. All numbers below compare blocks with the state after it.
- The flags do not tell what a picture is. The driver game loads its logos and icons with both flags on, as it does its skies, and it takes normals and heights out of pictures with `srgb` off.
- **`GpuCaps` crosses to the game library of `sausage dev`** (`packages/guest/src/layers.blood`, `graphics_caps`). A new field there changes the ABI. `PixelFormat` does not cross.

### What blocks add once PNGs decode in the background

Ryzen 9 7950X, RTX 3070, Vulkan, other work running. A C program over SDL_GPU does the same copies as our loader; median of 25, two runs. The disk is not in it.

| | RGBA8 | BC7 blocks |
|---|---|---|
| Sky of 4096x2048: main thread | 27 to 33 ms | 7 to 9 ms |
| Picture of 1024x1024: main thread | 4.5 to 4.9 ms | 2.8 to 3.4 ms |
| Sky with mipmaps, on the GPU | 44.7 MB | 11.2 MB |
| One place of the driver game: sky and five signs | about 65 MB | about 31 MB with blocks for the sky, 17 MB for all six |

- **Half of the 27 to 33 ms is not the GPU's.** 16 to 18 ms go into a new `Vec` and the copy into it (`AssetLoader.poll`). A loader without that copy needs 11 to 14 ms, and then blocks save about 5.
- We did not measure whether blocks draw faster. A sky is mostly shown larger than it is, so it reads little memory for each pixel anyway.
- Nothing in this repository gains: its largest pictures are 1024x256 and have no mipmaps.

What it costs on disk, for the 105 pictures that the driver game ships (16 of them were JPEGs):

| | As stored | With LZ4 |
|---|---|---|
| All its pictures as PNG, as now | 36.9 MB | the same |
| More, for blocks of the nine skies | 100.7 MB | 32.0 MB |

LZ4 is also our guess for the download, as Steam packs what it sends.

### Formats, and what the GPU libraries do

- **BC7**, 8 bits a pixel, is on every desktop we support: Vulkan on PC and [Steam Deck](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/amd/vulkan/radv_physical_device.c), Direct3D 12, and Metal where the device says so. SDL_GPU has it. It passes 42 dB on game textures, where BC1, BC3 and ETC2 stay at 35 to 40 ([Pranckevičius, 2020](https://aras-p.info/blog/2020/12/08/Texture-Compression-in-2020/)). ASTC is for phones: our RTX 3070 refuses it, and SDL maps it to nothing on Direct3D 12.
- **Blocks can be sampled and not drawn to,** so the GPU cannot make their mipmaps. They have to be cooked.
- On Direct3D 12 the sides of the largest level must be multiples of 4, [unless the driver says otherwise](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_feature_data_d3d12_options8).
- **The SDL we pin, 3.4.22, uploads levels under 4x4 wrongly on Direct3D 12** ([issue 15348](https://github.com/libsdl-org/SDL/issues/15348)). `1dfc0c6b91` on `release-3.4.x` fixes it. No release has it yet.
- **It also has a fault that we have today.** On Vulkan it makes levels of height 0 for a picture that is not square, so its last levels are never filled: 1x1 for a sky of 4096x2048 (seen on the RTX 3070). `f169bac94d` on `release-3.4.x` fixes that ([issue 17002](https://github.com/libsdl-org/SDL/issues/17002)), and comes after the other.

### Other engines, and what developers fight with

- **Unity** compresses for each platform, and each texture can override it ([manual](https://docs.unity3d.com/2023.2/Documentation/Manual/texture-compression-formats.html)). **Unreal** compresses by default ([4.27](https://docs.unrealengine.com/4.27/en-US/RenderingAndGraphics/Textures/TextureCompressionSettings/)), and people with pixel art [find the switch by asking](https://answers.unrealengine.com/t/disabling-texture-compression-for-pixel-art-game/313417).
- **Godot** starts exact and changes a texture when it sees it used in 3D ([4.5](https://docs.godotengine.org/en/4.5/tutorials/assets_pipeline/importing_images.html)). **Bevy** says "you must review these for every texture you compress" ([CompressedImageSaver](https://docs.rs/bevy/latest/bevy/image/struct.CompressedImageSaver.html)).
- Complaints: [slow imports](https://github.com/godotengine/godot/issues/10059), [broken normal maps](https://github.com/godotengine/godot/issues/57981), ruined UI, [sides that are no multiple of 4](https://forum.unity.com/threads/why-dxtn-bcn-s3tc-compression-always-need-multiple-of-4-in-unity.1317480/), and streaming that [makes textures blurry](https://forums.unrealengine.com/t/texture-streaming-pool-over-budget/495712).

**We adopt** Godot's order: exact first, and blocks where the use is known. **We reject** settings for each platform, a menu of formats, and a default that can spoil a picture.

## Decision

`sausage build` makes BC7 blocks with all mipmaps for the pictures of §1, and puts them in the pack as **an asset of their own beside the PNG: `skies/dusk.png#bc7`**. Who loads the picture by name gets the blocks where they fit, and the PNG otherwise. The PNG stays the same bytes.

- **Rings:** the file's form and `load_picture` are in `packages/platform`, the encoder in `packages/cook` (both Ring 1), the upload in `packages/sdl3` (Ring 2). No new package and no new native library.
- **Module tier:** Core. The encoder never links into a game.
- **Reload tier:** assets. `sausage dev` has no blocks and swaps a picture in place, as before.

### 1. Which pictures get blocks

1. **By themselves:** the `panorama` of a `.look.toml`, and the first of `mesh.textures` in a blueprint or scene without a `surface` of its own, as the engine then uses it as color. Only if every pixel is opaque.
2. **Those that the author names,** also with alpha:

```toml
[assets.pictures]
blocks = ["imported/skies/**", "venue/signs/**"]   # smaller on the GPU, larger on disk, a little less exact
exact  = "venue/signs/small_print.png"             # never blocks. It wins over `blocks` and over rule 1
```

Patterns are those of `leave_out`, and one may be given as text. `exact = "**"` turns all blocks off. There is no choice of format, quality or platform.

**Never by a guess:** UI, icons, masks, normals, heights, IDs, cut-outs, tables of colors. Fonts and icon sheets are `Kind.Font` and cannot be named here. A picture that is loaded with `srgb` off always comes from its PNG, so numbers stay exact even under a pattern that is too wide.

A picture of either rule still gets none for one of these reasons:

| Reason | Rule |
|---|---|
| `Small` | Fewer than 16 384 pixels: blocks save less than 64 KiB |
| `Sides` | A side is no multiple of 4. The report names the nearest size that is. We do not resize: the game sees the size |
| `Large` | More pixels than Blood's PNG decoder takes (67 million) |
| `Poor` | **More than 2% of the 4x4 blocks of the largest level come back below 30 dB,** over red, green, blue and alpha |

`Poor` counts blocks because an average hides a bad corner. On 81 pictures of the driver game, with four modes, it catches one, four masks of noise in one file (99.7%). The next worst has 0.8%.

### 2. The companion

A head of 32 bytes, little-endian, then the levels from the largest to 1x1, each `16 * ceil(w/4) * ceil(h/4)` bytes:

| Offset | Field |
|---|---|
| 0, 4 | `"SGB1"`, and 1 for BC7 of sRGB colors |
| 8, 12, 16 | width, height, number of levels |
| 20 | version of the encoder |
| 24 | ~~`wyhash64`~~ `core.stable_hash` of the cooked PNG it was made from |

```blood
/// Refused unless every number is exactly right. The levels follow the head.
pub fn read_blocks(file: [u8]) -> Blocks fails { BlocksProblem }

/// A picture by its name: its blocks where they are the same picture, and the PNG otherwise.
pub fn load_picture(name: str, srgb: bool, mipmaps: bool) -> TextureId needs { Assets, Render } {
    let part = "${name}${BLOCKS_PART}"
    if srgb && mipmaps && Assets.has(part) {
        let id = Render.load_blocks(Assets.read(part))
        if id.valid() { return id }
    }
    Render.load_png(Assets.read(name), srgb, mipmaps)
}
```

**Why not inside the PNG,** behind `IEND` or in a chunk of its own: Blood's `image.decode` refuses any byte behind `IEND`. A chunk is legal, but then everybody who reads the PNG also reads and hashes ten times its size, a new encoder changes every PNG in a patch, and a PNG from outside can bring blocks that show something else. ADR 0017 promises the file's own bytes. The price of the companion is that `load_png(Assets.read(..))` never gets blocks: bytes have no name. A game changes that call to `load_picture`.

### 3. Loading

- **`look.load` and scopes use blocks by themselves.** `LoadReq` gets `blocks: bool`, which `AssetStore` sets for a picture with both flags on. The loader then reads the companion if there is one, and says so in `LoadReady.blocks`.
- **A GPU without BC7:** `Render.load_blocks` gives 0, which is no failure. The store asks for the PNG, and from then on for PNGs only.
- **No ABI change.** `load_blocks` has a default body that gives 0, so the guest and all probes stay as they are, and `GpuCaps` gets no field. The guest sends only a name to the runner, so `sausage dev` always gets the PNG.
- `platform.PixelFormat` gets `Bc7Srgb`. **`PixelFormat.is_srgb()` becomes the only test for sRGB.** Three places in `packages/render` compare with `.Rgba8Srgb` today (`renderer.blood`, `pass_ui.blood`, `pass_text.blood`), and would draw a block picture too dark, or take it for an atlas of distances. A fourth, in `look_checks.blood`, would word its message wrongly.
- `create_texture` takes all levels of `Bc7Srgb` in `data`, and `packages/sdl3/csrc/gpu.c` uploads each with its own size, at least 1. The texture is sampled only: a target, a read or a copy says `texture.bad_format`.
- **To check in SDL before this is built:** may another thread create, map and unmap a transfer buffer? Then the loader could write straight into it. With PNGs decoded in the background, a sky of 4096x2048 (32 MB) still stops the main thread for 20 to 35 ms. Of that, creating and mapping the buffer takes 6 to 14 ms, the copy out of the loader 3 to 17, the copy into the buffer about 3, freeing the pixels up to 3.5, and the texture 1.5 (RTX 3070, busy machine). Blocks are a quarter of the bytes and have the same steps.
- A service call `Gpu.can_sample(format)`, answered by `SDL_GPUTextureSupportsFormat`, says whether there is BC7.

### 4. In a pack (ADR 0089)

- **Kind `Blocks`, number 13.** `kind_of` knows it by `#bc7` behind the name of a picture, and `file_of` gives that picture, as for the parts of a model. Version 1 of the format has kinds 1 to 12, and no game has shipped with it, so 13 joins version 1.
- **Always in the same pack as the PNG,** as families are never split. For the same reason a higher mount that has `dusk.png`, or a tombstone for it, hides the old `dusk.png#bc7` below. The hash of the PNG in the head is the second check: `sausage build` and `sausage pack inspect` refuse a pair that does not match, and an `AssetStore` that has the list of files takes the PNG.
- **A bucket of its own,** `blocks/<folder>`, by the `bucket` that the writer has already. A new encoder leaves the PNGs where they are. Blocks of one size always take the same room, so without LZ4 one new sky moves nothing else: about 11 MB of the pack change.
- **LZ4 follows `compression`,** as for any other kind. It stays off by default.
- **`Assets.list` leaves blocks out, and so does `sim_digest`:** the PNG stands for both. Players with and without blocks can play together.
- **From a mod:** a `Blocks` entry of a `Community` pack is as if it were not there, and hides nothing. `sausage pack` makes none. A mod's PNG is what players see.

### 5. Cooking

- **`sausage dev`, `test` and `cook` never encode.** `sausage build` and `sausage run` do, so **`sausage run` is how an artist sees what ships**, in the real scene.
- Levels and refusals are kept in `.sausage/blocks/`, by the hash of the PNG and the encoder's version. A build removes what neither it nor the one before used.
- **Mipmaps: each level is a linear blit of the one before.** Pixel `x` is sampled at `(x + 0.5) * w / w2 - 0.5`, the same for `y`, clamped at the edges, in linear light, alpha as it is. At even sizes that is the average of four pixels. The RTX 3070 does the same: within 1 of 255 at even sizes, and within 5 at odd ones (1680x680 and 1740x300).
- **The encoder** is a port of `bc7enc.cpp` ([bc7enc_rdo](https://github.com/richgel999/bc7enc_rdo), MIT or public domain) to Blood: modes 6, 1, 5 and 7, with fixed parameters and a fixed revision, a row of blocks for each task of `std.tasks`. **All four before any player gets blocks:** mode 6 alone puts wrong colors on edges. One logo has 5.2% bad blocks with it, and 0.1% with four modes.
- **The same input gives the same bytes on every machine:** only `+ - * /`, `sqrt` and conversions on `f32`, no fused multiply-add, tables for the sRGB curve, and a rule for ties. Golden hashes check it on each platform.
- **The encoder's output changes only when a gain in quality is worth a new download of all blocks,** and the release notes say so.
- **Targets** on the machine above, for the nine skies: 5 s the first time, 0.5 s after an edit of one, 50 ms with none. A Blood trial of mode 6 took 40 ms for the largest level of a sky on 16 threads, as fast as the C++. `bc7enc` with four modes takes 1.3 s for all nine. Four modes in Blood are not written, so the 5 s are an estimate.

### 6. Diagnostics and inspection

| Code | When | What happens |
|---|---|---|
| `pictures.unused_pattern` | A pattern matches no picture. With `did_you_mean` | The build fails, as for `leave_out` |
| `pictures.no_blocks` | A picture that the author named gets none | A warning with the reason, and for `Sides` the size to use |
| `picture.bad_blocks` | A companion is there and wrong | The PNG is used. The batch's `diagnostics` or the log tells it, never `last_error`, as an app ends on that |

- `sausage build` adds a line: `pictures: 9 with blocks (+100.7 MB), 96 exact; worst: jackpot_dusk.png 0.0% bad blocks`. It names the three worst.
- **`sausage pictures [--json]`** lists each picture: size, blocks or the reason, bad blocks, the largest error of alpha, how many pixels cross half alpha, bytes on disk and on the GPU. `--compare sign.png -o out.png` puts PNG, blocks, the difference and the worst block side by side.
- **The state file of `sausage dev`** names exact pictures of 1 MB or more on the GPU that were loaded with both flags on, with the line for `sausage.toml`. It says that blocks are possible, not that they will look good.
- `render.Session.describe` counts block textures, and `StoreView` their real size.

### 7. No streaming of mipmaps

Scopes load and free by place already. Streaming needs feedback on what is seen, a budget and partly loaded textures, and is best known for blurry ones. Unity has it off by default ([manual](https://docs.unity3d.com/2023.2/Documentation/Manual/TextureStreaming.html)). Look at it again when one scene holds over 1 GB of blocks.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | The pin in `tools/build_deps.ts` at `f169bac94d` or later on `release-3.4.x`; `Bc7Srgb`, `is_srgb`, `can_sample`, `load_blocks` and `read_blocks` in `platform`, `gpu`, `render`, `sdl3/csrc/gpu.c` | — | Known blocks of 4x4, 12x4, 1680x680 and 4096x2048 draw their known colors at every level. The same picture looks the same with and without blocks on a mesh, a UI quad, a UI effect and an icon in text. A head changed at any bit up to the levels, or a file cut anywhere, is refused. With BC7 off, 0 and no `last_error`. `SAUSAGE_API_VERSION` is the same. Compat check `picture-blocks`, one for each driver | deferred |
| 2 | Mipmaps, a decoder of all 8 modes, and mode 6, in `packages/cook/src/bc7*.blood` | — | Mipmaps within 5 of 255 of the GPU's for 1680x680, 1740x300 and 1024x1024. The decoder agrees with `bc7decomp` on golden blocks. One golden hash for 1 and 16 threads and on each platform | deferred |
| 3 | Modes 1, 5 and 7, and the choice between them | 2 | Within 0.5 dB of `bc7enc` for a sky, a sign with alpha, a gradient and an icon, over four channels. The times of §5, with decoding and mipmaps | deferred |
| 4 | Kind 13, `#bc7` in `kind_of` and `file_of`, `load_picture`, `LoadReq.blocks`, the store and `look.load`, with a companion made by hand | 1, ADR 0089 slices 1 and 2 | From one pack: blocks with both flags on, the PNG for each other pair of flags. A PNG or tombstone in a higher mount hides the companion. A wrong hash, a wrong head and a GPU without BC7 give the PNG. `list` and `sim_digest` are the same with and without. A `Community` companion is ignored (with ADR 0089, slice 3, whichever comes later) | deferred |
| 5 | `[assets.pictures]`, the rules of §1, `.sausage/blocks/`, the build | 3, 4 | A shipped fixture draws a sky from blocks, and UI and a mask pixel for pixel as before. An unchanged build encodes nothing and an edit encodes one. A pack without its blocks has the same PNG chunks. `exact` wins. Each reason and both `pictures.*` codes | deferred |
| 6 | `sausage pictures`, the state file, sizes in the views | 5 | JSON golden. `--compare` shows the worst block of a made picture. `StoreView` equals the bytes uploaded | deferred |

Players get blocks with slice 5, and not before. **The new pin of SDL is worth doing now, also without this ADR,** as it repairs the last mipmaps of pictures that are not square.

The Blood code above, the rule of §1, the arithmetic of the mipmaps and a trial of mode 6 were compiled and tested in a scratch package outside the repository. They are not kept.

## Alternatives considered

- **Do nothing but decode in the background.** Takes the largest part of the stall away and costs no disk. That is why question 1 recommends to wait.
- **Blocks for every picture with mipmaps.** The first draft. It would have taken the driver game's logos and icons: with four modes, 20 pixels of one icon still cross half alpha.
- **Blocks alone, without the PNG.** Saves 23 MB for the skies. Then an old GPU, a load with other flags and a mod each need a rule of their own.
- **`bc7enc` or ISPC through FFI.** Faster by a known amount, and no port. But it needs a Ring 2 package that `cli` links, a build for each platform, and for ISPC another compiler. If slice 3 misses its times, `bc7enc.cpp` in a dev-only Ring 2 package is the way back. The file stays the same.
- **BC1 for opaque pictures.** Half the memory again, with bands in skies.
- **[Basis Universal](https://github.com/BinomialLLC/basis_universal), KTX2, DDS.** One file for every GPU, at the price of a C++ transcoder in each game. We have one format.

## Limits & risks

- **Pre-mortem, nobody uses it.** A game keeps calling `load_png` with bytes, and ships 100 MB for nothing. The build tells the bytes, but nothing checks that they are used. `load_picture` has to be the call that the guide and the templates show.
- **Pre-mortem, a difference found late.** `dev` shows exact pixels and players see blocks. Only what somebody named, or an opaque sky or mesh, can differ. `sausage run` and `--compare` show it.
- **Read, not run:** Direct3D 12, Metal, the Steam Deck, and SDL after `f169bac94d`.
- **The 2% and the 30 dB** come from the pictures of one game.
- **Dark rims on cut-outs** come from averaging hidden pixels into the edge, with or without blocks. That is a question of its own.
- **Thin sources:** Unreal's page and the Unity forum refuse automated readers, so we know them from search results.
- Not here: normal maps (BC5, when the engine has tangents), masks and other pictures with `srgb` off, HDR (BC6H), arrays and cubes, phones.
