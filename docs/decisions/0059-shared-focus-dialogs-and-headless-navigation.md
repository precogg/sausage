# ADR 0059: Shared Focus, Dialogs, Lists of Panes, and Directions Without Drawing

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md), [ADR 0026](0026-controller-disconnect-ux.md)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (the engine's types save with `core.HotState` and no longer derive `bind.Pack`), [ADR 0116](0116-ui-primitives-controls-and-headless-probes.md) (distinguishes `pointer_only` capture entries from focusable entries, adds `Sent.by_pointer`, gives caller `focus_override` precedence over list links, and resolves per-list/dialog-suspended focus in `settle`)

## Context
`packages/ui` gave each of four seats its own focus, and a pane could belong to one seat. The first full game needed more, and made it itself:

- **One set for several seats.** Four people choose from the same cards at once. Each has a place, nobody may go where another is, some cards are kept for a seat that stepped away, and the picture shows whose focus is where. The game read the pads itself and walked its own order through the cards, with the view's focus off on that page.
- **A dialog over a page.** While it is up, nothing beneath can be used, and when it goes each seat is where it was. The game put the page in panes of a seat that nobody had, and kept the focus to give back.
- **A list of rows that are panes.** A game that places its rows itself puts each in a pane. A pane took no room in a scroll and did not move with it, so the game scrolled by hand, computing the ids the view gives its buttons.
- **Directions without drawing.** Where a direction leads, in an order or by places, was needed in a rule of the game, where nothing is drawn.

These are one question: where a seat may go, and where a direction takes it there.

## Decision

### 1. One query, also for the view
`ui.nav_step(spots, from, dir, seat, rule) -> u64` answers it for any list of `ui.NavSpot { id, rect, seats, set }`: `seats` has a bit for each seat that may go there (`ui.seat_bit(s)`, `ui.ALL_SEATS`), and `set` groups them. `ui.NavRule { across, down, wrap }` says for left and right, and for up and down, whether they go by `Places` (the nearest that way, as before) or by `Order` (the next or the one before in the set, in the order of the list). At an end `wrap` goes around; without it an order goes on by places to what is outside the set, and places stay. `ui.nav_nearest(spots, p, seat)` gives what is nearest to a point. `ui.nav_faults(spots, mut out)` tells an id of 0 (`ui.bad_spot`), a rect that is no number (`ui.bad_spot`), and an id that is there twice (`ui.same_spot`, with `did_you_mean`).

**The rule of places**, which is the view's of before: from the middle of the box it leaves, a candidate scores its distance that way, plus 2.5 times the gap across between the two boxes, plus 0.05 times how far it is off to the side; the lowest score wins, and only what lies more than 1 unit that way counts. A pad held askew, right and down at once, goes by both. Places look at every spot the seat may have, in any set. There is one rule and no choice of distance: a game that wants another, such as the nearest by the sum of both distances, or staying in one half of a board while `Order` goes through both, keeps its own and sets `ctx.focus` (or answers its own question without `nav_step`). The board of the first game is such a case: its up and down stay in one half and measure that way, so `nav_step` does not replace that part of it unchanged.

The view no longer has a way of its own. When a seat moves, it fills a list of spots from what can be focused (each rect on the target, through stages and transforms) with the bit of that seat where it may go, and calls the same private step. A test steps a seat through a set in the drawn view and checks each step against `nav_step` over the spots in `dump_tree`.

### 2. What a seat may reach, before what it does
`finish` decides first what each seat and the mouse may reach this frame, when all is declared: what is gone, what is one seat's, the dialog on top for each seat, and which seats have to leave where they are, because their place is now another's or a dialog covers it. Only then is input used, and only with that: the mouse, the wheel (not on a list of a dialog of another seat, or under one), the pads, a slider that was dragged a frame ago (its message is dropped when the mouse may no longer have it), and the keys of a text box.

So a text box takes the keys of a frame in the next one. When it is declared, a dialog declared later in the same frame is not known yet; `finish` gives the keys to the box only when its writer can still reach it, and the box takes them as it is declared next. One that is covered stops, and its Enter is a confirm of the dialog. The cost is one frame, about 17 ms, between a key and the letter, and `.Submitted` comes a frame later. What a frame does keeps its order: a click of the writing seat in a frame whose keys wait for the box waits with them, and comes in the next frame after they reached it. So keys and a click on another button in one frame write first and press then, also with Enter; keys and a click into the text put the letters in first and move the cursor then. A pad's confirm while it writes is the end of the text, as before, and presses nothing.

### 3. Focus sets, owners, and who sent what
- `v.focus_set(key, ui.FocusSet { rule, alone, seats }) { ... }` groups what is declared in it. It has no node: ids inside are the same as without it. With `alone`, a seat cannot go where another seat is. Seats move in the order of their numbers, so of two that go to one place in a frame the first has it, and the second goes on as if it were taken.
- `v.own(id, seat)` keeps something for one seat this frame, as a pick that stays while its seat is away. A seat that is no seat is told (`ui.bad_seat`) and the thing stays open.
- A seat whose focus is still there but is now another seat's goes to what is nearest to where it was (its middle on the target). One whose focus is gone goes to the first, as before: that is a page that changed.
- A seat that is not there loses its focus before anyone moves, so its place is free in the same frame. So does a seat on what was just given to another, before that one moves.
- `v.seats_on(id)` gives the bits of the seats that were on it when the last frame was done, for drawing whose focus is where; `emit_debug_draws` already badges them.
- `ctx.sent` has a `ui.Sent { seat, id }` for each message of the frame, in the same order. Two seats that press one thing at once both send it, and the game can tell them apart.

### 4. Dialogs
`v.dialog(key, open, mut state, seat) { ... }`, declared every frame, open or not. While open, everything declared outside it, before or after, cannot be focused, pressed, hovered or scrolled with the wheel by the seats it is for. Each such seat goes to the dialog's first button. When `open` turns false, each seat gets back the focus it had when the dialog came; if that is gone or taken, what is nearest to where it was. A dialog in a dialog works the same: the last one declared is on top, and what the outer one declares after the inner one is beneath it too. With `seat: .Some(s)` the dialog is that seat's alone, as a pane is, and the others go on with the page; a dialog in it, or in a pane of one seat, is for that seat too. A dialog that was not up in the frame before has nothing to give back, as one that shut with the dialog around it, and one that comes again with it keeps nothing of before. A seat that was in another dialog when this one came gets nothing back from it when that dialog is gone too: of two that shut together, the one that came first gives back what was there before both. A view that is new, as after a reload, believes the `DialogState` it is given. A click in the frame a dialog comes stays where it went.

Each focusable has the dialog it is in (`layer`, counted from 1 in the order of declaration); each seat has the dialog on top for it. A dialog lies like a pane over the area it is in, so anchors in it keep to that area, and its key is in the ids of what is in it, as a pane's is: a button `ok` on the page and one in the dialog are two.

`ui.DialogState { open, back: Vec<ui.KeptFocus> }` is the game's, as a `ui.ScrollState` is, so it outlives a reload of the code: after a reload the new view still knows where to give the focus back. Both derive `std.Json`~~, `bind.Pack`~~ and `core.HotState` (without `bind.Pack` since [ADR 0101](0101-hot-state-save-and-load.md); a `Vec`, since hot state refuses fixed arrays). The seats' current focus stays in `ctx.focus`, which a game may keep the same way.

### 5. Panes in a scroll
A pane right in a `scroll` is where its rect says while the scroll is at the top, and moves with it; the scroll reaches as far as the far edges of such panes, and of all that is in it as it shows, through transforms: a card that a transform grows or moves out of its pane can be scrolled to. What a scroll, clip or mask inside cuts off does not count. A row of a game's own layout can be a pane, and the wheel, the clip and the following of the focus work as for a column.

A scroll now follows the focus also when the game set it, or a dialog gave it back: the view remembers the focus it last showed for each seat, and scrolls when it differs. What the pointer goes to is not scrolled, so a list does not move under the mouse.

### 6. Inspection
`dump_tree` nodes have `open_to` (the seats that may go there now, after dialogs, owners and `alone`), `focus_set` and `dialog`.

## Use
```blood
// A board that four seats choose from: across in the order of the cards, up and down by the rule of places.
// (A game whose up and down must stay in one half keeps that rule itself and sets ctx.focus.)
v.focus_set("cards", ui.FocusSet { rule: ui.NavRule { across: .Order, wrap: false }, alone: true }) { mut v =>
    for i in 0..22 { press(mut v, k, "card ${i}", spot(i), .Take(i)) }
    for s in away { v.own(card_id(s.pick), s.seat) }          // their pick waits for them
}
// The quit sheet.
v.dialog("quit", s.asking, mut s.quit, .None) { mut v => ...yes and no... }
// A rule of the game: where would seat 2 go?
let to = ui.nav_step(spots, from, .Right, 2u32, ui.NavRule { across: .Order, wrap: false })
```

## Consequences
- `FocusEntry` holds a mask of seats instead of one seat; a pane's seat narrows it. Nothing outside the package saw that.
- A focus that is gone still goes to the first button; only a focus that was taken, or that a dialog gave back and is gone, goes to the nearest. The examples that swap a button for others when it is pressed keep their behaviour.
- Moving a seat costs one pass over what can be focused to fill the spots, into a vector that keeps its room: a steady frame with sets, owners and dialogs allocates nothing (`@budget(max_heap_allocs: 0)`).
- Keys reach a text box one frame late, so that a dialog can stop them.
- Of two seats in an `alone` set, the lower number wins. A game that wants another rule, such as who pressed first in time, has `ctx.sent` and `own`.
- Only panes right in a scroll go along with it; a pane deeper inside, in a column for example, keeps its place.
