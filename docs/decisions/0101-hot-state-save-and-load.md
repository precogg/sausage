# ADR 0101: `core.HotState` Owns Binary Save and Load

- **Date:** 2026-12-26
- **Status:** Accepted
- **Accepted:** 2026-12-26, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0010](0010-record-and-loop.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0043](0043-show-and-data-assets.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0084](0084-headless-replay.md)
- **Amends:** [ADR 0002](0002-hot-state-and-checkpoint-spine.md), [ADR 0005](0005-hot-reload-seam-as-built.md), [ADR 0008](0008-build-run-dev.md), [ADR 0018](0018-unified-time-timelines-and-feel.md), [ADR 0077](0077-events-that-every-reader-hears-once.md); and (in Slice 3, if Open Question 3 is accepted) [ADR 0025](0025-camera-rig.md), [ADR 0032](0032-core-math-geometry-and-rng.md), [ADR 0059](0059-shared-focus-dialogs-and-headless-navigation.md), [ADR 0066](0066-text-paint-and-keyed-motion.md), [ADR 0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md), [ADR 0081](0081-blueprints-and-scenes.md), [ADR 0082](0082-navigation-and-pathfinding.md), [ADR 0093](0093-visual-editor.md)

## Open questions (all answered as recommended)

1. **Integer encoding — `bind.Pack`-compatible varints vs. Hybrid (varint lengths/tags + fixed-width LE ints)?** Matching `bind.Pack` byte-for-byte (ULEB128 for `u16..u64`/lengths/tags, ZigZag+ULEB128 for `i8..i64`, fixed LE for `f32`/`f64`, no framing prefix) keeps existing `take.json` files, `sfx.Bank.save` snapshots, `world.Events` hashes, `packages/host`, and `packages/runner` C fixtures working untouched with exact 0-byte size parity. Hybrid is slightly simpler on fixed ints, but breaks byte compatibility with existing takes and enlarges sparse-int states by ~1.5–3×. *(Recommended: `bind.Pack`-compatible varints, benchmarked against `bind.Pack` in Slice 1.)*
2. **Switch `world.Events.emit` from `bind.Pack` to `core.HotState` in Slice 2?** Doing so removes the last remaining `bind.Pack` bound on game-defined types (`Events<E>` facts) with identical serialized bytes and hashes, and preserves `@budget(max_heap_allocs: 0)` for allocation-free `Copy` facts when `e.scratch` and log capacity are sufficient. *(Recommended: yes.)*
3. **Remove `bind.Pack` derives from engine packages in Slice 3 (breaking for consumer games still deriving `bind.Pack` on engine types) or keep them indefinitely?** Through Slices 1–2, engine types retain `bind.Pack` so ordinary three-derive consumer states compile untouched while migrating. Removing them in Slice 3 drops compile overhead and third-derive maintenance across 360+ engine types, but breaks any consumer game until it drops `bind.Pack` first. *(Recommended: yes, gated on the initial consumer and the in-repo games and examples dropping `bind.Pack` first.)*
4. **Add `Map<str, T>` support to `HotState` now or defer?** `std.Json` implements `Map<str, T>`, while `HotState` currently covers `bool`, `u8..u64`, `i8..i64`, `f32`, `f64`, `str`, `Vec<T>`, and `Option<T>` (and no engine package puts a `Map` in `HotState`). Adding `Map<str, T>` requires sorting keys on `save` for determinism. *(Recommended: defer until a game needs it.)*

## Context

### The problem in Sausage

Every type reachable from a game's `GameState` currently derives three traits ([ADR 0005](0005-hot-reload-seam-as-built.md)):

```blood
@derive(std.Json, bind.Pack, core.HotState)
```

Once a game's state tree grows large enough, deriving `bind.Pack` on the root struct fails to compile:

```text
step_budget_exceeded: after 2000001 steps (Pack_for_GameState)
```

An early consumer hit this limit on Blood `0.0.19` with 186 types and 1,372 fields (~1,970,000 steps against the 2,000,000-step `@budget(max_steps)` in Blood's `std/bind/pack_derive.blood`), forcing fields to be bit-packed just to keep building. Grouping fields into nested structs does not help: because `bind.Pack` is designed for untrusted input, its deriver (`record_cost_in` → `field_cost_in` in Blood `0.0.23`, even with per-definition memoization) performs transitive compile-time cost analysis over the **entire reachable type graph** from the root instead of emitting one local call per direct field.

Code-verified facts before migration (Blood `0.0.23`, pinned in `workspace.blood`):

- **Same bottleneck in Blood `0.0.23`:** `bind.Pack` still hits its 2,000,000-step budget on large state trees (verified on a 261-type, 1,700-field state), whereas `std.Json` and `core.HotState` emit O(direct fields) calls and stay far below `derive_hot_state`'s 8,000,000-step budget (under 100,000 steps per type even on the consumer's development state).
- **Hidden 16 MiB cap in `bind.Pack`:** [`core.unpack_state`](../../packages/core/src/hot_codec.blood) calls `bind.reader(bytes)?`, which enforces `bind.MAX_PACK_BYTES = 16_777_216` (16 MiB), even though [`packages/host/src/session.blood`](../../packages/host/src/session.blood) accepts up to `MAX_BYTES - 1` (`0x0FFF_FFFF`, 256 MiB − 1, since `hot_save` returns `n + 1`).
- **Near-total overlap with `HotState`:** In `packages/`, there are 370 `core.HotState` and 372 `bind.Pack` derive declarations including CLI templates (363 / 365 excluding templates). The 2 without derived `HotState` are `time.Machine<S>` ([`machine.blood`](../../packages/time/src/machine.blood)) and `options.Bundle<G>` ([`sections.blood`](../../packages/options/src/sections.blood)), both of which already have manual `impl core.HotState`. Together with `input.SeatManager` ([`view.blood`](../../packages/input/src/view.blood)), `nav.AreaCosts` ([`types.blood`](../../packages/nav/src/types.blood)), `ui.TextBuf` and `ui.Writing` ([`text_box.blood`](../../packages/ui/src/text_box.blood)), there are **6 manual `HotState` impls** outside `core`.
- **All engine callers of `bind.Pack`:**
  - [`packages/core/src/hot_codec.blood`](../../packages/core/src/hot_codec.blood) (`pack_state`, `unpack_state`) and [`packages/core/src/hot_guest.blood`](../../packages/core/src/hot_guest.blood) (`hot_save`, `hot_load`, `hot_show_load`, private `read_packed`).
  - [`packages/sfx/src/bank_view.blood`](../../packages/sfx/src/bank_view.blood) (`Bank.save` / `Bank.restore`) already routes through `core.pack_state` / `core.unpack_state` (wrapped with its own bank key and `wyhash` checksum), and `BankState` ([`bank_state.blood`](../../packages/sfx/src/bank_state.blood)) already derives `core.HotState`.
  - [`packages/world/src/events.blood`](../../packages/world/src/events.blood) (`Events.emit`) calls `bind.Pack.pack` into `e.scratch: Vec<u8>` to hash `(tick, fact)` with `xxh64` for rewind detection (tested with `@budget(max_heap_allocs: 0)` in [`events_tests.blood`](../../packages/world/src/events_tests.blood)).
  - Generic test helpers in [`packages/time/src/time_tests.blood`](../../packages/time/src/time_tests.blood) and [`packages/camera/src/camera_tests.blood`](../../packages/camera/src/camera_tests.blood) bound `survives<T: std.Json + bind.Pack + core.HotState>`.
