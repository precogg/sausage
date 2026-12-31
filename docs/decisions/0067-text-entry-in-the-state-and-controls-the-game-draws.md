# ADR 0067: Text Entry That Lives in the Game's State, and Controls the Game Draws

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md), [ADR 0059](0059-shared-focus-dialogs-and-headless-navigation.md)
- **Builds on:** [ADR 0058](0058-game-key-bindings-pad-makers-and-key-labels.md), [ADR 0010](0010-record-and-loop.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (the engine's types save with `core.HotState` and no longer derive `bind.Pack`), [ADR 0116](0116-ui-primitives-controls-and-headless-probes.md) (adds single-line selection, Shift+click/drag, ordered clipboard drain, and programmatic `View.begin_writing`)

## Context

**Text entry.** The first full game has boxes for a name and an address on its online page, and none of them can be edited. It is an ordinary reloadable game: `tick` gets a `platform.InputFrame`, it builds its view in `tick` so that a tape has all of it, and the view lives in what is made anew with new code, not in the state. Going from the window to `ui.text_input`, most of the way was there already:

- **SDL to the frame.** `platform.Window.set_text_input(on, rect)` starts and stops SDL text input and places the system's input window. While it is on, `SDL_EVENT_TEXT_INPUT` gives the letters as the layout, dead keys and an input method have made them, in UTF-8, and the shim hands them to `InputFrame.text()` in whole characters. Keys still come as `key_events()`. A key that the game bound (`Input.bind_keys`, ADR 0058) presses nothing while it is on, and the Enter that ends it is muted until it is let go.
- **The runner and the guest.** The guest's `Window.set_text_input` reaches the shim through the runner's table, in `sausage dev` as in the shipped program. The runner takes keys of its own only while it scrubs, when the game stands still.
- **Tapes.** A take keeps the keys and the text of each tick (`Held.keys`, `Held.text`), and the bindings were muted when it was recorded, so what was typed repeats.
- **The view.** `v.keyboard(input, seat)` and `v.text_input(key, box, mut buf, opts)` edit a `ui.TextBuf`, and since ADR 0059 a box gets a frame's keys in the next frame.

What was missing:

1. **Who writes was the view's alone.** Which box each seat writes in, the keys that wait a frame for it, a click that waits with them and where the pointer went into a box were private to `ui.Context`. A reload makes the view anew, a rewind of the DVR or a tape that starts at a checkpoint does not bring it back, and so writing stopped there, and the last frame's letters were lost. The focus already crosses this way: the game keeps it and sets `ctx.focus`.
2. **`TextBuf` could not be in a `HotState`.** It had no `std.Json`, `bind.Pack` or `core.HotState`.
3. **No paste.** The clipboard is on `platform.Window`, and nothing of that is on a tape.
4. **Few editing keys.** One character left and right, Home, End, Backspace, Delete; no words, and not the Enter of the number pad.
5. **A pad could not end it.** The cancel button closed a box, but the box never said `.Cancelled`, and confirm did nothing.

**Choices the game draws.** The same page has values between two arrows on a slanted slab. The game hid the engine's stepper, without a look, under its own drawing, so that the stepper's keys and pointer worked under it. The arrows the player sees are not where the stepper's are, and a stop at either end or an entry that cannot be chosen needed messages the game worked out itself.

## Decision

### 1. `ui.Writing`, kept by the game

`ui.Writing` is everything of text entry that crosses from one frame to the next: the box of each seat, the keys and text of the frame before and whose they are, a click that waits for them, an end each seat's pad gave, and where the pointer went into a box. It is `Copy`, of fixed size, and lives in `pub Context.writing`. A game that keeps it in its state copies it in and out, as it does the focus:

```blood
v.ctx.writing = s.writing          // before begin
v.begin(w, h, safe)
v.keyboard(input)
if v.text_input("name", box, mut s.name) == .Submitted { ... }
v.finish_draws(seats, mut msgs)
s.writing = v.ctx.writing
platform.Window.set_text_input(v.editing() is .Some(_), v.editing())   // in tick
```

It is a `core.HotState`~~, `bind.Pack`~~ and `std.Json` (without `bind.Pack` since [ADR 0101](0101-hot-state-save-and-load.md)) as lists (fixed arrays cannot cross a reload), the way `input.SeatManager` is, and what comes back is cut to what fits: four seats, eight keys, 64 bytes of whole characters, a seat from 0 to 3. Keys and text are kept only while they wait: once the box used them, or the box is gone, they are cleared, and the state holds nothing that was typed before. A writer is kept only while what it writes in is a text box: after a reload that put a button under its id, nobody writes there and the button takes its confirm. A seat that writes in a frame whose view had no `v.keyboard` is told (`ui.no_keyboard`), for then nothing typed can reach the box. Copying allocates nothing. A game that does not keep it loses nothing it had: the view keeps its own as before. `Writing.box_of(seat)` and `is_idle()` say what is going on, and `dump_tree` still marks the box being written in.

`platform.KeyEvent` is a `core.HotState` ~~and `bind.Pack`~~ now, for this. `ui.TextEdit` too.

### 2. `TextBuf` in the state

`TextBuf` is a `core.HotState`~~, `bind.Pack`~~ and `std.Json` as `{ text, cursor }`. Coming back it is taken as if typed: signs that cannot be seen are left out, and a cursor goes to the first place at or after it where a character begins, with its accents. After text is put in, the cursor goes to the same place by the same rule, so a joiner put between two picture signs leaves it behind the one sign they now are, live as after a load. `TextBuf.with_capacity(bytes)` makes one that allocates nothing while it is written in, up to that.

### 3. Paste is typed text

While SDL text input is on, the shim turns Ctrl+V, Command+V, Shift+Insert and the Paste key into typed text from the clipboard, as if the player had typed it. So a tape has it, and repeats it without a clipboard; the frame keeps its 64 bytes and the rest comes with the next ticks, as fast typing does, however often the screen polls for a tick ([ADR 0080](0080-a-poll-that-knows-what-waits.md)). One paste gives at most 256 bytes, cut before a character that does not fit whole; a longer one is told as `window.paste_cut`, with both lengths. A name or an address needs far less. The key comes as well, for a game that wants it. Line ends are left out by the box. ~~There is no selection and so no copy or cut.~~ *(Single-line selection and ordered clipboard drain added by [ADR 0116](0116-ui-primitives-controls-and-headless-probes.md).)*

### 3a. Keys keep their place among the letters

A frame has its text and its keys apart, and a box used to take all the text first. So a long paste and the Enter right after it came in one frame with only 64 bytes of the paste, and the box submitted those, and a Backspace between two letters erased the second. Now `platform.KeyEvent.text_after` says how many bytes of the frame's text were typed after the key (it sits in what was padding, so a key is still 12 bytes; 0, as in older takes, is after all of it). The SDL shim keeps keys and text as one queue, each key with the place in the text where it came, bounded and without allocation, and a poll takes them in that order as far as it has room: a key whose letters before it do not all fit waits for the next poll, with the keys behind it. Keys with no text before them are not held back, so a game that does not write has its keys at once. `InputFrame.followed_by` keeps the places when polls are joined. Until 2026-12-25 it also lost what did not fit in the joined frame, so that on a screen faster than the ticks a long paste lost its middle; now a poll takes no more than there is room for beside what waits already ([ADR 0080](0080-a-poll-that-knows-what-waits.md)). The box acts on each key where it came; what comes after a key that ends it is not the box's. Takes store the field with each key, so they repeat it, in `sausage dev` as in the program that ships.

The confirm and cancel of a pad wait in the same way: while typed text or a key still waits in the shim during text entry, they are shown as they were, and a press meanwhile comes once the text is through, on the seats the shim makes and on the raw pads a game seats itself.

While a seat writes, the pointer over another control shows it as hovered, and only a click takes the focus away from the box.

### 4. Editing keys

Left and right go a character, Home and End to either end, Backspace and Delete erase one. With Ctrl or Alt (Option on a Mac) alone they go and erase a word, what lies between spaces. Ctrl and Alt together are AltGr on many layouts: with them a key goes and erases one character, and the letter AltGr makes comes as text as any other. With the Windows or Command key and neither of the two, left and right go to the ends and Backspace erases all before the cursor. Enter and the Enter of the number pad submit, Escape cancels. `TextBuf` has the same as functions: `move_word_left`, `move_word_right`, `erase_word_back`, `erase_word_next`, `erase_to_start`.

### 5. Pads

The confirm and the cancel of the writing seat's pad end writing, and the box says `.Submitted` or `.Cancelled` in the next frame, after the keys of their frame, as Enter and Escape do. A keyboard's Enter and Escape give no confirm or cancel meanwhile, for the bindings are off.

**A player with only a pad** can open a box with confirm when theirs is the seat given to `v.keyboard`, and end it with confirm or cancel. Letters come only from a keyboard on the system's screen: SDL shows Steam's while text input is on for a game that Steam started in Big Picture or on the Steam Deck, where Steam sets `SDL_HINT_ENABLE_STEAM_SCREEN_KEYBOARD` (SDL reads it with its X11 driver only; this was not tried on a Deck), and the system's own where there is no keyboard at all (`SDL_HINT_ENABLE_SCREEN_KEYBOARD` is left unset, which is `auto`). Elsewhere a pad cannot write, and the game should keep a text that works without it, as a name of the seat. There is no keyboard on the screen of the engine's own.

### 6. Controls the game draws

```blood
v.custom_choice("pick", box, ui.Choice { at, count, wrap: false, off }, { i => .Pick(i) }) { mut v =>
    ...the slab and the value...
    v.part("less", .Less, arrow_box) { mut v => ...the left arrow... }
    v.part("more", .More, arrow_box) { mut v => ...the right arrow... }
}
```

- **`View.custom_stepper(key, box, back, on, body)`** is one thing to focus with the keys and pad of `stepper`: left sends `back`, right and confirm `on`. Where one is none it stops there, and left and right never leave it, at its ends either. Its node is an overlay of what `body` declares, so it goes into transforms, masks and panes as anything else, and the game reads whose focus is on it with `seats_on`.
- **`View.part(key, role, box, body)`** marks where the pointer uses such a control: a click on `.Less` sends `back`, on `.More` `on`, and `.Track` is where a slider is dragged along. A click elsewhere on the control only focuses it. Where `.Less` and `.More` lie on each other, a click hits the one declared later. A `.Track` is taken only where it shows, through transforms and clips; once taken, the drag may leave it. (The engine's own slider keeps taking a click a little beside its thin bar.) A part outside such a control is told (`ui.part_outside`) and does nothing.
- **`ui.Choice { at, count, wrap, off }`** is one of several: `prev()` and `next()` give the entry that left and right go to, stopping at the ends or going round, and passing over those with their bit in `off` (only the first 64 can be off). `View.custom_choice(key, box, choice, on_pick, body)` is a `custom_stepper` with those messages. An entry that is not there is told (`ui.bad_choice`).
- **`View.custom_slider(key, box, value_01, step, on_change, body)`** has the keys of `slider` and its dragging along a `.Track` part, or along all of it without one. `slider` and it share the rules and the faults of `ui.bad_slider`.
- **Toggles and tabs need nothing new.** A toggle is something to press, and tabs are buttons: `View.pressable(key, box, msg) { ... }` already lets the game draw them with the behaviour they have.

All of it is the same `FocusEntry` the engine's controls make, with the nodes of the parts filled in from the body, so focus, dialogs, sets, owners and seats work on it unchanged. `dump_tree` names the parts of every control in `part` (`less`, `more`, `track`), the engine's too.

## Consequences

- A game keeps `writing: ui.Writing = ui.Writing.new()` and one `ui.TextBuf` (`ui.TextBuf.new("")`; a call with a default argument is no field default) for each box in its state, and copies `writing` in and out around the view. Then a reload, a rewind or a tape that starts in the middle of writing go on with the same letters in the same box.
- **A take records what was typed and pasted, word for word**, as it records every key, and so does the rolling DVR. A password typed while recording is in the take. Nothing here is a box for secrets.
- A take's format is unchanged (version 1), and old takes load as before: they already had the keys and the text. Game state that gains these fields loads with their defaults, as any new field does (ADR 0005).
- A game that reads raw `key_events()` for shortcuts of its own should leave them while `v.editing()` is some; the engine cannot tell which of its keys a game uses. Bound keys need nothing.
- The composition of an input method is drawn by the system, not in the box: SDL leaves `SDL_HINT_IME_IMPLEMENTED_UI` unset, and only what is committed comes as text. Whether a system sends a Backspace that an input method used up as a key too is not tested here.
- The game's hidden stepper under its drawing goes: its `steps` becomes a `custom_stepper` or `custom_choice` with its arrows as parts.
