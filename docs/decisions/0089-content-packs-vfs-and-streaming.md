# ADR 0089: Content Packs (`.patty`), Layered VFS, Modding, and Optional Delivery

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0017](0017-asset-files.md), [ADR 0027](0027-scoped-assets-and-transitions.md), [ADR 0028](0028-save-data-and-storage-paths.md), [ADR 0054](0054-compatibility-matrix.md), [ADR 0064](0064-asset-presence-shared-shader-parts-and-shipped-assets.md), [ADR 0068](0068-steamworks-shim.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0079](0079-netcode.md), [ADR 0081](0081-blueprints-and-scenes.md), [ADR 0086](0086-online-play-under-sausage-dev.md)
- **Amends:** [ADR 0017](0017-asset-files.md) (Decision 2: external pack default + `--single-file`), [ADR 0027](0027-scoped-assets-and-transitions.md) (`AssetLoader` pack handles & `Waiting` state), [ADR 0028](0028-save-data-and-storage-paths.md) (durable `content` / `mods` user directory), [ADR 0064](0064-asset-presence-shared-shader-parts-and-shipped-assets.md) (`leave_out` as shorthand for `install = "exclude"`), [ADR 0074](0074-core-and-optional-modules.md) (new optional `packages/content` + dev-only `packages/content_dev`), [ADR 0079](0079-netcode.md) (`WIRE_VERSION` bump for content compatibility)
- **Amended by:** [ADR 0099](0099-one-reader-of-packs.md) (the reader in C, what C is told of a pack, and the worker of slice 4), [ADR 0110](0110-metal-shaders-by-default.md) (shaders do not count for the simulation)

---

## Context

Sausage cooks source art, shaders, audio, blueprints, and scenes into content-addressed blobs under `.sausage/assets/` ([ADR 0017](0017-asset-files.md), [ADR 0081](0081-blueprints-and-scenes.md)), manages GPU/audio residency by explicit scopes with background loading ([ADR 0027](0027-scoped-assets-and-transitions.md)), and strips unused assets from ship builds via `[assets] leave_out` with static checks ([ADR 0064](0064-asset-presence-shared-shader-parts-and-shipped-assets.md)).

For shipping, `sausage build` currently concatenates every kept asset onto the tail of the executable with a JSON index (`SSGPACK1`, `packages/assets/src/pack.blood`). That works for small prototypes and proofs, but hits hard walls for shipped games:

1. **OS code signing and notarization.** Apple TN2206 forbids appending data to Mach-O binaries; assets must live inside `.app/Contents/Resources/`, and adding/modifying files inside a signed bundle invalidates the signature. Windows Authenticode writes its certificate table after EOF (breaking tail footers), `strip` removes appended payloads, and multi-gigabyte executables slow launch scanning.
2. **Delta patching (SteamPipe and storefronts).** Coupling code and assets in one file forces code-only updates to churn a huge binary. Even in an external archive, shifting byte offsets across 1 MiB SteamPipe chunks causes small edits to rewrite nearly half the archive (verified by simulation: 4 KiB-aligned dense packing changes a median 47% of 1 MiB chunks on a single-asset edit, whereas 1 MiB folder buckets drop median delta to 0.3–0.4%).
3. **No layering, optional packs, DLC, or mods.** `assets.Library` holds one flat `Vec<File>` from one `Place`, resolves paths linearly (`find_index`), re-opens the file handle on every read (`pack.blood`, `sdl3/csrc/loader.c`), cannot enumerate virtual paths (`list`), and cannot mount multiple packs safely.
4. **No identity or hostile-input boundary.** `wyhash64` is non-cryptographic (a same-length collision against an existing asset can be forged in ~0.14 s), yet the audio mixer (`packages/audio/csrc/mixer.c`) deduplicates sounds by `(wyhash, size)`. Any untrusted pack or mod also requires strict container bounds and safe image/audio validation before reaching C decoders (`SDL_LoadPNG_IO`, `stb_vorbis`).
5. **No partial-install / optional-delivery contract.** `platform.Assets.has(name)` conflates *"unknown"*, *"unowned DLC"*, and *"not yet downloaded"*.

### Scope of This ADR vs. Follow-Up ADRs

This ADR specifies the **immutable `.patty` v1 format**, **declarative pack partitioning and authenticated boot catalog**, **versioned immutable VFS mount generations**, **cooked data-only modding and multiplayer compatibility**, and **store-neutral optional delivery (`packages/content` + Steam DLC/Workshop)**.

To keep every slice small, sound, and independently verifiable, five adjacent capabilities are **explicitly deferred to dedicated ADRs** (though `.patty` v1 is designed to remain forward-compatible with all of them):

- **Live in-place GPU/audio handle upgrade** (proxy-to-HD hot-swap while a scene is active): requires `replace_*` on Ring 1 `platform.Render`/`platform.Audio`, unshared per-origin handles, an `Upgrading` state in `AssetStore`, atomic model-family swaps for `Kept` sets, worker-side mipmap generation, and `sausage dev` cooperation. In ADR 0089, newly installed/mounted packs take effect on the **next scope entry or scene reload**.
- **Disk-paged OGG audio streaming:** `packages/audio` currently compiles `stb_vorbis` without file/push APIs, holds `bank->guard` during stream refills, and embeds full compressed OGG sources in portable takes. File-backed paging requires a dedicated seekable-source and lock-free prefetch ADR.
- **HTTP/CDN sparse block streaming (`HttpContent`):** requires dedicated network I/O threads (separate from the 2-thread SDL decode pool), durable installed storage (separate from disposable `StoragePaths.cache`), sparse-vs-pinned residency states, RFC 9110 Range validation, and audited TLS/crypto.
- **GPU-native cooked textures and mip streaming (BC7/ASTC):** requires `platform.Gpu` format/capability discovery, per-level upload contracts, and fallback formats.
- **Structural mod composition / blueprint patching and Tier-2 script mods:** ADR 0081 flattens `.bp.toml` and `.scene.toml` at cook time; structural patching requires a dedicated SDK-backed recook/composition ADR, and script mods await `packages/script`.

---

## Decision

Introduce a unified content system built on **`.patty`** binary archives (4-byte magic `"PATY"`), **one immutable versioned VFS generation** per tick/frame boundary, **host-assigned trust classes**, **cooked data-only mods**, and an optional Ring 1 **`packages/content`** delivery module.

All Blood code and API identifiers use plain English (`assets.Pack`, `assets.Vfs`, `assets.Generation`, `content.Delivery`); `.patty` is the single on-disk container format for every pack type (boot, base, optional/DLC, locale, HD, official patch, and community mod).

---

### 1. The `.patty` v1 Container Format (Magic `"PATY"`)

A `.patty` file is an immutable, little-endian, read-only binary archive. Writing is a two-step local operation (write 64-byte placeholder header, write payloads and TOC, seek to offset 0 to finalize header, then compute the external `pack_digest`).

#### 1.1 Fixed 64-Byte Header (Offset `0..64`)