- **Persisted checkpoints and C test fixtures:** `TakeFile` ([`packages/runner/src/tape.blood`](../../packages/runner_core/src/tape.blood)) writes `host.Checkpoint { tick, layout, packed, text, outside }` to `take.json` on disk; [`packages/host/src/session.blood`](../../packages/host/src/session.blood) treats `packed` as opaque bytes and checks `layout` equality before calling `HOT_SAVE_PACKED`. The runner's C fixtures ([`packages/runner/tests/game.c`](../../packages/runner_core/tests/game.c), [`packages/runner/tests/tex.c`](../../packages/runner_core/tests/tex.c)) advertise `HOT_ABI = 3` and save raw `sizeof g_state` bytes. Matching `bind.Pack`'s exact byte encoding keeps all of these compatible with zero host, runner, or fixture changes.
- **Zero-sized types and recursion limits:** `options.Empty {}` ([`packages/options/src/sections.blood`](../../packages/options/src/sections.blood)) has zero fields and derives `core.HotState`, so `Vec<Empty>` writes 0 bytes per element. Furthermore, Blood `0.0.23`'s `std.meta.recursive(s)` only detects direct enum variant fields whose type is literally `Self`, not container-mediated cycles like `struct Tree { kids: Vec<Tree> = [] }` or `Vec<Option<Self>>`.
- **Blood `0.0.23` primitives verified:** `std.meta` supports `StructInit`, `EnumInit`, `Field`, `Match`, `Propagate`, `Move`, `variant_bind_pat`, `is_positional`, `positional_variant`, and `instance_item`; `std.mem.size_of<T>()` is an intrinsic; `std.Vec<u8>` provides `push_byte`, `push_u16_le`, `push_u32_le`, `push_u64_le`, `push_bytes`, and `push_str`; `std.bytes.load_u32_le` / `load_u64_le` are intrinsics.

### What other engines and serialization ecosystems do

