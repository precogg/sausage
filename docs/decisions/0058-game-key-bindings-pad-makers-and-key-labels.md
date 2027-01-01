# ADR 0058: Key Bindings of a Game's Own, the Maker of Each Seat's Pad, and What Is Printed on a Key

- **Date:** 2026-12-24
- **Status:** Accepted
- **Builds on:** [ADR 0014](0014-game-options.md), [ADR 0015](0015-rich-text-prompts-and-i18n.md), [ADR 0026](0026-controller-disconnect-ux.md), [ADR 0033](0033-sdl3-input-and-os-wrappers.md)

## Context

Three things a game needs for its controls were the engine's alone:

1. **Which key is which button.** `packages/sdl3/csrc/sdl3_shim.c` had a fixed table: Space is South, E East, F West, R North, WASD and the arrows move. A game whose buttons sit elsewhere had to take the engine's buttons back out of `SeatInput.buttons` by scancode, follow `key_events()` to know what is held, and put its own in. That breaks when a key goes up while the window has no focus, or while text is typed, and the tape has the engine's buttons, not the game's.
2. **Who made each seat's pad.** `sdl3.Session.poll_raw_pads` knows, but only a program that owns the window can call it, and it does not say which pad sits on which seat. Under `sausage dev` a game cannot call it at all, so its prompts showed Xbox buttons for every pad.
3. **What is printed on a key.** A prompt said "W" where a French keyboard has Z. SDL can tell (`SDL_GetKeyFromScancode`) without a key being pressed, but nothing asked it.

## Decision

### 1. `platform.Input.bind_keys`

```blood
pub struct KeyBinding { scancode: u16, mouse: u32, buttons: u32, ui_buttons: u32, sticks: u32 }   // @repr(C), 20 bytes
pub const DEFAULT_KEYS: [KeyBinding; 18]   // what the shim had: nothing changes for a game that binds nothing

service Input {
    fn bind_keys(bindings: [KeyBinding]) fails { core.Diagnostic }
}
```