| Offset | Size | Field | Rule |
| --- | --- | --- | --- |
| `0` | 4 | `magic` | `"PATY"` (`0x59544150` LE) |
| `4` | 2 | `format_version` | ~~`1`~~ `2` (readers reject any other value with `pack.unsupported_version`). See [the hash of a pack](#the-hash-of-a-pack-2026-12-28). |
| `6` | 2 | `header_flags` | bit 0: `TOC_COMPRESSED`. **All other bits MUST be 0** (unknown bits rejected with `pack.bad_header`). |
| `8` | 4 | `block_size` | `65536` (64 KiB fixed in v1; any other value rejected) |
| `12` | 1 | `toc_codec` | `0 = None`, `1 = Lz4`, `2 = Deflate` (raw RFC 1951). If `TOC_COMPRESSED == 0`, MUST be `0`. |
| `13` | 3 | `reserved0` | MUST be `[0, 0, 0]` |
| `16` | 8 | `toc_offset` | Byte offset relative to Header byte 0; MUST be `>= 64`, 4096-aligned when payload exists, and `toc_offset + toc_stored_len <= pack_len` (checked without overflow). |
| `24` | 8 | `toc_stored_len` | Stored TOC bytes on disk; MUST be `>= 48` (if uncompressed) and `<= 64 MiB`. |
| `32` | 8 | `toc_uncomp_len` | Decoded TOC bytes; MUST be `>= 48` and `<= 64 MiB`. If `toc_codec == 0`, MUST equal `toc_stored_len`. |
| `40` | 4 | `toc_crc32c` | CRC32C (Castagnoli) over the stored TOC bytes `toc_offset .. toc_offset + toc_stored_len`. |
| `44` | 20 | `reserved1` | MUST be all zeros in v1. |

#### 1.2 Acyclic Pack Identity (`pack_digest`)

**No `.patty` file embeds its own digest or UUID.** Instead, external pack identity is defined acyclically as:

```text
pack_digest = SHA-256("PATY1\0" || Header[0..64] || StoredTOC[0..toc_stored_len])
```

Because every chunk record in the TOC contains the full `stored_sha256` of its stored payload bytes, `pack_digest` transitively authenticates the header, TOC metadata, every entry, every chunk offset/codec, and every payload byte—without circularity. `pack_digest` lives strictly *outside* the pack (in the boot Master Catalog, build report, or external manifest).

#### 1.3 Binary TOC Grammar (Uncompressed Bytes `0..toc_uncomp_len`)

**TOC Preamble (48 bytes, fixed LE):**

| Offset | Size | Field | Rule |
| --- | --- | --- | --- |
| `0` | 4 | `toc_magic` | `"PTOC"` |
| `4` | 4 | `toc_version` | `1` |
| `8` | 4 | `meta_off` | Offset within decoded TOC (`>= 48`) |
| `12` | 4 | `meta_len` | Canonical UTF-8 JSON bytes of `PackMeta` (`<= 1 MiB`) |
| `16` | 4 | `entries_off` | 8-byte aligned offset within decoded TOC |
| `20` | 4 | `entry_count` | `<= 1_000_000` |
| `24` | 4 | `chunks_off` | 8-byte aligned offset within decoded TOC |
| `28` | 4 | `chunk_count` | `<= 4_000_000` |
| `32` | 4 | `strings_off` | Offset within decoded TOC |
| `36` | 4 | `strings_len` | Byte length of UTF-8 String Pool |
| `40` | 8 | `reserved` | MUST be `0` |

All four sections (`meta`, `entries`, `chunks`, `strings`) MUST be disjoint, ordered within `48 .. toc_uncomp_len`, and exact-bounded using checked arithmetic before allocation.

**Entry Record (80 bytes, 8-byte aligned, all `u64` fields aligned to 8):**

| Offset | Size | Field | Rule |
| --- | --- | --- | --- |
| `0` | 8 | `path_hash` | ~~`wyhash64`~~ `XXH64(canonical_name_utf8, seed=0)` |
| `8` | 8 | `uncomp_size` | Total uncompressed bytes (`0` for empty file or tombstone) |
| `16` | 8 | ~~`wyhash64`~~ `xxh64` | `XXH64(uncompressed_bytes, seed=0)` (`0` for tombstone) |
| `24` | 32 | `uncomp_sha256` | `SHA-256(uncompressed_bytes)` (all zero for tombstone) |
| `56` | 4 | `name_off` | Offset into String Pool |
| `60` | 4 | `name_len` | Byte length (`1..=512`) |
| `64` | 4 | `chunk_first` | First index into Chunk Table (`0` if `chunk_count == 0`) |
| `68` | 4 | `chunk_count` | `0` for empty file/tombstone; otherwise `ceil(uncomp_size / 65536)` |
| `72` | 1 | `wire_kind` | Stable wire enum (never Blood discriminant order): `1=Texture, 2=Mesh, 3=Surface, 4=Sound, 5=Rig, 6=Font, 7=Data, 8=Anim, 9=Sockets, 10=Blueprint, 11=Scene, 12=Scope`. `0` and unknown values rejected. |
| `73` | 1 | `entry_flags` | bit 0: `TOMBSTONE` (whiteout). All other bits MUST be `0`. (No self-declared trust or simulation flags.) |
| `74` | 6 | `reserved` | MUST be `[0; 6]` |

- **Logical Entry Table ordering:** Strictly sorted ascending by `(path_hash, canonical_name_utf8)`. Readers validate strict monotonic order on open and reject duplicate canonical names (and case-insensitive collisions on ASCII paths).
- **Zero-length vs. Tombstone:** An empty file has `uncomp_size == 0`, `chunk_count == 0`, `TOMBSTONE == 0`, and `uncomp_sha256 == SHA-256("")`. A tombstone has `uncomp_size == 0`, `chunk_count == 0`, `TOMBSTONE == 1`, and `uncomp_sha256 == [0; 32]`.

**Chunk Record (56 bytes, 8-byte aligned, fixed size always):**

| Offset | Size | Field | Rule |
| --- | --- | --- | --- |
| `0` | 8 | `file_offset` | Byte offset relative to Header byte 0 (`>= 64`, `< toc_offset`) |
| `8` | 4 | `stored_size` | Stored bytes on disk (`1..=65536` for `None`; bounded `1..=lz4_max_bound(65536)` for `Lz4`) |
| `12` | 4 | `uncomp_size` | Decoded bytes (`1..=65536`); **every non-final chunk of an entry MUST have `uncomp_size == 65536`**, and the sum across `chunk_first .. chunk_first + chunk_count` MUST equal `entry.uncomp_size`. |
| `16` | 4 | `stored_crc32c` | CRC32C of the stored chunk bytes |
| `20` | 1 | `codec` | `0 = None`, `1 = Lz4` (raw block). `2 = Deflate` is TOC-only (forbidden on payload chunks so `sdl3/csrc/loader.c` needs only LZ4). `3 = Zstd` reserved. |
| `21` | 3 | `reserved` | MUST be `[0, 0, 0]` |
| `24` | 32 | `stored_sha256` | `SHA-256` of the **stored** chunk bytes—verified **before** decoding untrusted packs! |

- **Deduplication & Overlap Invariant:** Deduplication is whole-blob within a pack: two entries with identical `(uncomp_sha256, uncomp_size)` MAY share the exact same `(chunk_first, chunk_count)` slice (using the same physical chunks). Partial chunk-slice overlaps or overlapping physical byte ranges between distinct chunks are rejected on open.
- **O(1) range math:** Because every non-final chunk is exactly `65536` bytes, reading `offset .. offset + len` maps directly to `chunk_first + (offset / 65536)`.

#### 1.4 Payload Layout, Compression, and Delta Patching

Measurements on this repository's 145 compressible source assets and 4,000-asset SteamPipe simulations establish three physical layout rules:

1. **Folder buckets on 1 MiB boundaries (default for external packs):** Physical payloads are grouped by directory bucket (default: first path segment, e.g. `arenas/`, `ui/`, `sfx/`, configurable via `bucket_depth` in `sausage.toml`) and sorted deterministically by canonical name within each bucket. Each bucket starts on a **1 MiB (`1_048_576`) boundary**. Editing or adding an asset inside one bucket shifts only that bucket's trailing bytes—reducing median 1 MiB SteamPipe chunk churn from ~47% to <1% at ~12–20% padding overhead (which SteamPipe compresses away in transit).
2. **Pack small files tightly inside their bucket:** Aligning every tiny file to 4 KiB bloats small-asset repos by ~60%. Within a bucket, blobs `< 64 KiB` are packed on **64-byte boundaries**; blobs `>= 64 KiB` start on **4096-byte boundaries** (DMA/NVMe friendly).
3. **Uncompressed by default (`compression = "none"`), opt-in `lz4` only where it pays:** Valve recommends leaving game packs uncompressed so SteamPipe can compress and deduplicate cleanly. When a game opts into `compression = "lz4"` (for smaller local disk footprint), incompressible kinds (`.ogg`, `.png`, `.jpg`) ALWAYS use `None`, and compressible chunks use `Lz4` only if compression saves at least **4 KiB** (or `>= 10%` for blobs `< 40 KiB`), preventing CPU waste and page bloat.
4. **No build/version churn in non-boot packs:** `PackMeta` for non-boot official packs contains ONLY content-derived fields (`id`, `kind_versions`, `patches_target`, `depends`, `load_after`, `conflicts`)—NEVER `build_id` or `game_version`. Code-only updates leave untouched `.patty` files **bit-for-bit identical**.

#### 1.5 Toolchain Reuse & Crypto Posture

- **Reuse Blood 0.0.19 packages:** Use Blood's first-party `lz4` and `semver` packages, `std.compress.deflate` (TOC only), `std.hash.crc32c`, and `std.crypto.sha256` in Ring 1 (zero FFI in `packages/assets`, `packages/cook`, `packages/cli`). Mirror only the tiny raw LZ4 block decoder and CRC32C in `packages/sdl3/csrc/loader.c`, cross-checked against Blood by golden test vectors.
- **Crypto audit note:** Blood 0.0.19's package guide notes that `std.crypto` is pre-alpha and unaudited. SHA-256 is appropriate for content addressing, deduplication, and corruption/mismatch detection against known catalogs; any future cryptographic signature verification (e.g., Ed25519 over remote catalogs against active network attackers) MUST wait for either an audited Ring 2 verifier (e.g. Monocypher/libsodium) or an audited Blood crypto release. Consequently, no signature trailer is defined in `.patty` v1.

#### 1.6 Ship Layouts, Discovery, and `--single-file`

- **Default ship layout (`layout = "packs"`):**
  - `sausage build` generates a 16-byte `build_id` before compiling `app/`, embeds `(game_id, build_id, layout_mode)` into the executable, and atomically stages `<out>.next/` before swapping into place.
  - Linux / Windows: `<out_dir>/<name>[.exe]` + `<out_dir>/<name>.packs/` (binary-named directory so multiple `-o` binaries in `build/` never collide!) containing `boot.patty`, `base.patty`, and any other `required` packs.
  - macOS: `<Name>.app/Contents/MacOS/<name>` + `<Name>.app/Contents/Resources/packs/*.patty` (notarization-safe; immutable).
  - Mutable downloaded optional packs, patches, and user mods **NEVER** live inside macOS `Contents/Resources/` or the immutable install directory. Extend [ADR 0028](0028-save-data-and-storage-paths.md) `StoragePaths` with a **durable, non-cloud-synced `content` path** (`<user_data>/<org>/<game>/content/{packs,mods}`), separate from cloud-synced `save` and disposable `cache`.
- **Single-file layout (`layout = "single-file"` or `sausage build --single-file`):**
  - Explicitly documented as **unsigned-only** (not compatible with macOS notarization or Windows Authenticode, which appends its signature table after EOF). `strip` MUST run before packing.
  - The embedded `boot.patty` header starts on a **4096-byte boundary** inside the executable, followed by a 32-byte footer: `[patty_start_offset: u64, patty_total_len: u64, header_crc32c: u32, reserved: u32, magic: "PATYTAIL"]`, where `patty_start_offset + patty_total_len + 32 == exe_size`.
  - Only valid when all shipped assets fit in one pack (refuses builds declaring independently delivered optional packs unless `--bundle-optional` is passed).
- **Executable path & discovery priority:**
  - Replace `/proc/self/exe` in `assets.own_path()` with `std.sys.Process.self_path()` (resolving symlinks so sibling path lookup works on Linux, macOS, and Windows).
  - **Embedded wins over external:** A `--single-file` binary ALWAYS reads its embedded `PATYTAIL` first and refuses hijacking by a stray adjacent `packs/` directory. An external-pack binary reads its bound `<name>.packs/boot.patty` (or `../Resources/packs/boot.patty` on macOS) and verifies `catalog.game_id == binary.game_id && catalog.build_id == binary.build_id` before mounting anything else (`content.build_mismatch`). A pack of another build stops the start too, unless it is optional: [then it is left out](#an-optional-pack-of-another-build).

---

### 2. Declarative Pack Partitioning & Authenticated Boot Catalog

Extend `sausage.toml` with `[content]`, keeping `[assets] leave_out` ([ADR 0064](0064-asset-presence-shared-shader-parts-and-shipped-assets.md)) accepted as Postel shorthand for an `install = "exclude"` pack:

```toml
[project]
name = "my_game"
version = "1.0.0"             # SemVer; required once packs/mods are declared

[content]
layout = "packs"              # "packs" (default) | "single-file"
compression = "none"          # "none" (default, SteamPipe optimal) | "lz4"
bucket_align = 1048576        # 1 MiB folder buckets (0 disables for single-file)
cosmetic_only = ["textures/**", "sfx/**", "themes/**"] # trusted multiplayer policy

[content.mods]
enabled = true
allow_add = ["arenas/*.scene.toml", "props/**"]
allow_override = ["textures/**", "sfx/**"]
protect = ["ui/mod_menu/**", "fonts/ui.font.toml"]

[content.packs.boot]
install = "boot"              # mandatory bootstrap pack + Master Catalog
include = ["ui/**", "fonts/**", "shaders/**", "boot.scope.toml"]

[content.packs.arena_frost]
install = "optional"
depends = ["base"]
include = ["arenas/frost/**"]

[content.packs.dev_only]
install = "exclude"           # equivalent to [assets] leave_out
include = ["lab/**"]

[content.packs.base]
install = "required"
fallback = true               # catches all remaining cooked source files
```

Storefront mappings live in their own module section per [ADR 0074](0074-core-and-optional-modules.md), never inside `[content]`:

```toml
[steam.packs]
arena_frost = { dlc_app_id = 2401100 }
```

#### Partitioning & Verification Rules

1. **One `install` mode per pack:** `"boot"` (exactly one), `"required"`, `"optional"`, `"exclude"`, or `"patch"` (with `patches = "<target_pack_id>"`). No contradictory boolean combinations.
2. **Source-file family atomicity (`file_of`):** All cooked outputs derived from one source file (`hero.glb`, `hero.glb#Post`, `hero.glb#anim`, `hero.glb#sockets`, `hero.glb#scene`) are assigned as **one atomic unit** to the same pack, matching `packages/assets/src/ship.blood`.
3. **Three deterministic assignment passes (zero silent overlap):**
   - Pass 1: `install = "exclude"` patterns claim excluded source families.
   - Pass 2: All named non-fallback packs (`boot`, named `required`, `optional`) evaluate their `include` patterns. **If two packs claim the same source family, `sausage build` fails (`pack.overlap`)** naming both packs and the asset.
   - Pass 3: Exactly one `fallback = true` pack (`base`) receives all unclaimed source families.
   - Any `include` pattern matching zero cooked source families fails the build (`pack.unused_pattern`, with `did_you_mean`).
4. **Cook `.scope.toml` (`Kind.Scope`):** Add `Kind.Scope` (`wire_kind = 12`) to `packages/assets/src/kinds.blood` and `packages/cook` so `.scope.toml` files are cooked, Postel-validated, partitioned, and included in dependency closure.
5. **Typed dependency closure + quoted-string lint:**
   - Cooked typed assets (`.scope.toml`, `.bp.toml`, `.scene.toml`, `.rig.toml`, `.look.toml`, `.sfx.toml`, `.vfx.toml`) emit explicit asset reference lists during cook. `sausage build` checks transitive closure: every entry in pack `P` may reference only assets in `{P} ∪ boot ∪ required ∪ P.depends` (failing with `build.cross_pack_ref`).
   - Shipped Blood code retains ADR 0064's heuristic quoted-string lint (explicitly keeping ADR 0064's documented lack of flow analysis) against `exclude` and `optional` packs unless guarded by `has("...")` or an explicit `#[allow_optional_asset]` / `optional_refs` manifest list.
6. **Authenticated Master Catalog (reserved `__sausage/catalog.json` inside `boot.patty`):**
   - Stored in a reserved internal path (`__sausage/` is illegal in `plain_name` and can never be shadowed by any mount) and read directly from `boot.patty` before mounting anything else.
   - Contains: `game_id`, `game_version`, `build_id`, `kind_versions`, `cosmetic_only`, `mod_policy`, and the list of every shipped non-boot pack with `{ id, install, patches, depends, total_bytes, pack_digest, optional_assets }`.
   - `boot.patty` does **not** list its own digest; it is bound to the executable by `(game_id, build_id)`.

---

### 3. Immutable Mount Generations, Ring Ownership, and `platform.Assets`

#### 3.1 Single Authoritative Coordinator & Immutable `VfsGeneration`

To eliminate all use-after-close, torn-read, and stale-completion hazards across threads:

- **One mount owner:** The application (`app/`) or steady host (`runner`) owns one `VfsCoordinator`. Every mount/unmount change is staged, validated, and published atomically as a **new immutable `VfsGeneration` (`gen_id: u64`)** strictly at a clean tick/frame boundary (never mid-tick).
- **Mount precedence (highest priority wins):**
  1. Active `Community` mods (DAG-sorted; later topological node has higher precedence; constrained by game `mod_policy`)
  2. Official pack stack, where each official patch pack (`patches = X`) mounts **immediately above its target pack `X`** (so a `base` patch never masks an `hd_textures` override):
     - Optional / HD / Locale / DLC packs (deterministic order declared in catalog)
     - `base` (+ patches targeting `base`)
     - `boot` (lowest; protected catalog read directly, never through VFS)
  - **In `sausage dev --mods <dir>`:** The live `.sausage/assets/` cooked folder replaces the **official base layers below mods** (filtered if `--simulate-missing <pack>` is active), so mod overrides are genuinely visible during live development.
- **Ring 1 index, Ring 2 refcounted file table:**
  - Ring 1 `VfsGeneration` holds the merged O(1) lookup table (`path_hash -> (mount_id, entry_idx)`) with exact canonical string verification on collision.
  - Ring 2 `sdl3.Loader` does **not** maintain a second name index. It holds a mutex-protected refcounted table of open pack files keyed by `mount_id`, using **thread-safe positional I/O** (`pread` on POSIX; `ReadFile` with explicit `OVERLAPPED` offset and `FILE_SHARE_READ | FILE_SHARE_DELETE` on Windows—never sharing one `SDL_IOStream` across threads).
  - When `enqueue` runs, Ring 1 resolves the asset against the current `gen_id`, passes `(gen_id, mount_id, chunk_descriptors, decode_flags)` to Ring 2, and increments `mount_id`'s refcount. Unmounting a generation decrements its refcount; OS file handles close only once all in-flight worker reads drain.
  - Completions carrying `gen_id != current_gen_id` are tagged stale and discarded by `AssetStore` so late reads never overwrite newer content.
  - Linear `std.os.Fd` handles in Blood Ring 1 sync sessions use `std.hot.try_box_new` (or direct linear ownership without boxing) so handle lifetimes stay compiler-checked.

#### 3.2 `platform.Assets` Service & Dev ABI Revision (`SAUSAGE_API_VERSION` 36)

Extend `platform.Assets` with **default method bodies** on new methods so existing mock/probe layers remain source-compatible, and bump `SAUSAGE_API_VERSION` from **35 → 36** in `packages/guest/csrc/sausage_api.h`, `guest.c`, `guest/src/layers.blood`, and `runner/src/exports.blood` (marshaling lists/ranges through caller-owned bounded buffers—zero Blood `Vec` across C ABI):

```blood
@derive(Copy, Eq, std.Json)
pub enum AssetAvailability {
    Resident                // Locally readable right now
    Unavailable             // Known in catalog, owning pack not yet Resident
    Missing                 // Unknown or tombstoned
}

@derive(std.Json)
pub struct AssetStat {
    pub availability: AssetAvailability = .Missing
    pub size: u64 = 0u64    // Valid iff Resident (0 is a legitimate empty file!)
    pub pack_id: str = ""   // Owning mount/pack id when known
    pub generation: u64 = 0u64
}

@derive(Copy, Eq, std.Json)
pub enum AssetError {
    BadName, Missing, Unavailable, Corrupt, OutOfRange, IoError
}

pub service Assets {
    // Existing (exact semantics preserved):
    fn read(name: str) -> Vec<u8>
    /// True iff stat(name).availability == .Resident (readable right now).
    fn has(name: str) -> bool

    // New (default bodies keep existing mocks compiling):
    fn stat(name: str) -> AssetStat
    /// Unambiguous fallible read (used by assets.SyncLoader instead of stand-in comparison).
    fn try_read(name: str) -> Result<Vec<u8>, AssetError>
    /// Byte-range read across only overlapping 64 KiB chunks. Returns 0 ONLY at exact EOF.
    fn read_range(name: str, offset: u64, mut out: [u8]) -> Result<u64, AssetError>
    /// Deduplicated, sorted canonical names of active Resident assets matching `pattern`.
    /// Tombstoned and Unavailable entries are excluded.
    fn list(pattern: str) -> Vec<str>
}
```

- **Zero-allocation fast path:** Add `is_canonical(name: view str) -> bool` so canonical lookups (`has`, `stat`, `AssetStore` handle lookup) hash the borrowed slice directly with **zero heap allocations** (verified by `@budget(max_heap_allocs: 0)` private test wrappers on canonical lookup, mounted miss, and idle polling). Normalization via `plain_name` runs only on non-canonical paths.
- **Dev reload subscriptions:** The runner tracks `list(pattern)` queries alongside `has(name)` so adding, removing, or overriding a matching asset in `sausage dev` triggers `on_reload`.
- **Hostile-input memory budgets in `sdl3/csrc/loader.c`:** Reserve estimated output bytes (including `width * height * 4` decoded RGBA pixels, bounded by `check_png` headers) **before** dispatching a worker read so two concurrent workers cannot overshoot `MAX_READY_BYTES`.

---

### 4. Cooked Data-Only Modding & Multiplayer Compatibility

#### 4.1 Cooked-Only Runtime & Trust-Enforced Permissions

- **Shipped games mount ONLY cooked `.patty` files** (preserving Architecture P2 and never linking `packages/cook` into `app/`). Mod authors build loose mod folders into `.patty` files using **`sausage pack <mod_dir> -o my_mod.patty [--sdk <game.sdk.json>]`**, where the game ships an optional `mod_sdk.json` containing its `kind_versions`, `scene.Schema` ([ADR 0081](0081-blueprints-and-scenes.md)), and `mod_policy`.
- **`pack.toml` is compiled into `PackMeta` (single source of truth):** `sausage pack` validates `pack.toml` and writes it into `PackMeta`; raw `pack.toml` is forbidden inside the `.patty` entry table so the two can never disagree.

```toml
# mods/big_heads/pack.toml
id = "community.big_heads"          # ^[a-z][a-z0-9_]{1,31}(\.[a-z][a-z0-9_]{1,31})+$
name = "Big Heads"
version = "1.2.0"                   # SemVer
game_compat = ">=1.0.0 <2.0.0"      # parsed with Blood's `semver` package
depends = ["base >= 1.0.0"]
load_after = ["community.core_kit"] # optional soft ordering edge
conflicts = ["community.tiny_heads"]
```

- **Strict ID & path security:**
  - `id` MUST match the dotted vendor grammar above, rejecting `..`, `boot`, `base`, `__sausage`, and Windows reserved device names (`con`, `prn`, `aux`, `nul`, `com1..9`, `lpt1..9`).
  - Logical asset names are separated from opaque model-part suffixes (`#Part`) and filesystem paths; no suffix is ever joined onto an OS path. Entries with NUL bytes, control chars, `..`, drive letters, or case-insensitive duplicates are rejected on open.
  - On open, every entry's `wire_kind` MUST equal `assets.kind_of(canonical_name)`; mismatches reject the entire pack (`pack.kind_mismatch`).
- **Host-enforced mod permissions (three levels, never self-granted):**
  1. **Own namespace:** `mods/<pack_id>/**` (always allowed for enabled `Community` packs).
  2. **Game-declared additive patterns:** `[content.mods] allow_add` (e.g., `["arenas/*.scene.toml", "props/**"]`) lets a mod add new arenas/items visible to `Assets.list("arenas/*.scene.toml")` without being granted override rights!
  3. **Game-declared override patterns:** `[content.mods] allow_override` (never matching `[content.mods] protect`, which shields boot UI, fonts, and the mod manager). Tombstones are allowed only on paths matching `allow_override`.
  - Overrides and tombstones operate atomically by **`file_of(name)`** (so a mod cannot replace `hero.glb` while inheriting base `hero.glb#anim`).
- **Hostile content validation for `Community` packs:**
  - Verify `stored_sha256` on every chunk **before** LZ4 decompression; cap per-asset unpacked size (default 64 MiB), per-pack unpacked total (default 2 GiB), and active mount TOC total.
  - **Refuse `Kind.Surface` completely** in `Community` packs (no untrusted SPIR-V/DXIL/MSL ever reaches the GPU driver).
  - Move `check_png` (dimension `<= 16384`, chunk CRC verification, bounded inflate) into a shared Ring 1 module and run it on every `Community` PNG before `SDL_LoadPNG_IO` ever sees it.
  - Accept **WAV only** (strict pure-Blood PCM header validation) in `Community` packs in v1; refuse `Community` `.ogg` files until a hardened or out-of-process Vorbis decoder exists.
  - **Never share GPU/Audio handle slots between `Community` and `Official` mounts** (prevents `wyhash` collision hijacking in `mixer.c`).
- **Deterministic DAG resolution & safe failure isolation:**
  - Kahn's topological sort over `(depends, load_after)` with deterministic tie-break `(user_order, pack_id)`. Duplicate `pack_id` fails cleanly; absent `load_after` is ignored; cycles (`mod.dep_cycle`), conflicts (`mod.conflict`), incompatible `game_compat` / `kind_versions`, and missing deps refuse the pack **and transitively refuse all its dependents** with diagnostics naming the root cause.
  - **Broken mod assets do not crash the game:** Split `Session.last_error()` (official/fatal) from `Session.mod_problems()` (non-fatal, naming `pack_id`). When a `Community` entry fails validation/read, the VFS falls through to the next lower mount (or `stand_in` if additive) and logs a mod diagnostic. Update the `sausage new` scaffold and proof fixtures accordingly, plus add `--no-mods` safe-boot recovery after an early startup crash.

#### 4.2 Multiplayer Compatibility (`netcode` Handshake)

- **Default-to-simulation-affecting:** Every mounted asset defaults to **simulation-affecting** (including meshes, `.glb#anim`, `.glb#sockets`, `.fx.toml`, `.rig.toml`, `.bp.toml`, `.scene.toml`, `.data.*`) unless its source family (`file_of`) matches the trusted game catalog's `[content.cosmetic_only]` patterns, or it is a shader ([ADR 0110](0110-metal-shaders-by-default.md)). Any override inherits the strongest classification of the path it touches.
- **Effective-view session fingerprint:** Computed locally by the host over the **resolved effective view** (sorted canonical name, verified `uncomp_sha256`, and tombstones) for the session's active scope/pack set, and **frozen for the entire multiplayer session** (no mid-match mount generation swaps!).
- **Wire protocol ([ADR 0079](0079-netcode.md)):** Bump `WIRE_VERSION` (preserving the first 6 bytes of the hello header), replace the single `u64 content` field with a 32-byte `sim_digest` (passed into `netcode` by the game so `netcode` takes zero VFS dependency), and add an optional bounded pack-list mismatch message (`<= 16` pack `(id, version)` summaries) on rejection so players see *which* packs differ.
- Explicitly documented as a **compatibility / desync guard**, never proof of client integrity against modified clients.

---

### 5. Optional Delivery & Steam Integration (`packages/content` + `packages/content_dev`)

Following [ADR 0074](0074-core-and-optional-modules.md) Rule A & D:

- **`packages/content` (Ring 1, optional):** Owns the store-neutral `content.Delivery` service, `LocalDelivery`, and `DeliveryProbe`.
- **`packages/content_dev` (Ring 1, dev-only):** Added to `dev_in_ship` in `packages/cli/src/build.blood` so `ContentChaos` fault injection can never ship.
- **Deterministic replay boundary:** `content.Delivery` is a **presentation/lobby/loading** service (like `platform.Online`), NEVER called from deterministic `sim/` `tick`. Any state transition triggered by a pack becoming `Resident` enters `sim/` as an explicit recorded input/event (or via `platform.Keeper`, [ADR 0086](0086-online-play-under-sausage-dev.md)), and `sausage dvr` pins/records the active `gen_id` and refuses incompatible historical replays.

```blood
@derive(Copy, Eq, std.Json)
pub enum PackState {
    Resident
    Queued
    Downloading { done: u64, total: u64 }
    Available { bytes: u64 }
    NeedsUpdate
    NotOwned
    Unknown
    Stalled(str)
    Corrupt(str)
}

@derive(Copy, Eq, std.Json)
pub struct DeliveryCaps {
    pub can_cancel: bool = false
    pub can_prioritize: bool = false
}

pub service Delivery {
    fn caps() -> DeliveryCaps
    fn packs() -> Vec<PackStatus>
    fn pack_state(pack_id: str) -> PackState
    fn owner_of(asset_name: str) -> Option<str>
    fn request_pack(pack_id: str, priority: u8) fails { core.Diagnostic }
    fn cancel_pack(pack_id: str) fails { core.Diagnostic }
    fn poll(mut out: [ContentEvent]) -> u32
}
```

- **`AssetStore` integration:** Add a `Waiting(pack_id)` batch/item state so attempting to load an unavailable optional pack does not silently degrade into a permanent stand-in, and retries cleanly when the host publishes a new `VfsGeneration`.
- **`steam.Content` (`packages/steam` — zero dependency on `assets`):**
  - Extends `steam_shim.c`'s single manual-dispatch pump with a dedicated bounded content event queue (matching `Online` and `Relay` in [ADR 0068](0068-steamworks-shim.md)).
  - Uses **both** `ISteamApps::BIsSubscribedApp` and `BIsDlcInstalled` + `GetDlcDownloadProgress` to distinguish `NotOwned`, `Available`, `Downloading`, `Stalled` (when Steam pauses downloads during gameplay), and `Resident`. `InstallDLC` triggers downloads (`can_cancel = false`, `can_prioritize = false` — never abusing `UninstallDLC` as cancellation!).
  - Uses `ISteamUGC` (`GetSubscribedItems`, `GetItemState`, `GetItemInstallInfo`, `DownloadItem`, `DownloadItemResult_t`) to discover Workshop `.patty` mods. Never reads a Workshop item while an update is in progress; stages verified paths and hands them to `app/`'s `VfsCoordinator` to publish a new `VfsGeneration`.
  - Verified against `packages/steam/fake/fake_steam_api.c` and **gated on running `bun tools/steam_sdk_check.ts`** against the real Steamworks SDK before merging.

---

### 6. Observability & CLI Tooling

- **Host inspection (`Vfs.view()`, `@derive(std.Json)`):** Published in `.sausage/dev/state.json` (kept separate from `sausage dvr state` game-state inspection) showing `generation`, active mount stack in priority order, trust class, `sim_digest`, `cosmetic_digest`, shadowed overrides, and `mod_problems`.
- **`sausage pack <mod_dir> -o <out.patty> [--sdk <sdk.json>]`:** Cooks and packages a standalone mod `.patty`.
- **`sausage pack inspect <file.patty> [--json]`:** Validates header, TOC, chunk CRCs, `stored_sha256`, `pack_digest`, and prints size/bucket/dedup breakdown.
- **`sausage pack diff <old.patty> <new.patty> [--json] [--max-delta-pct N]`:** Reports added/removed/changed entries, estimates 1 MiB SteamPipe chunk delta and local rewrite cost, and can fail CI above a threshold.

---

## Rollout

Each slice is independently shippable, tested with hostile inputs from Slice 1, and paired with `compat/checks.toml` entries ([ADR 0054](0054-compatibility-matrix.md)):

| Slice | Deliverables | Acceptance Gate & `compat/checks.toml` | State |
| --- | --- | --- | --- |
| **1a. `.patty` v1** ([as built](#as-built-slice-1)) | Exact `.patty` v1 writer/reader (magic `"PATY"`, 1 MiB folder buckets, 64 B / 4 KiB inner alignment, `None` + Blood `lz4`, `crc32c` + `sha256`, acyclic `pack_digest`), `sausage pack inspect` & `diff`. | Golden byte vectors, hostile-input/bounds/fuzz suite, `@budget(max_heap_allocs: 0)` canonical lookup. Compat check: `patty-format`. | built |
| **1b. External Packs** | `build_id` binding, external `<name>.packs/` default + unsigned `--single-file`, `Process.self_path()`, persistent positional `sdl3/csrc/loader.c` + C LZ4/CRC32C. | Blood↔C LZ4/CRC32C parity, relocatable-dir + single-file `dev_proof`. Compat check: `patty-loader-parity`. | built |
| **2a. Partitioning & Catalog** ([as built](#as-built-slice-2)) | `[content.packs.*]` (`install = boot/required/optional/exclude/patch`, `fallback = true`, `[assets] leave_out` sugar), `Kind.Scope`, glTF family atomicity, typed cross-pack closure checks, the catalog as a value, `sausage pack plan`. | glTF family tests, cross-pack diagnostics. | built |
| **2b. Immutable VFS** ([as built](#generations-and-what-a-game-asks)) | Packs written by `sausage build`, with the reserved `__sausage/catalog.json`; immutable `VfsGeneration` + refcounted Ring 2 handles, `platform.Assets` (`stat`/`try_read`/`read_range`/`list`) + `SAUSAGE_API_VERSION` 36 migration. | Atomic generation switch under concurrent loader stress + TSan/ASan, updated `dev_proof` + `sausage dev` `list()` reload. Compat checks: `loader-generations`, `dev-proof-packs`. | built |
| **3a. Cooked Data-Only Mods** ([as built](#as-built-slice-3a)) | `pack.toml` → `PackMeta` + `sausage pack` + `mod_sdk.json`, `semver` DAG resolution, 3-tier game mod policy, shared `check_png` + WAV-only community audio + `Kind.Surface` ban + unshared handles, non-fatal `mod_problems()` + `--no-mods` safe boot, `sausage dev --mods`. | Broken/malicious mod tests (never crashes scaffolded game), forged-wyhash isolation test, DAG cycle/conflict/transitive-refusal tests. Compat checks: `patty-mods`, `dev-proof-mods`. | built |
| **3b. `netcode` Compatibility** ([as built](#as-built-slice-3b)) | `netcode` `WIRE_VERSION` bump with `sim_digest` + mismatch list, the digest frozen for a session. | `sandbox_netcode` content mismatch test. Compat check: `netcode-mods`. | built |
| **4. Optional Delivery (`packages/content`) & `AssetStore`** ([as built](#as-built-slice-4)) | Ring 1 `packages/content` (`Delivery`, `LocalDelivery`, `DeliveryProbe`), dev-only `packages/content_dev` (`ContentChaos` + `dev_in_ship` exclusion), `StoragePaths.content` ([ADR 0028](0028-save-data-and-storage-paths.md)), `AssetStore` `Waiting(pack_id)` state & retry on generation change, DVR generation pinning. | Headless `ContentChaos` tests (Available → Downloading → Stalled → Resident, Corrupt repair, DVR replay refusal on gen mismatch). Compat check: `content-chaos`. | built |
| **5a. Steam DLC & Workshop (`packages/steam`)** ([as built](#as-built-slice-5)) | `ISteamApps` (`BIsSubscribedApp`, `BIsDlcInstalled`, `InstallDLC`, `GetDlcDownloadProgress`) & `ISteamUGC` in `steam_shim.c` with dedicated content event queue; `fake_steam_api.c` tests; Workshop staged generation switch. | Passing `steam` tests over the stand-in. Compat check: `steam-content`. | built |
| **5b. The check with the real SDK** | What 5a took [from documentation or memory](#what-comes-from-documentation-only), compared with Steamworks SDK 1.65. It comes before the merge of 5a into `main`. | **Real `bun tools/steam_sdk_check.ts`** verification. Compat check: `steam-sdk`. | built |

---

## Limits & Non-Goals

- **No archive DRM/encryption:** Client-side symmetric encryption breaks SteamPipe delta patching and provides no real security when keys ship in the binary.
- **No native code plugins (`.dll`/`.so`/`.dylib`) in mods.**
- **No mutable `.patty` files at runtime.**
- **No single-file code signing:** `--single-file` is strictly for unsigned prototypes, jams, and local proofs.
- **Deferred to dedicated ADRs:** Live in-place handle upgrade, disk-paged OGG audio, HTTP/CDN sparse block streaming, GPU BC7/ASTC mip streaming, structural blueprint/scene mod patching, and Tier-2 script mods.

---

## Consequences

- External `<name>.packs/` and macOS `.app/Contents/Resources/packs/` unblock macOS notarization and Windows Authenticode while keeping user-mutable mods and downloads safely outside signed bundles.
- 1 MiB folder buckets with build-id isolation keep SteamPipe patch downloads under 1% for localized content edits and zero bytes for untouched packs on code-only updates.
- One immutable `VfsGeneration` snapshot shared across sync reads, background workers, DVR replay, and multiplayer compatibility eliminates mount-lifetime races and stale overwrites by construction.
- Untrusted community `.patty` packs are isolated from official trust, shaders, unsafe decoders, shared handles, and fatal error exits—making mods safe to mount without rewriting Sausage's cooked-only runtime.

---

## As built: slice 1

First the format in `packages/assets`, and `sausage pack inspect` and `diff`. Then [games that ship with packs](#games-that-ship-with-packs): `<name>.packs/`, `--single-file`, and the reader in C. `SSGPACK1` is gone.

### Where it is

- `patty.blood` has the form and all checks of the table, `patty_write.blood` the writer (`write_pack`), `patty_read.blood` reading and `Pack.verify`, `patty_view.blood` what the command tells, and `pack_name.blood` the names.
- `packages/assets/vectors/patty_v2.txt` (~~`patty_v1.txt`~~) has the golden bytes: checksums, LZ4 blocks to take and to refuse, and six whole packs. A script outside of the engine made them, with liblz4 1.9.4 and from the tables above. The C loader has to agree with the same file.
- `Pack.decode` looks at the whole table before anything uses it. At the most records that fit in one, that takes about a second.

### Where the text above was not enough

1. **The catalog has kind 7, `Data`.** `__sausage/catalog.json` must have a kind from 1 to 12 that its name gives, and the name gives none. It is the only reserved name that a pack may have. `Pack.find` never finds it; `Pack.catalog` does.
2. **`TOC_COMPRESSED` and `toc_codec` have to agree both ways.** The flag with codec 0 is refused too.
3. **A chunk that is not packed has two equal sizes,** or a chunk could lie about how much comes out of it.
4. **Every chunk belongs to an entry, and the names fill the string pool:** their lengths add up to `strings_len`. Otherwise a small table could name a million long names or chunks, and take minutes to check.
5. **Capitals are compared in the file's name only.** `kit.glb#Post` and `kit.glb#post` are two meshes of one file. `Kit.glb#Post` beside `kit.glb#Arm` is refused.
6. **`assets/` cannot be the first folder of a name,** as `plain_name` leaves it out. A game with a folder `assets/assets/` has to rename it.
7. **64 KiB, where alignment changes, is the stored size** of a file, not the unpacked one. The first bucket also starts at 1 MiB, not behind the header.
8. **The digest says nothing of the zeros between files,** nor of bytes after the table. `Pack.verify`, and with it `inspect`, refuses either if it holds something. Reading a file does not look there.
9. **`PackMeta` is JSON with its fields in a fixed order, no spaces, and empty ones left out;** its lists are sorted. A reader writes it again and compares, so that unknown fields are refused. It also has `name`, `version` and `game_compat`, for mods. An `id` may have one part (`base`), and no part may be the name of a Windows device, as it becomes a file name.
10. **The limits on counts are out of reach.** A table of 64 MiB is full at 838 860 entries, or at 1.2 million chunks, which are 73 GiB.

### What was seen of Blood 0.0.19

- `std.hash.crc32c`, `std.crypto.sha256` and the package `lz4` agree with the vectors. Each reads what the other packed; on the simple files among the vectors even the packed bytes are equal, on a real table they are not.
- **An LZ4 offset of 0 is refused** here, as the format of LZ4 says. liblz4 1.9.4 lets it pass. The decoder in C has to refuse it.
- ~~**`wyhash64` is `std.hash.wyhash`,** which is not the wyhash that others publish. `patty.c` has the same one.~~ It is XXH64 now, see below.
- **`semver` does not read `>=1.0.0 <2.0.0`,** as section 4.1 has it. It wants a comma: `>=1.0.0, <2.0.0`. Slice 3 has to take both. Nothing in this slice uses the package.
- What `lz4` writes is only the same for the same compiler. A compiler with another `lz4` makes other packs of the same files, unless `compression = "none"`.

### The hash of a pack (2026-12-28)

Version 2 of the format, before there were players with packs of version 1. Only the hash and the number differ.

- **Why:** `std.hash.wyhash` is Blood's own function, and Blood 0.0.26 changes what it gives for all but empty input. With it, 0.0.26 refused every pack that 0.0.25 had made. The old one also had a fault: one certain word of 8 bytes made it forget all that came before, and all whole words after.
- **XXH64 in its place,** as `core.stable_hash`. It has a public specification and test values, so nobody can change it under this name. `patty.c` and `broken.ts` have it too, and the vectors hold all of them together.
- **The version says which hash.** Another hash is another `format_version`, and there is no field of its own for it. A reader that has to take both chooses by that number.
- **For all that is kept or sent:** `core.stable_hash` also took the place of the old one in cooked files, takes, saved sound banks and scope names. `tools/stable_hash.test.ts` refuses Blood's own in new code.
- **Still nothing against forgery.** Anybody can make two files with one XXH64, as the tests of mods and sounds do. SHA-256 stays for that.

### Not solved here

- **Steam's patches are guessed,** as pieces of 1 MiB at fixed places. Nothing was uploaded to compare.

### Games that ship with packs

**Where it is.** `packages/assets`: `shipped.blood` finds and opens the packs, `own_build.blood` says which build a program is, `catalog.blood` has the catalog with `Install` and `ModPolicy`, and `pack_id.blood` the one rule for ids. `packages/cook/src/pack_write.blood` writes the packs of a plan. `packages/cli/src/build.blood` puts all of it together. `packages/sdl3/csrc/patty.c` is the reader for the threads that load, apart from `loader.c`.

**How a build goes.** `sausage build` cooks, plans and checks, writes the packs into `<name>.packs.next/`, compiles, and only then puts packs and program in their places. A build that fails leaves the last one as it was. Packs of an earlier build are taken out of `<name>.packs/`; a file that is no pack of a game stays. `licenses/` is written beside them, just before the program ([ADR 0074](0074-core-and-optional-modules.md#licences)).

**How a program starts.** It resolves `Process.self_path()`, so that a link leads to the real place. On macOS it looks into `Contents/Resources/packs` first. Then it takes the folder with its own present name, `play.packs` for `play.exe`, and then the one with the name it was built with. It opens `boot`, compares the ids, and opens every pack of the catalog, each once and for good. All tables are checked then; what the payloads hold is checked when they are read.

#### What differs from the text above

1. **`build_id` is made from the content, not drawn.** It is the first 16 bytes of a SHA-256 over the catalog and the list of files in `boot`. A drawn one would change `boot.patty` and the program with every build. Now new code changes no pack at all, and a build without any change is done in a second. Two builds with the same assets may swap their packs, which does no harm.
2. **The id gets into the program as code.** `sausage build` writes it into the staged copy of `own_build.blood` for as long as Blood compiles, then puts the usual file back. It is not patched into the finished program, as that would break on a signed or packed one. A program from plain `blood build` knows no id and says `assets.no_pack`.
3. **The layout is part of what the program knows.** Only one built with `--single-file` looks for `PATYTAIL`, and it looks nowhere else. One with packs beside it never reads its own end. So "embedded wins" needs no search.
4. **`<name>.packs.next/` and `<name>.next` are staged,** not a folder `<out>.next/`, as the packs and the program are renamed one after the other. Between the two, for a moment, the packs may be new and the program old. Then it says `content.build_mismatch`, and since slice 2b also that an update is running or was interrupted.

#### What the ADR left open

- **`[project] id`** is the `game_id`: small letters, digits, `_`, and dots between its parts, 64 at most. Without one it is made from the name: `My Game!` gives `my_game`. A name that gives nothing, such as one in Chinese letters only, needs an `id` to be built (`project.no_id`). `sausage guide packs` says to set it before the game ships and never to change it.
- **`bucket_align` goes by the size of the pack:** 4096 below 32 MB of assets, 1 MiB from there on, and nothing in one file. What `sausage.toml` says goes first. `sausage pack plan` shows the size and what is used. A pack that grows past the limit moves all of its folders once, so players load it again. From 26 MB on, the plan and the build warn of that (`pack.grows`).
- **An optional pack that is not there is no fault.** Neither are its patches then, nor the packs that depend on it, whether they are there or not. An optional pack that is there and damaged is refused like any other. One of another build was too, until the user decided otherwise: [it is left out](#an-optional-pack-of-another-build).
- **What a player sees.** `content.missing_pack`, `content.damaged_pack` and `content.build_mismatch` are said in words for players, with the file and what to do. `sdl3.tell_player` shows them in a small window, and the apps of `sausage new` and of the examples call it when they were started without arguments. A payload that is damaged is `assets.damaged` when it is read, with a stand-in in its place, and those apps end on it.
- **`sausage run`** takes `--single-file` and `--bundle-optional` too.

#### The reader in C

- **Our own LZ4, about 40 lines.** liblz4 lets an offset of 0 pass, and it would be one more library to build on three systems. This one compares each length with what is left before it copies, and packs are at most 1 MiB a chunk. ~~Tables may be packed with Deflate too, so there is a small inflate for them alone.~~ That went with the tables.
- **It reads no table.** ~~It makes the same checks in the same order as `Pack.decode`, and gives the same code.~~ Since [ADR 0099](0099-one-reader-of-packs.md), slice 3, only Blood reads tables. C gets the first 64 bytes of a pack, and is `pack.changed` when the file has others by then. With each request it gets the pieces of the asset, checks those numbers for itself, and compares the CRC32C of each piece. In a pack that did not come with the program it compares the SHA-256 too.
- **One open file for all threads.** Every read says where it reads (`pread`, or `ReadFile` with an offset), so there is no lock.
- **Checked** against the golden bytes with the sanitizers for addresses, undefined behavior and threads. Then Blood and C read the same packs, broken at random with the checksum mended. Since ADR 0099 both have to read the same bytes of each pack that Blood takes; before, they also had to give the others the same code.
- **In `compat/checks.toml`:** `patty-loader`, the same with `-asan`, `-ubsan` and `-tsan`, `patty-loader-parity`, and `dev-proof-packs` for the whole way from `sausage build` to a game that starts, or says why not. The part `--packs` of `dev_proof` is there for slice 2 to add to.

#### Measured, on Linux

- **Ragball** has 1.2 MB of assets, and its packs take 1.2 MB. With folders at every 1 MiB they took 7.4 MB.
- **A build after a change of the code only** takes 0.9 s for the small game of `dev_proof`, and no pack changes.
- **With 200 MB of assets** a build without any change takes 1.5 s, as the packs are written again each time. After an edit of one file of 20 MB, 22 of the 200 pieces of 1 MiB are new. The game starts as fast as with 33 kB.

#### Not done, or not seen

- **Nothing of this has run on Windows or macOS.** The reads with an offset on Windows are written but not even compiled, and `sausage build` makes no `.app`: the program only looks for its packs in one. [What it would take](#an-app-for-macos) is below.
- **The window of `tell_player`** was seen on Linux, on a virtual X display.
- **Damage in a payload is only found when that file is read,** which may be far into a game. Reading all of it at the start would take too long for a large one. `sausage pack inspect` does read all.
- **Two builds of one project at once** can get in each other's way over `own_build.blood`. The build then says `build.no_own_build` and makes nothing.

## As built: slice 2

**The first part: section 2.** The second part, section 3, is [below](#generations-and-what-a-game-asks).

- **`packages/cook` owns it,** as it knows the formats: `Content` (content.blood), its text (content_toml.blood), what each asset names (refs.blood), `plan_packs` (pack_plan.blood) and `catalog_of` (catalog.blood). `Catalog` itself is in `packages/assets`, as the game reads it. `sausage guide packs` tells of it. `packages/assets` got `Kind.Scope` and nothing else.
- **There is one form.** `Content.normalized` adds a `boot` and a fallback called `base` where nobody said them, so a game without `[content]` has everything in `base`. `[assets] leave_out` is the pack `leave_out`, a name that `[content.packs]` may not use. `to_toml` and `read_content` give the same value back.
- **`install` may be left out** where only one is possible: for `boot`, for `base`, with `fallback = true` and with `patches`. Otherwise it is asked for (`pack.no_install`).

### What the ADR left open

- **The boot pack is always called `boot`,** as the program looks for `boot.patty`.
- **The fallback is boot or required.** An optional one would take what every other pack may name.
- **A patch takes files from its own pack without an overlap,** and only from that one. All else treats these files as if they were in that pack. So a patch has no `depends`, and boot, patches and excluded packs have no patches.
- **`depends` counts through others.** If `a` needs `b` and `b` needs `c`, then `a` may name what is in `c`. A circle is refused, and so is a pack that is always there and needs one that may not be.
- **In the catalog** `game_id` is `[project] id`, or made from the name without one. Every kind has version 1.
- **`[project] version` may be short:** `1.2` is `1.2.0`.

### What differs

- **`optional_refs` stands under `[content]`** and is a list of patterns. There is no `#[allow_optional_asset]`: Blood has no attributes of a user's own.
- **Code that names an asset of an optional pack gives `build.optional_named`.** A file that names what is excluded gives `build.left_out_named`, as before this ADR, and not `build.cross_pack_ref`. An unused pattern of `leave_out` stays `build.leave_out_unused`.
- **`.rig.toml` names no other asset,** so it has no references. Names without the ending of a file, such as a picture `soft` that code makes, are not looked at. A file name that is nowhere is a warning (`pack.missing_asset`).
- **A file in the game's own format may name what is in an optional pack.** A list of arenas has to. What is excluded it may still not name (ADR 0064).
- **A cooked `.scope.toml` is the manifest in the one form of `ScopeManifest.to_toml`,** still TOML, as `packages/assets` reads it. One with a mistake is not cooked any more; before, it was skipped as a file of no kind.
- **`__sausage/` is refused by the planner,** for a game that is divided. `plain_name` still takes it.
- ~~**`[steam.packs]` is not read,** and nothing says so. It comes with slice 5.~~ It is read [since slice 5](#as-built-slice-5).

### What a plan does not do yet

- A pack that overrides files of another, such as an `hd_textures`, cannot be said: each file of `assets/` is in one pack.

### Generations and what a game asks

**Where it is.** `packages/assets/src/vfs.blood` has `VfsGeneration`: which files there are, from which packs, and nothing that changes. `library.blood` and `shipped.blood` make the next one. `packages/sdl3/csrc/loader.c` keeps the packs open for its threads. The service is in `packages/platform/src/assets.blood`.

**How a change goes.** `files.stage()` looks at the folder of the packs, checks what is new as a start does, and makes the next generation beside the current one. `loader.publish(files)` opens the new packs for the threads too, and then makes the generation the current one everywhere, in one step between two frames. When either fails, nothing has changed. `app/` decides when to look: a menu is a good place, a tick is not. No app of `sausage new` does it by itself.

**What is on its way.** A load that was asked for before the change still reads from the pack that it was meant for, which stays open until the last such load is done. It comes back with the number of its generation. `AssetStore` sees that the number is an old one, throws the bytes away and asks again (`late` in its view). Of a pair of shaders both halves are always of one generation.

#### What differs from the text above

1. **`Library` is the coordinator,** and `Session` the box it lives in. There is no type `VfsCoordinator`.
2. **`sdl3.Loader` has a copy of the generation,** not an index of its own: `enqueue` asks the same `VfsGeneration.find` as `platform.Assets`. Across to C goes the number of the pack, with the size, the hashes and the pieces of the asset. ~~C reads the chunks from the table of the pack, which it has checked itself.~~ The loader in Blood has them from the table that the `assets.Session` checked, of which it keeps a copy ([ADR 0099](0099-one-reader-of-packs.md), slice 3).
3. **A pack is never opened twice under one number.** One that goes and comes back is another mount.
4. **A pack that the game needs stays open,** also when its file is gone: nobody is thrown out of a game because a store replaces its files. Only optional packs come and go while the game runs, with their patches and with those that depend on them. One without its patch is refused, as at the start.
5. **A model goes over a model whole.** A pack that has any part of `kit.glb` hides all of it in the packs below, or a mesh, clip or socket that only the old model had would show through. A tombstone of the file hides the model, one of a part only that part.
6. **What a scope holds stays as it is** until no scope needs it any more, as the context says of handles. A new scope that needs the same file while an old one has it gets the old one. So a file that a pack brings in another version shows once the scopes that had it are gone.
7. **`list` leaves out the parts of models** unless the pattern has a `#`. `arenas/**` gives files, `kit.glb#*` the parts of one.
8. **`read_range` with no room to read into is `OutOfRange`,** unless it stands at the end of the file. So 0 means the end and nothing else.
9. **`try_read` and `read_range` tell nobody.** `read` still leaves a diagnostic: `assets.unavailable` for a file of a pack that is not there.
10. **The memory of a sound is guessed,** as 16 times its file: how long a Vorbis file plays is written at its end. A stream stays as large as its file. A picture is reserved by its header, and refused beyond 16384 pixels a side. A file that is larger than all of the room still goes, alone.
11. **`stat`, `try_read`, `read_range` or `has` with a name in quotes** count as asking first for `build.optional_named`. `list` does not.
12. **In a program of one file `pack_id` is `boot`** for every asset, as all of them are in that pack.

#### In `sausage dev`

- The files are in a folder there, so there are no packs and `pack_id` is empty. Each cook that changes a file is a new generation.
- `on_reload` runs again when a file comes or goes that a `list`, a `has` or a `stat` of the game would have, and when one is edited that it read in part.
- A mount of mods came with slice 3a, and `--simulate-missing` with slice 4.

#### Checked

- `bun packages/sdl3/tests/loader.ts`: 300 generations are published while two threads read, and the file of each old pack is deleted under them. Every load gives the bytes of its own generation, a pack that is gone says so, and no file stays open. Then pictures that are too large, or only claim to be, show that the memory stays within its bound. The same with the sanitizers for addresses, undefined behavior and threads. In `compat/checks.toml` as `loader-generations`, with `-asan`, `-ubsan` and `-tsan`.
- `has`, `stat` and the lookup take no heap memory for a name that is spelled right, whether it is there or not.
- `dev_proof --packs`: an optional pack is delivered to a shipped game while it runs, and its picture shows in the next frame. `dev_proof --assets`: a file that a `list` would have shows once it is saved.

#### Not done, or not seen

- **On Windows and macOS** nothing of this has run.
- **A file in a folder is read in part without its hash,** as that is over the whole. In a pack each piece of 64 KiB has its checksum.
- **`stage` opens and checks new packs while the game waits.** With the most entries that fit into a pack that takes about a second; the payloads are not read.

### An `.app` for macOS

`sausage build` puts a program and a folder side by side on every system. An `.app` would take this. None of it was tried.

- **The folder:** `<Name>.app/Contents/` with `MacOS/<name>`, `Resources/packs/*.patty`, where a program looks first already, `Resources/licenses/`, and an `Info.plist`.
- **`Info.plist`** wants an id with dots, such as `com.studio.game`, and `[project] id` may have one part only. So the id for Apple has to be asked for. The version is there, and the lowest macOS comes from the compiler.
- **An icon,** `.icns`. The file may hold PNGs as they are, so the engine can write it from one picture.
- **Both processors:** two builds and `lipo`, or two downloads.
- **Signing and notarizing:** `codesign` with the hardened runtime, `notarytool`, `stapler`. They need a Mac, a paid account and a certificate, so they are a step of their own after the build and never part of it. `libsteam_api.dylib` has to be signed with the game.
- **After signing nothing in the bundle may change.** A pack that comes later cannot go into it. It needs the folder of slice 4 in the user's own files, and the program has to look in both.
- **Replacing it** is one rename of the whole bundle, so there would be no moment with new packs and an old program.
- **`--single-file`** cannot be signed there at all, as section 1.6 says.
- **A run of `dev_proof` on a Mac,** started from the Finder's side too, as such a program starts in `/`.

## As built: slice 3a

Mods, without the part of section 4.2 that is in `netcode`. `sausage guide mods` tells how to use them.

**Where it is.** `packages/assets`: `mod_order.blood` says which mods a game takes and in which order, `mod_rules.blood` what a mod and a file of one may be, `mods.blood` lays them over the game, `mod_sdk.blood` is for who makes one, and `png.blood` and `wav.blood` are the checks that `packages/cook` had. `packages/cook`: `mod_toml.blood` and `mod_pack.blood`. A game gives `Session.open_own` the folder, and `sausage new` has that in place.

### What differs

1. **Every file of a mod is read and checked when the game starts,** not when it is first asked for. A file that is wrong is left out with all of its model, and the one below it shows. From then on the pack is known by its digest: every read compares the SHA-256 of the piece before it is unpacked, in the threads of the loader too. A mod that changed is dropped whole until the next look at the folder (`mod.gone_bad`).
2. **Files with the very same bytes may still share a sound.** A mod that has a file with the hash of another and other bytes does not get it in (`mod.hash_taken`). The mixer asks for a second fingerprint beside the hash, with a key that is drawn at each start.
3. **Whoever replaces a model or a figure keeps its joints in their order, its clips and its sockets.** The ADR did not ask for it. Code that takes a clip by its name would trap without it.
4. **`protect` holds for new files too,** and nobody gets into `mods/<id>/` of another mod, whatever the game allows.
5. **A pack that says it brings a shader, an `.ogg`, a catalog or a patch is refused whole.** A name outside of what the policy allows costs that file only. A mod cannot hide a shader or an `.ogg` either.
6. **`pack.toml` has one more key, `hide`,** for tombstones. Ranges may have a comma or a space between their parts.
7. **The file for makers is `<name>.mod_sdk.json`,** beside the program. It also names the files of the game that `allow_add` or `allow_override` speak of, so that `sausage pack` can tell a replacement from a mistake in a name.
8. **Of two that conflict, the one that comes later in the order is refused.** Of two files with one id, both are.
9. **`StoragePaths.content` came with this slice,** not with slice 4. Mods are in `mods/` there. A game looks for them only if `[content.mods] enabled` is in its catalog and its `app/` names the folder: no game that is there now does.
10. **A start with mods leaves the file `mods.starting`,** and the first frame that is drawn takes it away. When it is there, the next start goes without mods, and only that one.
11. **`Session.forgive`** decides about errors of the renderer: with mods loaded they are problems of a mod, except those that say the GPU or the window is gone.

### For slice 3b

This slice left three things to `netcode`: the digest in the hello, the list of what differs, and what happens when a mod is lost while a session runs. [Slice 3b](#as-built-slice-3b) has them.

### Checked

- `patty-mods` and `patty-mods-made` in `compat/checks.toml`: forged hashes, circles, conflicts, refusals that pass on, links, half packs, packs that change while they are open, and files of every kind that a mod may bring, broken at random and used as a game does.
- `dev-proof-mods`: the program of a new game plays a round of 30 seconds with a good mod, beside broken ones, with one that replaces its effects, sounds and camera by nonsense, and with one that hides them.

### Not done, or not seen

- **On Windows and macOS** nothing of this has run.
- **All mods are read again at each start,** and in `sausage dev --mods` after each cook.
- **Scenes, blueprints and the text files of effects are only seen to be JSON or TOML** when a mod is opened. Their own readers refuse the rest, and then there is nothing, not the file below.
- **The game's own data is for the game to check.** `level.data.json` of a mod may say anything.
- **A take does not say which mods it was played with.**

---

## As built: slice 3b

Players with other mods cannot join each other, and hear why. `sausage guide online` and `sausage guide mods` tell how to use it, and [ADR 0079, section 10](0079-netcode.md) has the bytes.

**Where it is.** `packages/platform`: `sim_files.blood`. `platform.sim_files()` gives a game its digest and the packs it comes from, through two new functions of the service `Assets`. `packages/netcode`: `files.blood` compares and makes the list, and `hello.blood`, `members.blood`, `host.blood` and `guest.blood` use it. A game hands the files to `HostOptions.files` and `GuestOptions.files`, and calls `watch_files()` after `hear`. `netcode` does not depend on `assets`. The tests of such a game provide `platform.NoAssets` where they load no files.

A guest that is turned away gets `netcode.files_differ`, with words for the player, and `Guest.files_differ()` has the same as lists: `missing`, `other` (another version, or other files under the same one) and `extra`.

### What differs

1. **`content` stays beside the digest.** The ADR wanted to replace it. The digest covers files, and the rules of a game are also code: two builds with the same files and other code must not play together. The user agreed on 2026-12-25.
2. **The two lists take different ways.** The guest sends a mark of 4 bytes for each pack, 128 at most, and no names. The host answers with the names of what the guest lacks, 16 at most, and says which marks it does not know. The guest finds the names of those itself. So the host never repeats a word from a stranger.
3. **Every hello has 1180 bytes,** filled up with zeros, and no answer is longer. A shorter one is broken. A hello of another wire version gets 6 bytes, which version 2 reads as `netcode.wire_version`.
4. **The host names its mods only after the right code.** Who does not have it learns that the code is wrong, and nothing else.
5. **Names are cut and cleaned on arrival:** 64 bytes for an id, 32 for a version, and only letters, digits, `.`, `_`, `+` and `-`. A longer id ends in 8 digits of its hash, so that two long ones stay apart.
6. **Only what the game sees counts.** Two orders of the same mods play together when they give the same files. When they do not, the answer says that the order differs. A mod that only touches what `cosmetic_only` names never keeps players apart, and is not in the list.
7. **A session ends when its files change.** `watch_files` compares the digest in every tick, without the heap. When a mod is dropped in the middle, a host closes and a guest leaves, each with `netcode.files_changed`. The guest keeps its ticket. The user agreed on 2026-12-25.
8. **Under `sausage dev` it goes on,** as files change there with each save. The log says so, and new guests are compared with the new files. A guest that is there and greets again after a reload stays, and the view shows `other_files` for it.
9. **Without files there is nothing to compare.** A game that does not set `files`, and `sausage dev` without `--mods`, has a digest of zeros. Two such machines play together as before, and the log says once that nobody compares. One with files and one without do not.
10. **`SAUSAGE_API_VERSION` is 38,** as the table of a game's host got two functions, and the host's note under `sausage dev` ([ADR 0086](0086-online-play-under-sausage-dev.md)) has version 4: it keeps the digest.

### Checked

- `netcode-mods` in `compat/checks.toml` (`sandbox_netcode --mods`): real packs on disk, over `netlab` in one process and over ENet with a process for each guest. A guest plays with the host's mods, and with other colours and songs. It is turned away with a mod too few, one too many, another version, a file that was changed by hand, another order that matters, no mods, another build, and a wire version from before. A mod that breaks in the middle ends the session.
- The programs of wire version 2 and 3 against each other over ENet, both ways: both guests get `netcode.wire_version`.
- `dev-proof-mods`: a game that `sausage dev --mods` plays is told the digest of the state file, and another one when the mod is gone.
- In `packages/netcode`: lists that are too long, cut off, of random bytes and with names that are not text.

### Not done, or not seen

- **On Windows and macOS** nothing of this has run.
- **This keeps friends in step. It does not stop cheats.** A changed program can send any digest.
- **A take does not say which mods it was played with** until slice 4.
- **Nobody gets a mod from the host.** The list says what to get, not where.

## As built: slice 4

A player can get an optional pack after the game was installed, while it runs. Nothing is written beside the program: such packs lie in `packs/` in the player's content folder ([ADR 0028](0028-save-data-and-storage-paths.md)). `sausage guide packs` tells how to use it.

**Where it is.** `packages/assets`: `later.blood` reads the folder and says what is wrong there. `packages/content`: the service `Delivery`, `LocalDelivery`, which copies packs from another folder, and `DeliveryProbe` for tests of a game's own shop. It has no network. `packages/content_dev`: `ContentChaos`, a disk on which any step can go wrong, and `SmallGame`, a game with packs for tests. `sausage build` refuses to ship it. `packages/sdl3`: `StartArgs.later_packs` and `Loader.follow`. `packages/runner`: `pack_set.blood`, for the replays. `packages/cli`: `missing.blood`, for `sausage dev --simulate-missing`.

**When a pack counts as there.** The catalog in the boot pack names each pack by its digest. A file is copied under another name, all of it is compared with that digest, it is written through to the disk, and only then it gets its own name. A small note beside it (`.seen`) says which file was compared, with its length and times. At the next start a pack with a note that fits is used at once, and one without is read in whole first. One that is cut, damaged or of another build is thrown away and is never mounted. When a pack goes bad while the game plays, the game goes on without it, and the worker fetches it again.

**How a game asks.** `Delivery.pack_state(id)` and `poll` never wait for the disk and take no heap. ~~The worker is one task, `content.bring(work)`, on a thread of its own.~~ Since [ADR 0099](0099-one-reader-of-packs.md), slice 1, it is a thread that `delivery.start()` begins, and `delivery.close()` leaves it alone when its disk does not answer for 2 seconds. Once a frame the game calls `delivery.tend(files)`, and when that is true, `loader.follow(files)`.

### What differs

1. **`PackState` can be copied.** The text of `Stalled(str)` and `Corrupt(str)` is in `PackStatus.problem`. `Stalled` has a reason out of a list: `Paused`, `NoSpace`, `NoPermission`, `OtherCopy`, `SourceGone` or `Disk`. There is one state more, `Arrived`: the pack is here and checked, and the game has not taken it yet. `NeedsUpdate` says how many bytes.
2. **`AssetStore` says `Waiting` without a name.** The names are in `waits_for(batch)`. The store asks again by itself when the generation changes, and `go_without(batch)` ends the wait with stand-ins. A transition ends when its batch waits, as nobody knows for how long: the old scene stays, and the game can offer the pack.
3. **A file is named after its digest,** `winter-0f3a….patty`. So no file ever takes the place of an open one, which Windows would refuse, and two builds of a game can share the folder. The packs of an older build are removed once those of this one are there.
4. **Two copies of a game** take turns by a lock, `packs.lock`, which is held only while there is something to do. The second one says `Stalled(OtherCopy)` and takes what the first one brought.
5. **What was asked for is forgotten when the game ends.** The next start removes a half copy, and the game asks again. To go on where it stopped is for a shop that loads from far away.
6. **After a failure the worker waits,** 2 seconds at first and 64 at most. A pack that arrives damaged three times is `Corrupt` until the game asks again.
7. **`Loader.follow` never ends a game.** What goes wrong is in `files.pack_problems()`, and all stays as it was.
8. **A replay is bound to the set of packs, not to the number of the generation.** Each saved file is a new generation, and to play the past again with the edited file is what `sausage dev` is for. So `sausage dev` compares which optional packs and which mods there are, of those that count for `sim_digest`. When the set changes, the past is forgotten, a recording ends and a loop stops, with the warning `dvr.other_packs`. A take (`take.json`) has the set in `packs`, and another game refuses it with `loop.other_packs` and says what to start instead. A take from before counts as one with all packs and no mods.
9. **`SAUSAGE_API_VERSION` stays 38.** The word in `LoadHead` that was free says now that a file is in a pack that is away.
10. **`sausage dev` provides no `Delivery`.** The game's `app/` owns it, as it owns saves. In `sausage dev` the files are there or not: `--simulate-missing winter` leaves a pack out, with those that need it, and `--simulate-missing winter:20` lets it come after 20 seconds.

### With `netcode`

A pack that can only be seen or heard (`cosmetic_only`) may come at any time. For one that counts for the rules a game has the choice:

- **`files.hold_sim(true)` while a session runs,** and `false` after it. Such a pack is fetched and checked meanwhile, and waits. `held_packs()` names it. The digest does not change, so nobody is thrown out.
- **Without that, the session ends.** `watch_files` sees the new digest in the same tick, and the guest leaves or the host closes with `netcode.files_changed`. The two sides never go on with different rules.

Who lacks an optional pack that the host plays with, or has one more, cannot join. The answer names the pack and says to get it.

### Checked

- `content-chaos` in `compat/checks.toml` (`packages/content`, tests named `chaos:`): a source that is cut, changed, swapped, of another build or a link; a full disk, no permission and a source that goes away, each of which goes on by itself; a byte that changes on the way; two copies of the game; and 300 runs with faults by chance. In all of them the game never reads a wrong byte, and all packs come in the end. The power goes after each write of a run, and the next start finds nothing wrong and brings the pack.
- `packages/content`, tests named `thread:`: a worker on a real thread and a real disk beside the frames of a game. A frame in which a pack is on its way takes no heap.
- `dev_proof --mods`: a new game with an optional pack and its `app/` as `sausage new` made it plays without the pack, takes it from the player's folder, and throws away one with a wrong bit and says so.
- `dev_proof --packs`: a program that `sausage build` made gets a pack while it runs, throws away one with a wrong bit and one that was changed after it came, and has it at the next start. `sausage dev --simulate-missing hats:4` lets it come after 4 seconds.
- `packages/runner`: a pack that goes ends a recording and a loop and empties the past, an edit and a cosmetic pack do not, and a take is refused until the pack is back.
- `examples/sandbox_netcode`, `packs_tests.blood`: over `netlab`, a guest with `hold_sim` plays on while a pack with rules arrives and has it afterwards, one without leaves with `netcode.files_changed`, one that has the pack before the host does is told so, and one with a cosmetic pack plays.
- `packages/sdl3`: the loader's threads find a pack that goes bad after it was looked at, as they compare each piece with its SHA-256 whenever they read it. So a forged `.seen` gains nothing.

### How long a game stands still when a pack arrives

`loader.follow(files)` does all of its work in the frame that calls it. Measured in a release build on a Ryzen 9 7950X with other work beside it, from `tend` to the end of `follow`:

| Files that the game had | Files in the pack | Median | Worst | `stage` | `publish` | Arrivals |
| --- | --- | --- | --- | --- | --- | --- |
| 10 | 10 | 0.18 ms | 0.25 ms | 0.14 ms | 0.04 ms | 20 |
| 1,000 | 1,000 | 3.2 ms | 5.2 ms | 2.1 ms | 1.1 ms | 20 |
| 1,000 | 10,000 | 29 ms | 73 ms | 20 ms | 10 ms | 10 |
| 10,000 | 10 | 10 ms | 33 ms | 8.9 ms | 1.6 ms | 10 |
| 1,000 | 100,000 | 556 ms | 707 ms | 411 ms | 121 ms | 3 |
| 1,000 | 64, 1 GiB together | 5.6 ms | 5.6 ms | 2.5 ms | 3.3 ms | 2 |

`stage` and `publish` are medians too. All other frames, while the pack was on its way, took 0.003 ms or less in the median and 0.5 ms at worst. The number of files counts, and not their size. The files that the game has already count as well, because the list of all files is made anew.

Where the time goes, as the best of 7 runs of each step alone:

| Step | 1,000 and 1,000 | 1,000 and 10,000 | 10,000 and 10 |
| --- | --- | --- | --- |
| Read and check the table of the new pack | 0.63 ms | 8.2 ms | 0.01 ms |
| Lay the packs over each other, sort, make the list | 0.57 ms | 3.6 ms | 3.4 ms |
| `sim_digest` over all names | 0.29 ms | 1.7 ms | 1.5 ms |
| One copy of the list, for the loader | 0.06 ms | 0.35 ms | 0.31 ms |

The rest is mostly in `publish`: the loader opens the new pack a second time in C, and checks its table once more.

**It stays in the frame for now.** For 1,000 files and more it is over the 2 ms that we wanted, but to move it to the worker is no small change. To move only the opening, in Blood and in C, would bring the median for 1,000 files below 2 ms. It would not help 10,000 files, or a small pack in a large game. So the whole next generation has to be made on the worker:

1. `Library.stage_packs` is split in three. The game's thread copies what the worker needs: the catalog, the tables of the open packs (0.05 ms for 11,000 files) and the rules for mods. The worker makes the generation. The game's thread takes it, if its generation, its lost packs and `hold_sim` are still what they were; otherwise the worker starts again.
2. Open files belong to the thread that opened them (`std.hot`). The game's thread opens the pack itself, and compares that it is the file that the worker read.
3. The loader in C gets the new pack from the worker. It needs a mount that is not listed yet, as `loader_publish` drops each one that it is not told of.
4. Mods are laid over the packs again for each generation. That part reads and changes the library in many places, and has to move along.
5. `follow` says false until the worker is done, and the pack stays `Arrived` until then.

What stays in the frame is a copy of the list and the release of the old one: by the numbers above less than 1 ms for 11,000 files. That is an estimate, and was not built. The largest game here has 110 files. Until one has thousands, it can call `follow` when a long frame does not show, as `sausage guide delivery` says.

### Not done, or not seen

- **On Windows and macOS** nothing of this has run. No file is renamed over another one that a game reads, and one that is open and cannot be removed stays until the next start.
- **No power cut on a real disk.** The disk in that test is simulated (`std.sim.SimDisk`). The test does not notice when the copy is not written through to the disk before it gets its name: the game compares every piece again when it reads it, so it would only fetch the pack once more.
- **`loader.follow` opens a new pack while the game waits** (see above).
- **The start reads a pack without its note in whole,** which takes about a second and a half for a gigabyte. That happens when the worker had no time to write the note.
- **A new game takes packs, and does not fetch them.** The user decided that new games look for optional packs by themselves: `app/` of `sausage new` has `assets.Session.open_own(start.mods(folders), start.later_packs(folders))`. So a pack that is in the player's folder is taken at the next start. To bring one there while the game runs, a game adds `packages/content` to its `app/`. A game made before stays as it is. In a game without optional packs the folder is never read.
- **`sausage loop run` and `sausage test`** know neither `--mods` nor `--simulate-missing`. A take that needs one of them is refused there.
- **Steam** is slice 5. `packages/steam` cannot name `packages/content` without getting `assets` along with it, so its `steam.Content` needs a small part in `app/` that joins the two, or the service has to move to `packages/platform`. [Slice 5](#as-built-slice-5) took the first.

## As built: slice 5

Slice 5a. A pack can be sold as a DLC on Steam, and a player can choose mods in the Steam Workshop. Both arrive while the game runs. `sausage guide delivery` tells how to use it. **Nothing of this has met the real Steam or its SDK**: see [what is not verified](#what-comes-from-documentation-only).

**Where it is.** `packages/steam`: `steam.Content` (DLC, items, folders and news), a part of the shim with a queue of its own, and the stand-in for Steam that plays all of it. `packages/content`: the service `Store`, and `Shop`, which makes `Delivery` and mods out of any store (`store.blood`, `shop.blood`, `porter.blood`). `packages/cook`: `[steam.packs]`, whose ids go into the catalog. `packages/assets`: three small additions, named below.

### How a game joins the two

The rings leave two ways. **We took the small part in `app/`**, a layer of about 25 lines, `SteamShop`, that puts `steam.Content` into the words of `content.Store`. `sausage guide delivery` has it, and a test compares it with the lines that `dev_proof --steam` builds and plays.

- To move the service to `packages/platform` would break Rule A of [ADR 0074](0074-core-and-optional-modules.md): an optional module, which a shop is, has its service in its own package. All games would have it in the core, also those that sell nothing. `content.Delivery` would get another name, and each game that uses slice 4 would have to change.
- The part in `app/` changes nothing for a game that does not use Steam. `packages/steam` still does not know `assets`, and `packages/content` does not know Steam.
- `app/` is where a game already joins its packages (`steam.Live`, `steam.Awards`, `steam.Cloud`), and the only place that may name both.
- **What lies in the layer is as little as we could make it:** six functions that rename fields. All that can go wrong, such as waiting, asking again, and copying and checking mods, is in `content.Shop`, with its tests, and works for another store too.

### What differs

1. **There are two services.** `content.Delivery` is what a game asks. `content.Store` is what a store can tell. `Shop` stands between them.
2. **A mod is copied, and never read where Steam has it.** The ADR wanted to read the item while no update is in progress. But Steam may begin one at any moment, and nobody can hold it back. So a thread copies the one `.patty` of an item to `workshop/` in the player's folder of mods. The copy counts only when all of its bytes were checked and Steam said twice afterwards that this version still stands. An update of an item never touches an open file, and without a network the mods are still there. It costs the room on the disk a second time.
3. **After that it is a mod like any other.** `assets` opens it with the limits for strangers, and applies `[content.mods]`, the order and the list of refusals. An item with no pack, with two, with a link instead of a file, from before Steam had folders, or larger than a mod may be is refused by name.
4. **A new version never replaces the last good one until the game takes it,** whether it is damaged or the rules of the game refuse it. Only `assets` can say the second, as it depends on the other mods too. So the last good version stays in `index.json` as the spare of the new one. When a set of files is made and nothing of the new version can be taken, the spare is used in the same step, also at each next start. The new one is looked at again when the other mods or the game change, such as when a mod comes that it needs. The refusal is told once in each run. A new version of which only some files are refused is taken without those, as any mod is.
5. **Paths from Steam are checked:** from the root of a disk, with no `..`, no control characters, and 4096 bytes at most.
6. **`Stalled(Paused)` is a guess.** Steam does not say that it holds a download back. A pack that got no byte for 10 seconds counts as stalled, and the game asks for it again, less and less often.
7. **`Corrupt` with `content.not_as_bought`** when Steam says "installed", and the file beside the program is missing or cannot be used. One of another build is `NeedsUpdate`.
8. **The functions are optional in the shim.** A library that lacks one of them opens all the same. Then there is no DLC, or no Workshop, and `Content.why()` names what is missing. Before, any missing function closed all of Steam.
9. **The two interfaces are looked for in a range of versions,** as the documentation shows old numbers: `SteamAPI_SteamApps_v008` to `v040`, and `SteamAPI_SteamUGC_v015` to `v060`.
10. **The queue has 64 places.** News of the same thing are one. When there are more, all of it becomes one `LookAgain`, and the game asks for the whole state. So a lost word costs nothing. News of other games are dropped and counted.
11. **`[steam.packs]` takes a number too:** `hats = 5010` is `hats = { dlc_app_id = 5010 }`. A patch has the id of its pack. A pack that is not optional cannot have one (`pack.bad_store_id`).
12. **In `packages/assets`:** `store_id` in the catalog and in `LaterPack`; `ModSource.also`, for mods that lie deeper in the folder, and `ModSource.spares`, the version to use when the game refuses one of them; `Session.also_mods`, to change both while the game runs; and `Session.generation` and `Session.mods`, to see what came of it.

### What comes from documentation only

There was no Steamworks SDK on the machine. All was written after [Valve's public documentation](https://partner.steamgames.com/doc/api), and the shim is tested against our own stand-in, which includes the same header. So a wrong declaration does not show in any test. `bun tools/steam_sdk_check.ts SDK` compares each of these, and had to pass before the merge into `main` (slice 5b).

**It passed on 2026-12-26 with SDK 1.65, and nothing below was wrong.** The headers were compiled on Linux and on Windows, and the libraries for Linux, Windows and macOS have every function. The headers were not compiled on macOS, which has the packing of Linux. No Steam was started. SDK 1.65 has `SteamApps_v009` and `SteamUGC_v021`, which are in the ranges.

| What | From where |
| --- | --- |
| Names, parameters and results of the 10 functions; the fields of the callbacks; the bits of `EItemState` | documentation |
| The numbers of the callbacks: `DlcInstalled_t` 1005, `ItemInstalled_t` 3405, `DownloadItemResult_t` 3406, `UserSubscribedItemsListChanged_t` 3418 | **from memory**, the documentation has none |
| Sizes and places of the fields: packed by 4 on Linux and macOS, by 8 on Windows | **by the rule for Steam's other callbacks**, the documentation has none |
| The versions of `ISteamApps` and `ISteamUGC` in SDK 1.65 | **not known**, so a range is tried |

If the number of a callback is wrong, the news do not arrive. The game then still finds out within a quarter of a second, as it also asks for the state.

### Checked

- `steam-content` in `compat/checks.toml` (`dev_proof --steam`): a game that `sausage build` made, over the stand-in. In one run it shows its own picture, then that of the DLC, then that of a mod, then that of the mod's new version. Without Steam the next start has both from its first frame. A pack that is not owned is not asked for, and without the library the game plays and says why there is no shop.
- `packages/steam`, also with the address sanitizer (`steam-asan`): not owned, a download with its progress, one that stands still, news of other games, too late or too many, more items than there is room for, an update in the middle, and a library that lacks a function.
- `packages/content`, tests named `shop:`: each state of a pack; a wrong file beside the program; a pack with rules that waits for `hold_sim`; and for mods an update while the copy is made, a damaged version, one that the rules refuse, also over a restart, a file at the limit of 2 GiB, one byte over it, and one that grows while it is copied, ten kinds of items that are no mod, a disk that is full or fails at each step, two copies of the game, more than 256 mods, and an index that somebody changed. Frames in which nothing happens take no heap, and one test has a real thread and disk.

### Not done, or not seen

- **A real account and a real download.** `Stalled(Paused)` and the place where Steam puts a depot's file have to be seen there first.
- **On Windows and macOS** nothing of this has run; only the declarations were compared, as above.
- ~~A pack beside the program from another build stops the start, and so does one without its patch.~~ An optional one is left out now, [see below](#an-optional-pack-of-another-build).
- **To make and upload items** is not in this slice.

### An optional pack of another build

Decided by the user on 2026-12-26. A store may update a game and its DLC one after the other. A start in between failed with `content.build_mismatch`. **Now an optional pack of another build is left out, and the game starts.** The same goes for one whose patch is missing (`content.missing_pack`), as an update that adds a patch to a DLC leaves it for a moment. A pack that the game cannot do without still stops the start, and so do its patches.

- **What counts as such a pack:** a sound pack with the right id and another digest than the catalog names, beside the program; or a file in the player's folder that has the name of another build's pack. A pack that is damaged, or has another id than its name says, is judged as before. So is one in the player's folder with the name of the right pack and other bytes: it is thrown away.
- **A missing patch** is looked for after the pack is seen to be the right one, as a pack of another build has other patches. A patch alone is nothing wrong: the player may not have its pack. A patch beside the program that was taken stays open while the game runs, also when its file goes. When one goes from the player's folder, its pack goes with the next set of files.
- **It counts as a pack that is not there.** `stat` says `Unavailable` with its `pack_id`, a batch of `AssetStore` is `Waiting`, and its files are in no digest that online players compare. A patch of another build takes its pack along, and a pack those that need it.
- **It is told once,** as a warning with the code `content.build_mismatch` or `content.missing_pack`, in `pack_problems`, `take_pack_problems` and the view of the files. It goes from there when the right pack is taken. In the player's folder a missing patch is told at a start only: later it may be on its way. The message has the build of the game and both digests. It cannot name the build of the pack: a pack does not say it, so that it stays the same until its own assets change.
- **`Delivery` says `NeedsUpdate`,** over `LocalDelivery` and over `Shop`, also when there is nowhere to get the right one from. Over `LocalDelivery`, one that lacks only a patch has the bytes of the patch, and asking for the pack brings that. `Shop` does not ask the store for a pack that is installed. It looks at the file again when the store has it anew, and else after 2 seconds, then less and less often, up to about a minute.
- **The right pack is taken like any other that comes,** without a restart, from beside the program or from the player's folder. When the right one is in the player's folder, one of another build beside the program does no harm, and nothing is told.
- `packages/assets`: `Session.needs_update(id)` and `update_problem(id)`, for who brings packs. The tests are named `other build:` and `missing patch:`, and `dev_proof --packs` plays it with real files.