| System | Approach | What developers complain about / what breaks | What Sausage adopts or rejects |
|---|---|---|---|
| [Bincode](https://github.com/bincode-org/bincode) (2.x) / [Postcard](https://github.com/jamesmunns/postcard) | Shallow per-type derive (`Encode`/`Decode` or `serde`); varint ints + fixed LE floats; Bincode 2 adds native derives to cut `serde` compile time | Preallocating `Vec::with_capacity(untrusted_len)` caused OOM panics; unbounded element growth (`Vec<Vec<()>>`, `Vec<Option<Large>>`) causes multi-GB allocation amplification unless an aggregate memory budget is charged | **Adopt:** shallow per-type codegen, varint ints + exact LE float bits, cautious 1 MiB preallocation + aggregate `size_of<T>()` logical-size budget + empty-item & depth budgets |
| [Serde](https://github.com/serde-rs/serde) + [Bevy Reflect](https://docs.rs/bevy_reflect/latest/bevy_reflect/) | Reflection + serialization derives on components/resources | Stacking multiple derives (`Reflect` + `Serialize`/`Deserialize` + `Archive`) on large state structs slows incremental builds; `serde` caps initial `Vec` preallocation at 1 MiB (`size_hint::cautious`) | **Adopt:** consolidate onto two derives (`std.Json`, `core.HotState`) and 1 MiB cautious initial preallocation cap |
| [rkyv](https://github.com/rkyv/rkyv) ([docs](https://rkyv.org/)) | Zero-copy archived binary buffer with layout validation | Extra `Archive` mirror types and proc-macro compile weight; validation complexity | **Reject for now:** Tier 2 swaps are bounded by rebuild time (~0.2–1.3 s), and zero-copy mirror types would leak into every Ring 0 struct |
| [Unity Domain Reload](https://docs.unity3d.com/Manual/ConfigurableEnterPlayMode.html) & [Unreal Live Coding](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-live-coding-to-recompile-unreal-engine-applications-at-runtime) | Reloading managed assemblies or patching C++ `.cpp` bodies | Adding/reordering fields corrupts or resets live state or forces a full editor restart; unserialized fields vanish silently | **Keep Sausage's two-tier model** (derived exact-layout binary + JSON migration on layout diff), never hand-maintained root serializers |
| [Factorio](https://www.factorio.com/blog/post/fff-408) (large-state sim) | Partitioned 32×32 chunks with dirty tracking; experimental Unix `fork()` COW non-blocking autosave | Multi-hundred-MB mutable worlds cannot be deep-copied synchronously at 60 Hz; `fork()` COW is platform-specific and memory-heavy | **Leave the door open:** wrap writer/reader state in `HotWriter`/`HotReader` with unframed per-type payloads so future sliced reload (Tier 2.5) and dirty-tracked COW chunks build directly on `HotState` |

**Thin evidence:** Linux x86-64 only so far (macOS/Windows reload proofs untested with the new codec). Slice 1 also calls for direct validation against a consumer game.

## Decision

Extend `core.HotState` to own exact-layout binary serialization (`save` and `load`) alongside `describe`, with a shallow per-type `@deriver`, encoding the exact same wire bytes as `bind.Pack` and removing `bind.Pack` from the hot-state contract.

### Ring, module tier, and reload tier placement

| Package(s) | Ring (`AGENTS.md`) | Module tier ([ADR 0074](0074-core-and-optional-modules.md)) | Role in this ADR |
|---|---|---|---|
| `packages/core`, `packages/world`, `packages/time` | Ring 0 (`caps: []`, zero `needs`, zero FFI) | Core | Trait, `HotWriter`/`HotReader`, deriver, codec (`core`); `Events.emit` (`world`); manual `Machine<S>` impl (`time`) |
| `packages/nav` | Ring 0 (`caps: []`, zero `needs`, zero FFI) | Optional | Manual `AreaCosts` impl |
| `packages/input`, `packages/ui`, `packages/options`, `packages/sfx` | Ring 1 (zero `allow_ffi`) | Optional | Manual impls (`SeatManager`, `TextBuf`, `Writing`, `Bundle<G>`); `sfx.Bank` switches automatically via `core.pack_state` |
| `packages/cli` | Ring 1 (zero `allow_ffi`) | Dev | Templates, guides, and tests updated to `@derive(std.Json, core.HotState)` |
| `packages/host`, `packages/runner` | Ring 2 (`allow_ffi`) | Dev (never shipped) | **Untouched** (`HOT_ABI` stays `3`; `packed` remains opaque; C fixtures `game.c` and `tex.c` continue passing unchanged) |

- **Reload tier ([ARCHITECTURE.md](../ARCHITECTURE.md)):** Tier 2 exact-layout binary handoff (replaces `bind.Pack` with identical wire bytes). Tier 3 migrating reload (`std.Json`) is unchanged.

### 1. Trait, `HotWriter`, and `HotReader` (`packages/core/src/hot_state.blood`)

```blood
/// Maximum encoded state length accepted by `unpack_state` (256 MiB - 1, matching `host.MAX_BYTES` with `n + 1`).
pub const MAX_HOT_BYTES: u64 = 0x0FFF_FFFFu64
/// Default aggregate logical decoded-size budget (1 GiB, above `bind.Pack`'s work-equivalent wide-struct limits).
pub const MAX_HOT_ALLOC: u64 = 0x4000_0000u64
/// Default zero-byte element work budget (well above `bind.Pack`'s 1,048,576 so nothing it accepts is refused).
pub const MAX_HOT_EMPTY: u64 = 16_777_216u64
/// Maximum container/record nesting depth during `load` and `describe` (matches `bind.Pack`).
pub const MAX_HOT_DEPTH: u32 = 200u32
/// Initial cautious `Vec` preallocation cap per container (1 MiB, matching `serde`).
priv const MAX_PREALLOC_BYTES: u64 = 1_048_576u64

pub struct HotWriter {
    pub bytes: Vec<u8> = []
    /// Symmetric checkpoint-limit accounting (0 = ok; non-zero flags byte/alloc/empty/depth limit hit).
    priv alloc_used: u64 = 0u64
    priv empty_used: u64 = 0u64
    priv depth: u32 = 0u32
    priv limit_hit: u8 = 0u8
}

@derive(Copy, Eq)
pub struct HotReader {
    pub at: u64 = 0u64
    priv alloc_budget: u64 = MAX_HOT_ALLOC
    priv empty_budget: u64 = MAX_HOT_EMPTY
    priv depth: u32 = 0u32
    priv max_depth: u32 = MAX_HOT_DEPTH
}

pub trait HotState {
    fn describe(path: str, mut out: Vec<str>)
    fn save(x: Self, mut out: HotWriter)
    fn load(bytes: [u8], mut r: HotReader) -> Self from {} fails { std.Malformed }
}
```

- **Why `HotWriter` instead of raw `Vec<u8>` or `buf<u8>`:** Wrapping `bytes: Vec<u8>` keeps zero-allocation buffer reuse (`std.mem.take(mut e.scratch)` in, `move w.bytes` out) and `std.Vec.push_*` ergonomics, carries symmetric save-side limit tracking so `hot_save` refuses to publish a checkpoint that `hot_load` would reject (preserving `Session.safe` on `Session.checkpoint` refusal), and lets a future ADR add copy-on-write chunk context to `HotWriter` and `HotReader` without breaking any `HotState` impl signature.
- **Why `from {}` on `HotState.load`:** Declared on the trait method (not `ImplFn`), guaranteeing decoded values own their memory and never borrow from `bytes`.
- **Constructors & configurable test limits:**
  - `HotReader.new(bytes: [u8]) -> HotReader fails { std.Malformed }` (checks `bytes.len() <= MAX_HOT_BYTES`).
  - `HotReader.with_limits(bytes: [u8], max_bytes: u64, alloc_budget: u64, empty_budget: u64, max_depth: u32) -> HotReader fails { std.Malformed }` so tests can exercise every limit with small inputs.
  - `HotWriter.checked_limit(w: HotWriter) -> bool` returns whether `save` stayed within `MAX_HOT_BYTES`, `MAX_HOT_ALLOC`, `MAX_HOT_EMPTY`, and `MAX_HOT_DEPTH`; `hot_save` checks this before exposing bytes (leaving `Session.safe` untouched on refusal).
- **Zero dependency on `bind`:** All helpers live in `packages/core/src/hot_state.blood` using Ring 0 `std` intrinsics (`std.f32.to_bits`/`from_bits`, `std.f64.to_bits`/`from_bits`, `std.bytes.load_u32_le`/`load_u64_le`, `std.mem.size_of`).

### 2. Wire format (byte-for-byte compatible with `bind.Pack`, bounded, zero-trap)

Every supported type encodes identically to Blood `0.0.23`'s `bind.Pack`, with **no container magic prefix** in v1:

- **Why byte-for-byte parity with `bind.Pack` (and no `SHS1` prefix):**
  - Existing `take.json` files on disk, `sfx.Bank.save` snapshots, and `world.Events` hashes continue working bit-for-bit with zero migration loss (including `NaN`/`±inf`), zero magic-byte collision risk against arbitrary first-field bytes, and zero changes to `packages/host`, `packages/runner`, or its C fixtures (`game.c`, `tex.c`).
  - **Future format evolution (`SHS2`):** Whenever a future ADR introduces a new binary format (such as framed per-slice Tier 2.5 or COW chunks), `layout_of` appends a codec version line (e.g. `codec: 2`). `host`'s existing `layout` comparison then routes older v1 takes cleanly to Tier 3 JSON with zero magic-byte ambiguity.
- **Top-level codec (`pack_state` / `unpack_state`):** `pack_state` encodes via `HotWriter` and returns `Vec<u8>`. `unpack_state` checks `bytes.len() <= MAX_HOT_BYTES`, creates `HotReader.new(bytes)?`, decodes `T`, and fails `std.Malformed { at: r.at }` if `r.at != bytes.len()`. Every read helper checks `r.at <= bytes.len()` and `width <= bytes.len() - r.at` (overflow-safe) before indexing, even if a caller mutates `pub r.at`.
- **Per-type encodings:**
  - `bool`: 1 byte (`0u8` = `false`, `1u8` = `true`; `> 1u8` fails `std.Malformed`).
  - `u8`: 1 raw byte.
  - `u16`, `u32`, `u64`: canonical ULEB128 varint (rejects overlong encodings where a continuation terminates in `0x00`, rejects >10 bytes or 10th byte `> 1u8`, range-checks `u16`/`u32`).
  - `i8`, `i16`, `i32`, `i64`: unsigned bitwise ZigZag (`let u = x.to_u64(); (u << 1u64) ^ 0u64.wrapping_sub(u >> 63u64)` after sign-extending to `i64` — safe for `i64.MIN` without signed-overflow traps) + canonical ULEB128, range-checked to each signed width. (Using ZigZag varint for `i8` matches `bind.Pack` byte-for-byte.)
  - `f32`: 4 bytes little-endian from `std.f32.to_bits` / `std.f32.from_bits` (exact bits: preserves `-0.0`, `±inf`, and quiet/signaling `NaN` payloads).
  - `f64`: 8 bytes little-endian from `std.f64.to_bits` / `std.f64.from_bits` (exact bits).
  - `str`: canonical ULEB128 byte length `len`; `load` checks `len <= bytes.len() - r.at`, charges `r.charge_alloc(len)?`, advances `r.at`, and decodes via `std.text.from_utf8_slice`, remapping `Malformed.at` to `start + err.at`.
  - `Option<T>`: `r.enter()?` / `r.leave()`; 1 byte tag (`0u8` = `.None`, `1u8` = `.Some(v)` followed by `v`; `> 1u8` fails `std.Malformed`).
  - `Vec<T>`: `r.enter()?` / `r.leave()` (matching `save` depth accounting); canonical ULEB128 element count `len`, followed by `len` elements. On `load`:
    1. Compute `elem_cost = std.num.max(std.mem.size_of<T>(), 1u64)`.
    2. **Aggregate logical decoded-size budget (overflow-safe):** check `len <= r.alloc_budget / elem_cost`, then deduct `len * elem_cost` from `r.alloc_budget` (bounds logical decoded size; `Vec` doubling capacity can add up to 2× overhead in RAM, stopping multi-GB `Vec<Vec<Empty>>` and `Vec<Option<4 KiB>>` amplification before allocating).
    3. **Cautious initial preallocation:** `let rem = bytes.len() - r.at; let cap = std.num.min(len, std.num.min(rem, MAX_PREALLOC_BYTES / elem_cost)); let out = Vec.with_capacity<T>(cap)` (so truncated streams never preallocate >1 MiB before hitting EOF).
    4. For each element, record `before_at = r.at` and `before_empty = r.empty_budget`, decode `item`, and if `r.at == before_at` charge `1u64 + (before_empty - r.empty_budget)` (capped against underflow) from `r.empty_budget` (failing `std.Malformed` when exhausted) so nested empty records also account for their inner work.
  - **Bulk fast path for `Vec<u8>` fields:** `core.hot_save_u8_vec` enters/leaves depth, accounts for `len`, and writes `varint(x.len())` + `out.bytes.push_bytes(x.view_of())`; `core.hot_load_u8_vec` shares the exact same `hot_enter(mut r)?` / `hot_leave(mut r)` frame, reads `len`, checks `len <= bytes.len() - r.at`, charges `r.charge_alloc(len)?`, copies `bytes[start..end].to_vec()`, and advances `r.at = end`. Wire bytes and depth behavior are identical to `Vec<u8>` element-by-element while avoiding per-byte loops on `NavGrid` and `FlowField` (matching `bind.Pack` speed on 8 MB byte buffers).
  - **Structs:** `r.enter()?` / `r.leave()` (and symmetric writer depth tracking); fields written and read in declaration order with no per-field tags. Empty structs emit 0 bytes.
  - **Enums:** `r.enter()?` / `r.leave()`; canonical ULEB128 variant index (`0..variants.len()`) in declaration order, followed by the variant's fields in declaration order; out-of-range indices fail `std.Malformed`.
- **Trust & integrity boundary:** `HotState.load` guarantees **structural validity, bounded logical decoded memory, bounded depth, and zero traps** on arbitrary damaged bytes. Like `bind.Pack`, it does not add a checksum of its own: a single-bit flip between two valid scalar values remains syntactically valid. Subsystems that require integrity verification across storage keep their own checksums (as `sfx.Bank.save` already does with `wyhash`).

### 3. Shallow deriver (`derive_hot_state`) and cycle-safe `describe`

`derive_hot_state` keeps `@budget(max_steps: 8000000)` and never inspects inside nested named field types:

- **Declared `uses`:** `@deriver(core.derive_hot_state, uses: [...])` includes `std.Malformed` plus `core`'s helper functions (`hot_line`, `hot_field`, `hot_variant`, `hot_depth_exceeded`, `hot_write_tag`, `hot_read_tag`, `hot_enter`, `hot_leave`, `hot_save_enter`, `hot_save_leave`, `hot_bad`, `hot_save_u8_vec`, `hot_load_u8_vec`).
- **Compile-time guards:**
  - Refuses self-recursive types via `std.meta.recursive(s)` **and** recursively unwraps `Vec<...>` and `Option<...>` type wrappers on struct and enum fields to reject direct or nested-container self-references (e.g., `Self`, `Vec<Self>`, `Option<Self>`, `Vec<Option<Self>>`) without doing transitive walks into other named definitions. Phantom `Handle<Self>` remains accepted.
  - Refuses linear structs/enums.
  - Refuses structs with required (no-default) fields (Tier 3 reload invariant).
  - Refuses 0-variant enums.
  - Refuses refined fields (`f.refined` and nested `Vec<Refined>`/`Option<Refined>`) because no state type uses them and supporting them safely would require embedding refinement rule revisions into `describe`.
  - Fixed-size arrays remain refused until `std.Json` also supports them.
- **Cycle-safe `describe`:** `core.hot_depth_exceeded(path)` counts container/field nesting segments in `path` against `MAX_HOT_DEPTH` (200); `Vec<T>.describe`, `Option<T>.describe`, and derived `describe` emit a sentinel line `"!hot.cycle"` and return early if exceeded, preventing stack overflow on mutually recursive schemas (`A -> Vec<B> -> Vec<A>`) even when runtime values are empty. `layout_of` and `hot_save` refuse any layout containing `"!hot.cycle"`.
- **Codegen:**
  - `save`: calls `hot_save_enter(mut out)` / `hot_save_leave(mut out)`; for structs, emits one call per field in declaration order (`hot_save_u8_vec` when `std.meta.instance_item` matches `Vec<u8>`, otherwise `HotState.save<f.ty>(x.<field>, mut out)`); for enums, matches `x`, writes the variant index varint, and saves each bound field by read borrow (zero clones; works for non-`Copy` types).
  - `load`: calls `hot_enter(mut r)?` on entry and `hot_leave(mut r)` before returning; decodes each field into a local (`hot_load_u8_vec` for direct `Vec<u8>`, otherwise `HotState.load<f.ty>(bytes, mut r)?`); constructs structs via `StructInit` with `type_args` (supporting generic structs like `Pool<T>`, `SparseMap<K, V>`, `Handle<T>`, `Events<E>`) and `Move` on locals; constructs enums by matching the variant tag varint (`0..N`) and building `EnumInit` (named variants, with `type_args`) or `std.meta.positional_variant` (positional variants, verified on generic positional enums too) with `Move`, failing `hot_bad(r.at)` on out-of-range tags.

### 4. Manual impls, `hot_guest`, `world.Events`, `cli`, amendments, and transition policy

- **6 manual `impl core.HotState` outside `core`:**
  - `input.SeatManager`, `ui.TextBuf`, `ui.Writing`: delegate `describe`, `save`, and `load` to their existing proxy structs (`Saved`, `SavedText`, `SavedWriting`) so layout and wire encoding cannot drift and `HotReader`/`HotWriter` budgets apply automatically.
  - `nav.AreaCosts`: delegates `describe` to `Vec<AreaCost>`. `save` writes the exact `Vec<AreaCost>` wire layout (`varint(count)` + `(u8, f32)` pairs for non-`1.0` entries) directly without allocating a temporary `Vec`. `load` enters a vector depth frame, reads the count varint and rejects `count > 32` immediately before allocating or looping, then decodes each `(u8, f32)` pair while retaining its starting byte offset—rejecting `area >= 32`, non-strictly-increasing / duplicate `area` indices, or `cost == 1.0f32` (preserving `-0.0`, `±inf`, and `NaN` bit-for-bit).
  - `time.Machine<S>` and `options.Bundle<G>`: emit field-by-field `save` and `load` matching their `describe` order (with enter/leave depth tracking).
  - **Manual codec revision rule:** if a manual impl's hidden invariants (e.g. fixed array capacities or restoration rules) ever change in a way invisible to its proxy's fields, bump a revision line in its `describe` so Tier 2 routes to Tier 3 migration.
- **`packages/core/src/hot_codec.blood` & `hot_guest.blood`:** switch `pack_state`, `unpack_state`, `hot_save`, `hot_load`, `hot_show_load`, and private `read_packed` from `bind.Pack` to `HotState`. Update `read_packed`'s `hot.bad_packed_state` diagnostic message/fix to note both malformed bytes and size/memory/depth limits.
- **`packages/sfx`:** `Bank.save` / `Bank.restore` switch automatically with `core.pack_state` / `core.unpack_state` and keep exact byte parity with existing bank snapshots.
- **`packages/world/src/events.blood` (Slice 2):** switch `Events.emit<E: Copy + core.HotState>` to save `e.tick` and `fact` into a `HotWriter` reusing `e.scratch` via `std.mem.take` / `move w.bytes` + `clear()`. Allocation-free `HotState` impls (all derived `Copy` types and `AreaCosts`) allocate nothing when `e.scratch` and log capacity are sufficient; pre-existing `Events.scratch` sizing (64 B default, replenished by `reserve` in `on_reload`) and proxy-allocating manual impls (`ui.Writing`) remain unchanged from [ADR 0077](0077-events-that-every-reader-hears-once.md).
- **`packages/cli` (Slice 2):** update templates (`templates/game/...`), guides (`guide.blood`, `guide_start.blood`), and tests to `@derive(std.Json, core.HotState)`.
- **Reciprocal ADR & doc amendments (ADR 0092 §4, tied strictly to the slice that changes each promise):**
  - **Slice 1** (root state contract): add `- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md)` and strike through contradicted root-contract `bind.Pack` clauses in ADRs `0002`, `0005`, `0008` (`:47`), and `0018` (`:14` only), plus update `README.md:8` and `docs/ARCHITECTURE.md:461,470`.
  - **Slice 2** (event contract): amend ADR `0077` (`:39`).
  - **Slice 3** (engine-type `bind.Pack` removal, only if Open Question 3 is accepted): amend ADRs `0018` (`:21`), `0025` (`:84`), `0032` (`:39`), `0059` (`:44`), `0066` (`:58`), `0067` (`:43,45,49`), `0081` (`:523`), `0082` (`:168,177,333,456`), and `0093` (`:88-91`).
- **Consumer transition & Slice 3 breaking cleanup:**
  - Through Slices 1–2, engine packages **keep** their `bind.Pack` derives so ordinary existing three-derive consumer states continue compiling untouched. Two narrow transition exceptions apply: (a) Slice 1 breaks any consumer's *handwritten* `impl core.HotState` until it adds `save`/`load`; (b) Slice 2 breaks any `Events<E>` fact that only implements `Copy + bind.Pack` without `core.HotState`.
  - A consumer dropping `bind.Pack` from its root `GameState` also updates any enclosing manual `impl bind.Pack`.
  - Slice 3 removes redundant `bind.Pack` derives/impls and test bounds across `packages/`, `games/ragball`, `examples/dev_proof` (including `fixture/sim/src/state.blood` and `src/{spine,online,show}.blood`), `examples/sandbox_netcode/src/match.blood`, `examples/sandbox_ui_stage/src/stage_tests.blood`, and out-of-workspace projects (`examples/fireflies`, `examples/sandbox_nav`, `examples/sandbox_scene`), **gated on the initial consumer migrating off `bind.Pack` first**.

### 5. Leaving the door open for large / partitioned state

This ADR keeps `HotState` composable per value without locking Sausage into a monolithic root checkpoint loop:
- Because `HotState.save`/`load` carry no root-only framing and take `HotWriter`/`HotReader` structs, a follow-up ADR can introduce a versioned container (`codec: 2` in `layout_of`) with per-slice layout fingerprints + byte spans (**Tier 2.5 hybrid reload**, where unchanged slices cross in binary while only an edited slice migrates via JSON) or generation-stamped **copy-on-write chunks** (`HotChunk<T>`) for incremental DVR—reusing every derived `HotState` impl unchanged.
- Reducing monolithic checkpoint overhead in `packages/host` (caching `layout` once per build, lazy JSON with an explicit image-retirement lifetime rule so historical checkpoints remain migratable after old `cdylib`s unload, and RAM-budgeted DVR keyframes) is scoped to that follow-up ADR.

### Hard Invariants check (`AGENTS.md`)

1. **Zero game-specific concepts in `packages/`:** purely generic trait, codec, and deriver.
2. **Three-Ring Capability Isolation:** `core`, `world`, `time`, `nav` stay Ring 0 (`caps: []`, zero `needs`, zero FFI); `input`, `ui`, `options`, `sfx`, `cli` stay Ring 1 (zero `allow_ffi`); `host` and `runner` stay Ring 2 dev-only and untouched.
3. **Postel's Law & diagnostics:** `HotState.load` never traps on damaged bytes—every truncated, trailing, overlong, non-UTF-8, bad-tag, depth-exceeding, or budget-exceeding stream fails `std.Malformed { at }`, surfaced as `hot.bad_packed_state` (`core.Diagnostic`) by `hot_guest`.
4. **Zero-allocation steady state:** allocation-free `HotState.save` impls allocate nothing when `out.bytes` has spare capacity; verified by `world.Events`'s `@budget(max_heap_allocs: 0)` test in Slice 2.
5. **Dual-parity / Observability / Ship vs. Dev:** `std.Json`, F10 state inspector, and `sausage dvr` are untouched; `host`/`runner` stay dev-only.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/core/src/hot_state.blood`, `hot_codec.blood`, `hot_guest.blood` (incl. `read_packed`), `hot_tests.blood`; 6 manual `HotState` impls (`time`, `nav`, `input`, `ui`, `options`); `packages/world` generic `Pool`/`Handle` round-trip tests; `examples/hot_reload/game/src/game.blood` (guest with zero `bind.Pack`); `compat/checks.toml` benchmark/proof entry; reciprocal root-contract amendments (`0002`, `0005`, `0008`, `0018:14`, `README.md`, `docs/ARCHITECTURE.md`) | User accepts ADR 0101 | `blood check`, `blood lint`, `blood test packages/core packages/world packages/time packages/nav packages/input packages/ui packages/options packages/sfx packages/camera packages/netcode packages/scene packages/host packages/runner`; unit tests prove: (a) byte-for-byte parity with `bind.Pack` across all scalars (incl. `i8..i64` `MIN`/`MAX`, `-0.0`, `±inf`, signaling/quiet `NaN` payloads), `str`, `Vec`, `Option`, named & positional enums (incl. generic positional), non-`Copy` & `priv` fields, generic structs (`Pool`/`Handle` in `packages/world`), and all 6 manual impls (incl. `AreaCosts` rejecting `len > 32`, duplicate/descending/out-of-range areas, `1.0f32`, while preserving `-0.0`/NaNs by `to_bits()`); (b) every malformed vector (every truncated prefix, trailing bytes, overlong varint, 10th-byte ULEB128 overflow, invalid UTF-8, bad bool/option/enum tag, refined-field derive refusal, direct `Self`/`Vec<Self>`/`Option<Self>`/`Vec<Option<Self>>` refusal, mutually recursive `A -> Vec<B> -> Vec<A>` bounded in `layout_of` and `load`, positive phantom `Handle<Node>`, depth > 200 parity between direct `Vec<u8>` and generic `Vec<u16>`, `Vec<Empty>` valid at 600,000 items & rejected past `empty_budget` incl. nested empty records, `Vec<Vec<Empty>>` and `Vec<Option<4 KiB>>` rejected by configurable `alloc_budget`, symmetric save/load boundary checks preserving previous `Session.safe` on refusal); (c) paired benchmark on a representative consumer `GameState` plus a struct with a direct 8 MB `Vec<u8>` field (save/load time, byte size, build time ≤ `bind.Pack`, hardware recorded); (d) an expanded consumer `GameState` with 60 added fields and an in-repo ≥ 200-type / ≥ 1,500-field fixture compile in < 200,000 steps/type and round-trip; (e) `examples/hot_reload/proof` (with `game.blood` having zero `bind.Pack`) and `dev_proof` `--spine` and `--replay` pass | built |
| 2 | `packages/world/src/events.blood` (`Events.emit` → `core.HotState`), `packages/cli` templates, guides & tests, reciprocal amendment to `docs/decisions/0077` | Slice 1 | `blood test packages/world packages/cli`; `events_tests.blood` `@budget(max_heap_allocs: 0)` test passes on both small and wide `Copy` facts with golden `xxh64` hash parity against `bind.Pack`; `sausage new` scaffold builds and passes `sausage test` with only `@derive(std.Json, core.HotState)` | built |
| 3 | Breaking cleanup: remove redundant `bind.Pack` derives/impls and test bounds across `packages/` (incl. `time_tests.blood`, `camera_tests.blood`), `games/ragball`, `examples/dev_proof` (incl. `fixture/sim/src/state.blood`, `src/{spine,online,show}.blood`), `examples/sandbox_netcode/src/match.blood`, `examples/sandbox_ui_stage/src/stage_tests.blood`, `examples/fireflies`, `examples/sandbox_nav`, `examples/sandbox_scene`; reciprocal engine-type amendments (`0018:21`, `0025`, `0032`, `0059`, `0066`, `0067`, `0081`, `0082`, `0093`) | Slice 2 + the initial consumer migrated off `bind.Pack` | Full verification (`blood check`, `blood test`, `blood lint`, `bun tools/check_adrs.ts`, `games/ragball` tests, `examples/dev_proof`, plus building/testing `examples/fireflies`, `examples/sandbox_nav`, `examples/sandbox_scene`, and the initial consumer) passes, and a repository-wide inventory across `packages/`, `games/`, and `examples/` (incl. fixtures) finds zero remaining `bind.Pack` derives/impls on state types | built |

## Alternatives considered

- **Fix `bind.derive.field_cost` upstream in Blood:** Still worth reporting upstream, but blocks Sausage and its consumer on a Blood release, keeps a third derive on every state type, and keeps `bind.MAX_PACK_BYTES` (16 MiB) and untrusted-wire cost analysis that exact-layout checkpoints do not need.
- **Raise `@budget(max_steps)` in Blood:** Requires a Blood release and still scales poorly with deep state trees; the next larger game hits the new ceiling.
- **New `SHS1` magic prefix + `host` fallback to JSON:** Rejected after Round 1 review—a 4-byte magic prefix collides with valid legacy `bind.Pack` payloads whose first four bytes happen to equal `SHS1`, breaks the runner's raw-struct C fixtures (`game.c`, `tex.c`), and routes legacy takes through `enter()` where `rewind` discards `ReloadReport` diagnostics and JSON resets `NaN`s. Matching `bind.Pack` bytes in v1 (and versioning future formats via a codec line in `layout_of`) eliminates all of these with less code.
- **Hand-write `bind.Pack` on a game's root `GameState`:** Unblocks compilation as a stopgap, but a forgotten field compiles silently and loses its value on every Tier 2 reload and DVR rewind.
- **JSON only (`std.Json`):** Drops exact `NaN`/`±inf` bit patterns, breaks bit-exact rewind, and is slower and larger for 1 Hz DVR keyframes.
- **Build a multi-slice / COW state stack immediately:** Solves >20 MB state scaling too, but delays unblocking the initial consumer and expands the host/guest protocol before the underlying `HotState` codec is proven.

## Limits & risks

- **Pre-mortem — silent codec bug spoils reload or rewind:** Because Sausage now owns binary serialization, a deriver bug (wrong field order, dropped variant field, `i64.MIN` zigzag trap, wrong generic `type_args`) could corrupt state silently. *Mitigation:* Slice 1 proves byte-for-byte parity against `bind.Pack` across all type shapes and boundary values while `bind.Pack` is still present in engine packages, before Slice 3 removes it.
- **Pre-mortem — states exceeding `MAX_HOT_ALLOC` (1 GiB logical) or `MAX_HOT_BYTES` (256 MiB − 1):** A pathological state with millions of wide empty options or huge byte arrays can exceed the symmetric checkpoint limits (note: `Vec` doubling capacity can add up to 2× overhead on top of the 1 GiB logical budget). *Mitigation:* `HotWriter` tracks the same limits during `save` so `hot_save` refuses before overwriting `Session.safe`, and `read_packed` names size/memory/depth limits in `hot.bad_packed_state`. Raising limits further requires partitioned / streamed state (follow-up ADR).
- **Pre-mortem — indirect recursive types (`A -> Vec<B> -> Vec<A>`):** Unwrapping `Vec`/`Option` catches direct and nested-container self-references at compile time without reintroducing whole-tree analysis; mutual cycles cannot be rejected at derive time without walking external definitions, but `hot_depth_exceeded` in `describe` and `HotReader.depth` (200) prevent stack overflow in both `layout_of` and `load`, failing cleanly instead. State graphs should refer to other entries by `world.Handle<T>` (phantom, non-recursive).
- **Pre-mortem — manual `HotState` impls drift from `describe`:** Updating `save`/`load` or hidden invariants (like fixed array sizes) without updating `describe` would let incompatible builds pass exact-layout checks. *Mitigation:* delegate proxy impls to one helper struct, enforce a manual revision line in `describe` for hidden invariant changes, and test all 6 manual impls.
- **Pre-mortem — large mutable worlds (>20 MB) still hit host DVR overhead:** Even with fast `HotState` binary codecs, `host`'s `capture()` currently encodes full JSON `text` and `layout` on every 60-tick DVR keyframe and holds ~30 full copies in RAM. *Mitigation:* scoped to a follow-up ADR (cached `layout`, lazy JSON with an image-retirement rule for historical checkpoints, RAM-budgeted DVR, Tier 2.5 per-slice reload via `codec: 2` in `layout_of`, and COW chunks using `HotWriter`/`HotReader`).
- **Fixed-size arrays and refined fields remain unsupported** in derived `HotState` (`std.Json` does not carry fixed arrays; refined fields require rule text in `describe` and nested `Vec`/`Option` support, and no state type uses them).
- **Cross-field invariants and accidental corruption:** `HotState.load` guarantees structural validity and bounded logical memory, not cryptographic integrity or cross-field invariants (e.g. `Pool.gens.len() == Pool.alive.len()`). Persisted checkpoints that need tamper/corruption detection rely on container checksums (as `sfx.Bank.save` already does).
- **Thin evidence:** macOS and Windows hot-reload proofs have not yet been run with the new codec.

## As built

### Slice 1

As planned. What is not in the plan, or was not known:

- **An item without bytes costs 1, and 1 more for each struct, enum, list or option in it.** With the plan's sum, an empty record in an empty record would have cost nothing of its own. So both `HotWriter` and `HotReader` count what they open (`opened`).
- **`HotWriter` has `deepest` in place of `limit_hit`.** `checked_limit` compares four numbers at the end, and no `save` has to ask. Saving itself stops at level 200, as it would else run out of stack in a state that is too deep.
- **After the line `!hot.cycle` nothing more is described.** A type that contains itself twice would else have 2^200 lines. So `hot_depth_exceeded` also gets the lines, and variants (`|`) do not count as levels.
- **`layout_of` and `hot_save` refuse by a trap, in a function whose name says why.** The host shows a game's last trap and knows no other way to hear a reason, and it was to stay as it is. It says `requires_violation in core.refuse_state_over_the_limits_of_a_save`, or `core.refuse_state_that_contains_itself`. Before that, `hot_save` puts the state back.
- **`AreaCosts` charges no memory:** it has 32 costs whatever the bytes say.
- **The deriver looks up what it calls once for each type,** and not for each field.
- **The tests against `bind.Pack` are in files of their own,** `hot_bytes_tests.blood` and `hot_wide_tests.blood`. The five packages with handwritten impls, and `packages/world`, have theirs beside their other tests.

**Tested** against `bind.Pack`, which is still there: the limits of every number, every length at which the bytes change, and random values of many shapes, 8 seeds each. Saved bytes were cut at every place and changed in many. Each time `bind.Pack` and `HotState` accept the same bytes, read the same in them, and the memory taken stays in proportion to the bytes. A few vectors are written out by hand, so that they hold when `bind.Pack` is gone.

We broke the codec on purpose in 13 ways, and each time at least one test failed: the order of fields (2 ways), the number of the variant (2), the budgets (4), the depth, the numbers (2), the bits of NaN and the end line of a cycle. One of them, a list of bytes that counts as no level, passed at first. The test of the depth was too weak, and now finds it.

**Steps:** a struct that holds 210 types with 1,680 fields builds with at most 100,000 steps for a type, and so does the consumer's state with 60 more fields. `bind.Pack` needs more than its 2,000,000 for both.

**Measured** on a Ryzen 9 7950X with Linux, other work beside it (load 5 to 11 of 32). Both codecs wrote 149,479 bytes for the same consumer state. Old and new took turns, 120 times each in one process. The table has the medians of each process, two or three for each build:

| | `bind.Pack` | `HotState` |
| --- | --- | --- |
| Save, release build | 118, 118, 118 µs | 95, 95, 95 µs |
| Load, release build | 107, 103, 104 µs | 70, 70, 71 µs |
| Save, dev build | 401, 401 µs | 449, 458 µs |
| Load, dev build | 885, 891 µs | 641, 638 µs |
| Save a list of 8 MB, release build | 162, 164, 160 µs | 161, 163, 160 µs |
| Load a list of 8 MB, release build | 200, 200, 194 µs | 200, 198, 195 µs |
| Build the game's library, Blood's cache empty | 12.8, 12.7 s | 11.3, 11.3 s |
| The same after a new field in `GameState` | 7.6, 7.6 s | 7.5, 7.4 s |

In one process, the middle 80 of 100 times lay within 8% of the median for the match, and within 25% for the list. **In a dev build, saving takes about 13% longer than before,** as it now counts what a load will count. That is 0.05 ms for a checkpoint, of which there is one in a second. The game's old build derives all three, the new one no `bind.Pack` but in its facts, while the engine's own types still have it.

**Consumer migration.** The consumer's tests passed with the expanded state. Under `sausage dev --headless` the game kept its tick across three reloads: a code edit with the same layout, an added field with a default, and removal of that field.

**Not checked:** macOS and Windows; a state near the limits of 256 MB and 1 GiB, as the tests use smaller limits; and replay in the consumer game (the copy has no imported fonts, so its assets do not cook). `dev_proof --replay` does that for its own game.

### Slice 2

As planned. What is not in the plan, or was not known:

- **`core.HotWriter.new(bytes)` is new.** `HotWriter` has private fields, so only `core` could make one. `Events.emit` hands in its list of bytes and takes it back.
- **`examples/fireflies` got the template's new `state.blood`,** as a test compares the two. Its `sim/` keeps `bind.Pack` until slice 3, and so do the fixture of `dev_proof` and what the proofs `--show` and `--session` add to it. What `--spine` adds to a new game derives two traits, as the template does.
- **Two types in `packages/options_ui/src/panel_tests.blood` lost `bind.Pack` too.** A test holds the code in the guide `options` to be code that compiles, and that code is there.
- **A test in `packages/cli` keeps `bind.Pack` out of the template and out of the guides that speak of the state.** Until slice 3 it would still build there, and nobody would notice.

**Tested:** after each of 900 small facts and 300 wide ones (over 64 bytes, with NaN, infinity and the lowest `i64`), the hash is the one made from the bytes of `bind.Pack`. The last hash of each log is also written out in the test, and `emit` as it was before this slice gives the same two. A small fact takes no memory from the first one on. A wide one takes it once, as before, because a new log has room for 64 bytes. We broke `emit` in two ways, by losing the list of bytes and by saving the fact before its tick, and each time a test failed.

**Not checked:** how long an `emit` takes compared to before, macOS and Windows, and migration of the consumer's event types.

### Slice 3

As planned: 411 derives lost the word `bind.Pack` (366 in `packages/`, 10 in `games/ragball`, 35 in `examples/`), and the handwritten codecs of `ui.TextBuf`, `ui.Writing`, `input.SeatManager` and `nav.AreaCosts` went. No message on the network used `bind.Pack`: `packages/netcode` has an encoding of its own. What is not in the plan, or was not known:

- **Two files keep `bind.Pack`, on types of their own:** `packages/core/src/hot_bytes_tests.blood`, which compares every shape of value with it, and the proof of `examples/hot_reload`, which compares a list of 8 MB. The first used `core.V3` in one place and has a type of its own there now.
- **What `bind.Pack` wrote for the handwritten codecs is written out in the tests** of `time`, `nav`, `input`, `ui` and `options`, and for a pool, handles and a graph in `world`. The values were made with `bind.Pack` before it went, and both still agreed with them then. But for `nav` there is also a hash of what was read when the bytes were cut at each place or had one changed. A new field in such a type changes these values. Then there is no `bind.Pack` to ask, and the new ones come from `HotState`.
- **The test of the hashes of `world.Events`** makes them from the bytes of `core.pack_state`, and still ends at the two numbers that `bind.Pack` gave.

We broke four codecs so that a value still came back whole or nearly so: two fields changed places in `Machine` and in `Bundle`, and `TextBuf` and `SeatManager` restored something else. Each time the test with the written out bytes failed.

**Consumer migration.** The consumer's event types dropped `bind.Pack` and `sausage check` passed. Its tests reported the same 131 failures before and after the slice in the same checkout.

**Measured** with ragball on a Ryzen 9 7950X with Linux, Blood's cache empty, old and new in turns, with much other work beside it (load 27 to 49 of 32):

| | Before | After |
| --- | --- | --- |
| Build the reloadable library, processor time (user) | 51.0, 53.9 s | 51.2, 52.8 s |
| `blood check`, processor time (user) | 37.8, 33.9 s | 31.8, 32.4 s |

**The library does not build faster, and it is the same file, byte for byte.** Since slice 1 nothing in it called `bind.Pack`, and Blood does not build what nobody calls. Only `blood check` looks at every derive, and has a little less to do. The times on the clock say nothing: they went from 7 to 43 s for the same build.

**Not checked:** macOS and Windows, and all of `blood test` and `dev_proof` but `--spine`, which the batch runs.
