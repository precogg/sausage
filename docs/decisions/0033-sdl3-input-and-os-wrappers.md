# ADR 0033: SDL3 Input Extensions and Desktop OS Wrappers

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0006](0006-native-backends-as-built.md), [ADR 0010](0010-record-and-loop.md), [ADR 0014](0014-game-options.md), [ADR 0026](0026-controller-disconnect-ux.md), [ADR 0029](0029-window-and-cursor.md)

## Context

A game could see one mouse button and a fixed set of keys. Zooming with the wheel, rebinding a key ([ADR 0014](0014-game-options.md)), typing a name, pasting a lobby code, opening a web page and dropping a file on the window all had no way in. SDL3 has each of them.

## Decision

What the player does goes into `platform.InputFrame`. What the desktop does is `service platform.Window`, the beginning of the one in [ADR 0029](0029-window-and-cursor.md).

### 1. `SeatInput`: the whole mouse

- `mouse_buttons: u32` of `MOUSE_LEFT`, `MOUSE_MIDDLE`, `MOUSE_RIGHT`, `MOUSE_X1`, `MOUSE_X2`. A click shorter than a frame still shows in one. `mouse_down` stays, as the left button.
- `scroll_x`, `scroll_y`: notches since the last tick, +y away from the player, with parts of one from a touchpad. The player's own choice of "natural" scrolling holds.
- `mouse_dx`, `mouse_dy` (2026-12-24, planned in ADR 0029): pixels since the last tick while the cursor is `LockedRelative`, +x to the right and +y down. They add up between ticks as the wheel does. So a game under `sausage dev` can turn a camera with the mouse, and a tape has it.

### 2. `InputFrame`: keys and text

```blood
pub struct KeyEvent { keycode: u32, scancode: u16, mods: u16, pressed: bool, repeat: bool }

pub keys: [KeyEvent; 8]      pub key_count: u32    // ask key_events(), key_pressed(keycode, mods)
pub text_utf8: [u8; 64]      pub text_len: u32     // ask text()
pub dropped: u32
```

- **`scancode` is where a key is, for bindings. `keycode` is what it means, for shortcuts.** `mods` has `MOD_SHIFT`, `MOD_CTRL`, `MOD_ALT` and `MOD_GUI`, for either side.
- **More than fits waits for the next poll,** in order, and text is never cut inside a character. The shim keeps 64 events and 1 KiB. What is lost beyond that is counted in `dropped`.
- **Play reads `seats`, not `keys`.** Bindings are applied before the tape, so a tape stays good after a key is rebound. A game binds its own keys with `platform.Input.bind_keys` ([ADR 0058](0058-game-key-bindings-pad-makers-and-key-labels.md)).
- **While text input is on, the keyboard moves no seat.** A key that was down when it ends counts again only once it was up: the Enter that closes a text box does not press the button below it.

### 3. Once per tick

Buttons are held, but a key is pressed once. The screen and the ticks run at different speeds, so one poll may serve no tick or four. The loop says so:

```blood
input = input.followed_by(screen.poll_after(input))   // keeps what no tick has seen (poll_after: ADR 0080)
for _ in 0..steps {
    game.tick(mut state, input)
    input = input.after_tick()                      // the wheel, keys and text are used up
}
```

`sausage dev`, the template of `sausage new` and `games/ragball` do this. An older `app/` goes on working, but may see a key twice or miss it.

### 4. `platform.Window`

```blood
pub service Window {
    fn set_text_input(enabled: bool, ime_rect: Option<core.Rect>)
    fn get_clipboard(mut out: [u8]) -> u32
    fn set_clipboard(utf8: [u8]) -> bool
    fn open_url(url: str) -> bool
    fn poll_events(mut out: [WindowEvent]) -> u32
    fn poll_dropped_file(mut out: [u8]) -> u32
}
```

- **Text input:** `ime_rect` is in pixels, and an input method shows its suggestions there. The system draws the unfinished text; the game gets what was chosen.
- **Clipboard:** `get_clipboard` returns the full length, which may be more than was written. `set_clipboard` refuses what is not UTF-8.
- **Pages:** `platform.web_url` takes `https://` and `http://` in any case, and `example.com/page` as https. Anything else (`file:`, `javascript:`, a program's own scheme) is `window.bad_url`, with `did_you_mean` for a typo. `open_url` reports it and returns false.
- **Files:** `WindowEvent.FileDropped`, once for each file, always on. `poll_dropped_file` gives the path; one that does not fit stays, and its length comes back. At most 32 wait.

### 5. Rings, tapes and tests

- **Ring 2 (`packages/sdl3`)** fills the frame in one call per poll; there is no call per key. The structs are `@repr(C)`, and a test compares their sizes. Nothing allocates on a quiet frame: `@budget(max_heap_allocs: 0)`.
- **Tapes** have keys, text and the mouse, on disk too. Takes from before still play.
- **The desktop is not on a tape.** Text that a tick pastes, or a file it was given, may differ when the moment repeats, and `sausage dev` then says `same: false`. While a moment repeats, no page opens and the clipboard stays as it is, or every pass would open the page again.
- **Dev only:** `guest.Window` crosses the reload seam, and the table's version was 2 when this was built (3 since [ADR 0020](0020-live-timeline-and-rolling-dvr.md) and [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md)). F1 to F12 belong to `sausage dev` and do not reach the game there; in a shipped game they do.
- **`platform.WindowProbe`** is the service without a desktop, with a clipboard in memory and `drop_file`. `sdl3.Session.pretend` does keys, text, clicks, the wheel and dropped files in a headless session, through the same code as real ones. A headless session opens no pages.
- **To look at:** `window` in `.sausage/dev/state.json` tells whether text input is on, and what waits.

## Limits

- Within one tick, the order between text and keys is lost: `a`, Backspace, `b` typed in 16 ms.
- The unfinished text of an input method cannot be drawn in the game's own style.
- `InputFrame` has arrays, so it cannot be part of `GameState`. Copy out what matters.
- The rest of [ADR 0029](0029-window-and-cursor.md) (displays, cursors, closing) is still to come, in the same service.

## Consequences

- Rebinding, text boxes, shortcuts, zoom, paste, links and dropped files need no code in Ring 2.
- `games/*/app` and `tests` that build an `InputFrame` themselves compile as before: every new field has a default.
