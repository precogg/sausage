# Problem: A Game's State Outgrows `bind.Pack`

- **Date:** 2026-12-26
- **State:** a problem and a proposal. Nothing is built. If the prototype holds up, it needs an ADR that amends [ADR 0002](../decisions/0002-hot-state-and-checkpoint-spine.md) and [ADR 0005](../decisions/0005-hot-reload-seam-as-built.md).
- **Measured on:** Blood 0.0.19 and the `GameState` of Fumble Party

## The problem

Every type in a game's state derives `std.Json`, `bind.Pack` and `core.HotState`. A large enough state no longer compiles:

```
step_budget_exceeded: after 2000001 steps (Pack_for_GameState)
```

Fumble Party has reached this limit. A few new fields anywhere below `GameState` break the build, so its fields were packed into bits to fit. No game should shape its state around that.

## The cause

`bind.Pack` can read bytes that nobody trusts, so its deriver works out how much memory each record may take. For that it walks every type below the one it derives for, including those that have a `Pack` of their own. The root pays for the whole tree.

| Deriving `Pack` for `GameState` | Steps |
|---|---|
| The limit, `@budget(max_steps)` in Blood's `std/bind/pack_derive.blood` | 2,000,000 |
| The walk today: 186 types, 1,372 fields | about 1,970,000 |
| The same walk, if it stopped at each nested named type | about 56,000 |

- Grouping fields into smaller structs does not help, as the root still walks all of them.
- The deriver is the same in Blood 0.0.23 and on Blood's `dev` branch.
- `std.Json` and `core.HotState` derive without trouble for a type that contains all of this `GameState`.

We do not need that bound. The host only hands packed state to a build with the same layout. When the layout differs, it uses JSON.

## The proposal

Let `core.HotState` save and load the state as well as describe it:

```blood
pub trait HotState {
    fn describe(path: str, mut out: Vec<str>)
    fn save(x: Self, mut out: buf<u8>)
    fn load(bytes: [u8], mut r: HotReader) -> Self fails { std.Malformed }
}
```

`HotReader` would be new: a place in the bytes. The signatures are a sketch.

The deriver writes one call for each field, as it does for `describe` now, and never looks inside a field's type. State then needs two derives:

```blood
@derive(std.Json, core.HotState)
```

`HotState` fits because 372 of the 374 `bind.Pack` derives in `packages/` are on types that derive it too. It also already demands a default for every field and refuses a state that contains itself.

**It has to:**

- keep exact bits, with NaN and infinities;
- fail with `std.Malformed` on damaged or short bytes, without a trap, and check a list's length against the bytes left before it reserves memory;
- leave the old state as it was when a load fails, as now.

**What changes:**

- `hot_state.blood`: the trait, its deriver, and the impls for scalars, `str`, `Vec` and `Option`.
- The impls written by hand: `SeatManager`, `TextBuf`, `Writing`, `AreaCosts`, `time.Machine` and `options.Bundle`.
- `hot_codec.blood` and `hot_guest.blood`, which call the new functions.

Old `bind.Pack` derives do no harm and can go bit by bit, except that a root over the limit has to drop its own to compile.

**What stays:** JSON for a changed layout, and the network's own format. `world.Events` hashes facts by their packed bytes, and `sfx.Bank.save` packs its state. Both can keep `bind.Pack` at first.

## Other ways

| | Why not |
|---|---|
| Fix the deriver in Blood | Worth reporting, but we would wait for a release, and state would keep a third derive for a protection it does not need |
| Raise the limit in Blood | Needs a release too, and the next large game meets it again |
| Write `Pack` for the root by hand | Works today and is a fair stopgap. But a forgotten field compiles, and then loses its value at a reload |
| JSON only | Loses NaN and infinities |

## The risk

We would own the code that saves state, and a mistake in it could spoil a reload or a rewind without a word.

## What a prototype has to show

1. The `GameState` of Fumble Party derives `HotState` with 60 more fields, far below the 8,000,000 steps that its deriver may take.
2. Every kind of field comes back bit for bit, and cut or damaged bytes give an error.
3. Saving, loading, size and build time are no worse than with `bind.Pack`, measured on that `GameState`.
4. Reload, rewind and `loop run` pass their tests as before.

## Open questions

- Should `world.Events` hash facts through `HotState` as well? Then a fact would need no `bind.Pack` either, but the hashes may change.
- Can fixed-size arrays be allowed later? `HotState` could carry them, but `std.Json` would have to as well.