- **A binding is a key or one mouse button, and what holding it presses on the first seat:** any `BTN_*`, `UI_*` and `STICK_*` at once. `STICK_MOVE_*` and `STICK_LOOK_*` push a stick all the way, so a key can also look around. Left and right together cancel out, and two keys at a slant reach no further than one: a stick is clamped to the unit circle, as a pad's is. `mouse` is as wide as `MOUSE_*`, so no wider value is cut down to a real button.
- **The list replaces what was bound.** A key left out presses nothing. To change a few, start from `platform.default_keys()`.
- **Where it happens: before the frame is made,** in the shim on every poll, from the keys that are held (not from the events of a frame), with the rule of [ADR 0033](0033-sdl3-input-and-os-wrappers.md) that a key that types does not play. Mouse buttons play also while text is typed. A game only ever reads `SeatInput`, so bindings work for any game that gets an `InputFrame`, in `app/` and under `sausage dev` alike.
- **Refused with a `core.Diagnostic`** (`check_key_bindings`, which every layer runs first): `input.unbound_binding` (neither a key nor a button), `input.two_inputs` (both), `input.unknown_key` (a scancode below 4 or from 512), `input.unknown_mouse_button` (not one `MOUSE_*`; `did_you_mean` turns SDL's button number 3 into `MOUSE_RIGHT`), `input.unknown_button` (bits that are no `BTN_*`, `UI_*` or `STICK_*`; `did_you_mean` has the valid ones), `input.binding_does_nothing`, `input.duplicate_binding` (`path` is the second one, `did_you_mean` the first; one binding can press several buttons) and `input.too_many_bindings` (over 128). After a refusal the bindings stay as they were. The C side checks again what it indexes with, and refuses the whole list.
- **`platform.press_keys(bindings, held, mouse_buttons)`** is the same rule in Blood, for a game's tests of its own bindings. `platform.InputProbe` is the service without devices: it applies the bindings to the keys a test holds, keeps what was bound and refused, and labels keys.
- **Code first.** The table is typed Blood, with scancodes as `KeyEvent.scancode` has them. Player rebinding stays in `options` ([ADR 0014](0014-game-options.md)): a game turns its `options.Binding`s into `KeyBinding`s and binds them.

### 2. `SeatInput.family`

The maker of the pad on the seat, a `DeviceFamily`: `KeyboardMouse` on the first seat while it has no pad (it has the keyboard with one too), `None` on a seat without one. The shim fills it for the pads it seats; `input.default_frame` and `input.SeatManager` fill it for the seats they give pads to. It is in the frame, so it reaches a game under `sausage dev`, and it is on the tape.

### 3. `platform.Input.key_label` and `platform.key_label`

```blood
fn key_label(scancode: u16, mut out: [u8]) -> u32   // the service: UTF-8, returns the whole length
pub fn key_label(scancode: u16) -> str needs { Input }  // "Z" for scancode 26 on a French keyboard, "Space" for 44
```

SDL's name of the key that the player's layout has at that place, unshifted: letters are capitals. Empty for a key without a name. A headless session has the American layout, as `InputProbe` has unless a test gives it `layout`. It is not on a tape: it is the player's desktop, as the clipboard is.

### 4. Tapes, replay and reload

- **A tape has the frame as the bindings made it,** and `family` with it. A moment that repeats, a take from disk and the DVR play the same with other bindings, other pads or none.
- **Takes from before load:** `family` is a new field with a default, so their seats have `None`, which a prompt shows as it showed every pad before. The take version stays 1.
- **Hot reload:** a game binds its keys in `on_reload`, which may now need `platform.Input` (the dev glue provides `guest.Input` there, and the template's smoke run provides `sdl3.Input`). A game that does so provides an `Input` wherever else it calls `on_reload`: `platform.InputProbe` in its tests and tools. When a new build binds none, the runner binds `DEFAULT_KEYS` again, so a binding that was taken out of the code is gone. A build that the runner refuses (it did not load, or trapped in `on_reload`) leaves the keys of the build that goes on, also when it bound others before it trapped. `.sausage/dev/state.json` has the bound keys in words under `window.keys`.
- **Ticks that run again do not bind.** On the timeline, in the passes of a loop and while a take is saved, the game only says again what it said before, so `bind_keys` is checked but leaves the live keys alone. Like options ([ADR 0014](0014-game-options.md)), bindings are not state: going back to a tick does not undo them, and going on from an earlier tick (forgetting what came after it) keeps the keys bound last in play, until the game binds others. A build that takes over binds, also in the middle of a loop.
- **The mouse that a tool of `sausage dev` takes** (over the timeline or the perf HUD) presses nothing that the game bound to it. The shim keeps the first seat as keys and pad made it without a mouse button (`sdl3.Session.unclicked_seat`), so a button that a key holds as well stays down.

### 5. Rings

The table crosses as one `@repr(C)` slice: one call per `bind_keys`, none per key (Ring 2 only in `packages/sdl3`, and in the dev-only `guest` and `runner`, whose table is version 22 because `SeatInput` grew). `packages/platform` holds the types, the check, the defaults and the probe (Ring 1).

## How a game moves over

- **Its own keys:** `platform.Input.bind_keys(KEYS)?` in `on_reload`, with `KEYS` the game's table; `tick` reads `seat.buttons` as for a pad, and the code that followed `key_events()` and swapped buttons goes.
- **Prompts per seat:** `input.seats[i].family` instead of seating the raw pads by the shim's rule.
- **Prompts on the keyboard:** `platform.key_label(scancode)` for each key a prompt names, asked again when it is shown.

## Limits

- Keys bind only the first seat. Two players on one keyboard still read `key_events()` for the second.
- The bindings are the game's, not the player's: rebinding in a menu is the game's code from `options.Binding` to `KeyBinding`.
- `key_label` has no event for a change of layout; ask it again when a prompt is shown. A key that only an input method gives has no label.
- F1 to F12 can be bound, but under `sausage dev` they also work its tools.

## Consequences

- No game has the engine's keyboard layout forced on it, and no game has to undo it.
- The hard-coded table in the shim is gone; `DEFAULT_KEYS` is the one place the defaults are written.
- Games and tests that build a `SeatInput` themselves compile as before: `family` has a default.
