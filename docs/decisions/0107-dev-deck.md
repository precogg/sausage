# ADR 0107: The deck, one place for everything `sausage dev` shows

- **Date:** 2026-12-26
- **Status:** Accepted
- **Accepted:** 2026-12-26, by the user, with the recommendation of every open question, and with the deck lying over the game's lower edge
- **Builds on:** [ADR 0008](0008-build-run-dev.md), [ADR 0010](0010-record-and-loop.md), [ADR 0013](0013-pictures-of-play.md), [ADR 0029](0029-window-and-cursor.md), [ADR 0037](0037-typography-precision-font-cooking-and-studio-harness.md), [ADR 0042](0042-game-dev-commands-and-domain-tape-records.md), [ADR 0057](0057-dev-request-and-reply.md), [ADR 0073](0073-host-environment-and-platform-facts.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0087](0087-decision-trace.md), [ADR 0093](0093-visual-editor.md)
- **Amends:** [ADR 0011](0011-ask-the-player.md) (the card), [ADR 0020](0020-live-timeline-and-rolling-dvr.md) (the F8 strip), [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md) (the F9 HUD), [ADR 0085](0085-state-inspector.md) (the F10 panel)
- **Extends:** [ADR 0073](0073-host-environment-and-platform-facts.md) (what the safe inset says in `sausage dev`)
- **Amended by:** [ADR 0115](0115-held-world-inspection.md) (the deck gains a camera/follow pill, a Subject Card, structured actor decisions, and exact `State` focus while held)

## Open questions (all three answered by the user on 2026-12-26, as recommended)

1. **What happens to the state tree of F10?** It lies over the right side of the game. It could stay there, or become a third part of the open deck beside the tape and the console. **Answered: a part of the deck.** Otherwise one panel still covers the game.
2. **May the collapsed line cover the game in fullscreen?** **Answered: yes.** It is 6 units high.
3. **May the deck take the key left of 1 (`` ` `` or `~`) from the game?** F1 to F12 are the runner's already. This is the first ordinary key. **Answered: yes,** except while the game takes text. F2 opens the console too, for a game that needs the key and says `console_key = false`.

Decided by the user on the same day, after the reviews:

- **The deck never changes the size of the window.**
- **It lies over the game, and tells the game to get out of its way,** as the keyboard of a phone does. The drafts that were reviewed gave the game a smaller part of the window instead. That took changes to input, window and renderer that the user found too many for what they bring. Section 2 is new since then and was not reviewed.

## Context

### What there is

`sausage dev` can do a lot, and little of it can be seen or guessed. Each tool came with a key and a look of its own:

| Today | Where | What is wrong |
| --- | --- | --- |
| A yellow or red bar over the top 1/40 of the picture, a red dot, a blue line | `present` in [kept.blood](../../packages/runner_core/src/kept.blood) | Covers the game, says nothing in words |
| The card of `ask` | [ask.blood](../../packages/runner_core/src/ask.blood) | Covers the lower middle of the game |
| The strip, F8 | `timeline_hud.blood`, gone since slice 2a | Covers the lower part of the very picture one stopped to look at |
| The perf HUD, F9 | `perf_hud.blood`, gone since slice 2a | A second view of the same ticks |
| The state tree, F10 | `state_panel.blood`, gone since slice 2b | Covers the right side |

Nothing in the window names F8, F9 or F10, so whoever has not read `sausage guide dvr` does not find them. An agent can ask for a recording and nothing else: it cannot say one sentence to the person who plays, or point at a place. A person can only answer by playing. There is no console.

What the design can rest on, all checked in the code:

- **The parts exist.** The runner keeps 30 seconds with a checkpoint every 60 ticks ([dvr.blood](../../packages/runner_core/src/dvr.blood)), and the spans, counters and log lines of the same ticks. It reads any path of the state at any kept tick ([ADR 0085](0085-state-inspector.md)).
- **Everything is placed in window pixels from the top left.** The size a game is told is `view_w` and `view_h` of the polled input, which `sausage_sdl_poll_input_after` ([sdl3_shim.c](../../packages/sdl3/csrc/sdl3_shim.c)) fills from the size of the screen image. The runner passes them to the game's `draw` ([frame.blood](../../packages/runner_core/src/frame.blood)), and pictures and videos take theirs from there too ([pictures.blood](../../packages/runner_core/src/pictures.blood), [video.blood](../../packages/runner_core/src/video.blood)). `render.add_overlay` ([session.blood](../../packages/render/src/session.blood)) draws over all that the game drew, wherever it is. It takes only upright rectangles and glyphs, so it cannot draw a slash, a stroke or a clipped list. The ordered list of [ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md) (`ui.DrawList`) can.
- **The size is input.** A tape keeps `view_w` and `view_h` for each run of ticks ([tape.blood](../../packages/runner_core/src/tape.blood)), so a tick that runs again has the size it had.
- **The panels are written in OpenMono already,** cooked by [make_dev_font.ts](../../tools/make_dev_font.ts).

### What others do

- **Godot** puts the running game inside the editor, with pause (F9) and frame advance (F10) in a bar over it, and by default at the project's fixed resolution. [Its manual](https://docs.godotengine.org/en/4.7/tutorials/editor/game_embedding.html) says that window mode changes do not work while embedded. Two reports show what this costs: [`set_size` that does nothing any more](https://forum.godotengine.org/t/window-size-no-longer-modifiable-since-4-4/104705), which the writer traced to embedding, and [keys of the game that end up in the open script](https://github.com/godotengine/godot/issues/106285). *Adopted: a bar with names on its buttons beside the game. Rejected: a game in somebody else's window. Learned: the calls that size the window, and who has the keyboard, need rules and tests.*
- **Unreal's Rewind Debugger** scrubs what was recorded, and [records only after a click on Record, or by itself while its window is open](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-rewind-debugger-in-unreal-engine). *Adopted: the playhead over tracks. Rejected: having to know beforehand. Our DVR always runs.*
- **Unreal's console** completes only what was registered, and shows a variable's help [when one types `?` after its name](https://dev.epicgames.com/documentation/unreal-engine/console-variables-cplusplus-in-unreal-engine?lang=en-US). *Adopted: every command is declared with its help. Rejected: help that one has to ask for. It is in the list of suggestions.*
- **Unity** shows its [statistics as an overlay in the top right of the Game view](https://docs.unity3d.com/6000.4/Documentation/Manual/RenderingStatistics.html). *Rejected: over the game.*
- **Tomorrow Corporation's** tools rewind a game by copies of its heap. Their author [answers under the post](https://tomorrowcorporation.com/posts/how-we-make-games-at-tomorrow-corp-our-custom-tools-tech-demo) that going on another way from an earlier moment was never worth building for them. *We have that already (F5 while held) and keep it, as one button.*

The evidence is thin. These are manuals and single reports, and none says how often people use such tools. The layout comes from a clickable mockup that the user went through and changed over several rounds, with real footage and values of Ragball. That is one person's judgement of a mockup, not of a tool in daily use.

## Decision

![Stills of the mockup: drawing while held, the console, a crash, and a question over the collapsed line](../images/0107-dev-deck.jpg)

*Stills of the mockup. The game, its events and values are real, the agent's words and the error are made up. In the stills the deck is under the picture. It now lies over its lower edge. Where a still and the text differ, the text counts.*

Everything that `sausage dev` shows goes into **the deck**, a strip along the bottom of the window, over the game. The game is told how much of its lower edge is covered, and keeps its own UI above that. Two more things may lie over the picture: the one line of an `ask`, and drawings that somebody asked to see.

| Placement | |
| --- | --- |
| `packages/deck` *(new)* | Ring 1, Dev tier, `caps: []`, zero FFI, no services. Layout, hit areas, the table of commands, marks. A value goes in, and a `ui.DrawList` and actions come out. It joins the list in `dev_in_ship` ([build.blood](../../packages/cli/src/build.blood)) and Ring 1 in `AGENTS.md` |
| `packages/render` | Ring 1, Optional. An overlay may be a `UiDraws` list too |
| `packages/runner` | Ring 2, Dev. Fills in the deck's value, tells the game of the covered edge, carries out its actions. `timeline_hud`, `perf_hud`, `state_panel` and the card go away as the deck takes over what they did |
| `packages/cli` | Ring 1, Dev. `sausage say`, `sausage notes`, `sausage console` |
| Reload tier | Outside the ladder. The deck belongs to the runner and outlives every build. A change to it needs a new `sausage dev` |

No game API, `HOT_ABI` or take format changes. A game that ships has no deck, so nothing covers its edge and nothing has to be compiled out.

### 1. Three sizes

Lengths are at an ordinary density. They are multiplied by the display's scale and rounded to whole pixels.

| Size | Height | Shows |
| --- | --- | --- |
| Collapsed | 6 | A line of slashes across the window |
| Bar | 32 | State, transport, the last seconds, the agent's message, tools |
| Open | 32 and its parts | The bar, and under it the tape, the console or the state, or the tape above one of the two. And a row for messages while there is one: an error, a note one writes, or words that do not fit the bar |

F1, a click on the slashes, or the arrow at the right end goes between collapsed and the size before. The first `sausage dev` in a project starts with the bar. After that it starts as it was left (`.sausage/dev/deck.json`). `sausage dev --deck line|bar|open|off` says otherwise. Headless it is `off`, unless asked for.

### 2. Over the game, and out of its way

**The picture keeps its size.** `view_w`, `view_h`, viewports, the window and all that the game draws are the same with the deck open, collapsed or off. So nothing jumps when the tape opens, marks stay where they were put, and a tape does not depend on the deck.

**The game hears of the covered edge as a safe inset.** `platform.Host.facts().safe_insets` ([host.blood](../../packages/platform/src/host.blood), [ADR 0073](0073-host-environment-and-platform-facts.md)) already says how far to stay from each edge, for televisions and consoles, and `ui.View.begin` takes it. In `sausage dev`, `bottom` is at least the height of the deck, in the same pixels. A game that asks each frame and lays its UI out inside gets out of the way by itself. One that does not is covered there, and nothing breaks. The collapsed line and the row of an `ask` do not count, as they are small or soon gone. Host facts are not on a tape, and rules must not read them, as ADR 0073 says.

`sausage new` makes games that do this, and Ragball does.

**The deck leaves at least 240 units of the picture free,** and shows less of itself when there is no room for that.

**Clicks and keys on the deck are not the game's.** The pointer has one owner. The first button that goes down decides, and buttons, motion and the wheel are the owner's until every button is up. With none down, it is whoever it is over. While the deck has it, the game sees no buttons, wheel or motion, as over the runner's panels today (`take_mouse` in [controls.blood](../../packages/runner_core/src/controls.blood)). A click on the deck does not lock a cursor for the game again.

`look`, pictures and videos are drawn again without the deck. The game's UI is where the inset had it, so `sausage look` says `covered` when that was not 0. `sausage look --window` is new and has the deck in the picture, for tests and for agents who help with it.

### 3. The state, in a word and in slashes

The deck stays neutral grey. The first row begins with construction slashes, 8 wide, that carry the colour. The word beside them always says the same, so nothing depends on seeing the colour.

| Slashes | State |
| --- | --- |
| Grey | `Playing`. `Recording 3.2 s` has a red dot before the word |
| Yellow, still | `Held`, at a tick of the past or the newest |
| Yellow, moving | `Looping`, or replaying while held |
| Blue | An agent asks, or shows something. Collapsed: a message is unread |
| Grey, still, with the word `Editing` | The editor is open |
| Red | `Crashed`, or `Build failed` while the build before goes on |

The first that holds, in this order: `Crashed`, `Build failed` (also for assets that were refused), editing, held or looping, recording, the agent, playing. So the agent never hides what the game is doing, and an open `ask` has blue of its own in its row. The collapsed line has the colour alone. F1 shows the word.

**A crash** opens the tape, with the error in the message row. The game stays stopped with its last picture. Nothing runs again by itself, so a fixed build goes on from the last good tick as today. F8, `Look 1 s before` or a click on the tape goes back into the past, which starts the game anew there. A trap says no file and line today, only words. When a diagnostic has a place, a click copies `file:line`. A failed build changes the word and the slashes and opens nothing, as it happens all the time while somebody edits.

The colours are in one table in `packages/deck`: ground `#2b2c2a`, wells `#212220`, raised `#3a3b38`, lines `#454642`, ink `#eeede6`, dim ink `#a5a59b`, yellow `#f0b429`, red `#e2402b`, blue `#58a6f2`. Names, values, ticks and what one types are in OpenMono. Buttons, labels and messages are in Barlow Semi Condensed (500, 600, 700). Both are under the SIL Open Font License 1.1 and are cooked by `make_dev_font.ts`, with their license texts beside them. The runner gets the folder of fonts in place of one file, and `ui` gets a public way to write one line in a proportional face without allocating, as `ui.Mono` does for its cells. Corners are square.

### 4. The bar

From left to right: slashes, state and its button, frames per second (while held: how long ago, and the tick), the last seconds as a small tape that one can click, the agent's message with `Show me`, then `Draw`, `Tape`, `State`, `Console` and the arrow. Each button shows its key. In a narrow window it drops, in this order, the words of keys, the small tape and the frame rate. State, message and arrow stay.

| Key | While playing | While held |
| --- | --- | --- |
| F1 | Collapse, or back | the same |
| F2, `` ` `` | Console | the same |
| F3 | `Show me`, while a message has something to show | the same |
| F4 | Editor ([ADR 0093](0093-visual-editor.md)). Its card goes into the message row | the same |
| F5 | Record, loop, stop ([ADR 0010](0010-record-and-loop.md)) | Play from here |
| F7 | Draw (holds first) | Draw |
| F8 | Hold | Go live |
| F9, F10 | Tape, state | the same |
| Left, Right, Home, End | the game's | One tick, 60 with Shift, first, last |
| Space, L, T | the game's | Replay up to the newest tick, and again to stop where it is; loop the marked part; trail |
| `[`, `]`, -, =, Enter | the game's | Mark a part, zoom, save it as a take |

**An open `ask` has F5, F6 and F7** until it is answered, as today. `Record`, `Play from here` and `Draw` are grey for that time, also for the mouse.

**Who has the keyboard.** The game, until somebody clicks into a field of the deck or opens the console. Then the deck has all of it, the field shows a caret, and the game gets the release of every key it held. Escape, or a click on the game, gives it back. So does all that hides the field: F1, closing its part, or the editor. While held, the keys above are the deck's, and the game sees none, as today. The deck's use of text input ends with putting back what the game had asked for.

**Who gets a key** is one function, asked once a frame. The first that wants it has it, until it is up:

1. a field of the deck that has the caret, all but F1 to F12,
2. F1, always,
3. F4 and the editor, while it is open: then F3 and F5 to F10 do nothing and say so,
4. an open `ask`: F5 to F7, and SELECT with A, B, Y,
5. drawing, then the deck while held: the table above. Escape or F7 ends drawing and keeps what was not sent,
6. the deck while playing: F2, F3, F5, F7 to F10, and `` ` `` unless the game takes text or says `console_key = false`,
7. the game.

A function key that the game bound as well still does both, as today, and `dev.key_taken` warns of it. The runner takes `` ` `` and all that is typed into a field out of what the game sees. While the deck has the keyboard, a game that calls `set_text_input` each tick, as `ui` tells it to, changes only a note of the runner's, which counts again afterwards. The raw pads of an answer to an `ask` are hidden from a game that seats its own pads too, which they are not today.

When the deck needs the mouse and the game has it locked, all that opens or holds lets the cursor go (`hold_cursor`). A click on the game gives it back while the game plays, also with the tape still open. Escape does so only from a field, as otherwise it is the game's. Pads stay the game's while somebody types. Commands of the console join the runner's queue and keep the order of [ADR 0057](0057-dev-request-and-reply.md), section 3: one `request` a frame, and what follows it waits.

### 5. The tape

One set of lanes over one playhead takes the place of the F8 strip and the F9 HUD:

- **Events:** marks, cues, windows, areas and decisions, with pins where somebody drew (blue `A` for the agent, yellow `Y` for you).
- **Frame cost:** each tick against 16.7 ms. What is said of drawing is processor time, and the game's and the deck's share of handing over the frame cannot be told apart. It is labelled so. `This frame` lists the parts of the shown tick with what is usual for each, and has the switches for channels. It stands at the right of the console, or opens with a click on this lane.
- **Game speed:** the clocks.
- **Watched values:** `watch players[0].boost` adds a lane, and its × removes it.

**Lanes of watched values do not pretend.** The state of every tick is not kept ([ADR 0085](0085-state-inspector.md) says why). While the game plays, watched paths are read together, as often as the F10 panel looks now: ten times a second at most, and a twentieth of the time at most. For the past before that there are the checkpoints, whose state is there as text, one a second unless the project says otherwise. A lane draws a dot for each value it has and a step between them, never a slope. The value at the playhead is always the true one, as the game is at that tick.

**Filling in** runs one stretch between two checkpoints again, and only while held. It is a function beside `state_after` ([state_read.blood](../../packages/runner_core/src/state_read.blood)) with the same refusals: another build, loads since, an open connection, bytes that were not kept, a stopped game. It puts the game back as `state_after` does, without running `on_reload`. The one exception is a tick that traps on the way, which ends that instance: then the game goes back as after any trap, with `on_reload`, and the lane says so. A tick that played well once does this only when it does not repeat. It never starts by itself: a click on `Fill in` runs the stretch in sight, one a frame, and any key stops it. What was filled in belongs to its build and past (`Past { build, turns }`) and goes with them. Where a tick cannot run again, the lane has a gap that says why. A game that wants every tick live has `Telemetry.counter`.

**Trail** draws where a watched position was in the ticks around the playhead. It works for a value with numbers `x`, `y` and `z`, through the camera of each viewport, and only while held.

**What the old panels could do has a place:**

| Was | Is |
| --- | --- |
| F8: decisions in force at the shown tick | While held, a list at the right of the tape, whoever decided last first |
| F8: `[`, `]`, zoom, Enter, F5 | The same keys |
| F8: windows that overlap, events for each tick, what is under the mouse | The Events lane, which grows to as many rows as it needs, up to six |
| F9: spans within spans, gauges, the warning of allocations | `This frame` |
| F9: channels, log level, text size | `This frame`; `perf` and `log` in the console; `sausage dev --text` |
| F9: log lines | `This frame`, until the console has them |
| F10: tree, folding, search, the star, what changed, compare with this | The state part, with the same functions of `observe`. The star adds a lane, before there is a console |
| `--timeline`, `perf hud`, `[dev.panels]` | Still read. They open the part that took over. `state.json` keeps `perf` and `state_panel` for one release beside `deck` |

### 6. `say`: an agent's words and drawings

```sh
sausage say "It clips the wall here" --at 23410 --arrow 0.61,0.40,0.55,0.48 --label 0.61,0.38,"inside the wall"
sausage say "Is the jump better now?" --wait
sausage say --wait 7f3a-12
sausage say --clear 7f3a-12
```

- **It never stops or covers the game.** The words appear in the bar. `Show me` holds the game, goes to the tick and shows the drawing. Without `--at` or marks there is nothing to show, only `Reply`. Collapsed, the line turns blue.
- **The newest message is in the bar.** The last 50 are in the console, and their pins on the tape for as long as their ticks are kept. `--at` a tick that is not kept is `dvr.out_of_range`, before anything is shown.
- **Each message has an id,** the session and a number, which `say` prints. `--wait` with words waits for the reply to that message, and `--wait ID` goes on waiting for it. It ends with the reply, or after 100 seconds with exit code 4, as `ask` does, and a reply that comes later is kept for the next `--wait ID`. `--wait` alone works while one message is open, and else is `say.which` with their ids. `say` posts first and prints the id at once, also with `--wait`, so a wait that is cut off can go on. Replies are on the disk, so `--wait ID` finds one after `sausage dev` started again too. Without one, an id of an earlier session is `say.gone`. `--clear` takes an id or `--all`, and whoever waits for that message gets `say.cleared`.
- **A pin knows its past:** session, build, `turns` and tick. When that moment was played over or is no longer kept, `Show me` is grey and says so, and never shows the drawing on another past. Marks without `--at` belong to the tick shown when the message comes in, and the answer names it.
- **It is only text.** No part of it is ever run as a command or opened as a link. A message has 400 characters at most, and what a font does not have is shown as a box.

**Marks** are one Blood type, `deck.Mark`, for both sides: `Pen { points }`, `Arrow { from, to }`, `Ring { at, radius }`, `Box { rect }`, `Label { at, text }`. A radius is a part of the height, and a ring is round. A box is x, y, width, height, and `--bbox` takes left, top, right, bottom as `sausage frame` prints them. The flags above are the short form of it, `--marks FILE` takes a JSON list, and `sausage guide say` has both. Places are parts of the game's picture, from 0 to 1. `--in 1280x720` takes pixels of a picture that size instead, such as those of `sausage look` or the boxes of `sausage frame` ([ADR 0105](0105-frame-projection.md)). A number above 1 without `--in` is refused with that as the fix, and one that is not finite always. A message has 64 marks and 2,048 points at most. They go to the runner as a file, not in a line of its input.

A drawing belongs to a tick and to the shape of its picture. It shows at its tick and for a second after it. When somebody has given the window another shape since, the deck says so beside it.

### 7. Notes: a person's drawings and words

F7 holds the game and shows `Pen`, `Arrow`, `Label`, `Undo`, `Clear`. Ink is yellow, the agent's is blue. `Undo` and `Clear` touch only what was not sent. `Send` writes `.sausage/dev/notes/<id>/`:

- `note.json`: id, tick, text, the marks, the message it replies to, build, size of the picture,
- `picture.png` as the game was, and `marked.png` with the marks, as an agent sees pictures better than coordinates. The runner writes raw pixels and `sausage dev` makes the PNG, as for `look`,
- `take/`: the last five seconds before that tick, as `dvr export` saves them. Where that is refused, the note is sent without it and says why.

The folder is written under another name and renamed when it is whole, so nobody reads half a note. `sausage notes` prints those nobody has read, `sausage notes --wait` does the same and waits only when there is none, and both take `--json`. Whoever prints a note has claimed it, by renaming it to `read/<id>`, so of two agents one gets it. A claimed note is still there under `--all` and by its id, should the reader have died. `--keep` looks without claiming. **A reply is not a note.** It goes to `.sausage/dev/replies/<message id>/`, which only `say --wait ID` reads, now or later. `sausage notes` names a reply that nobody took, with the command to get it, and does not claim it. Notes are files, so they outlive `sausage dev`. Only the `sausage dev` that takes the project's requests ([ADR 0057](0057-dev-request-and-reply.md)) has messages and notes, and in another the buttons say so. **An agent is not told by itself**: nothing can wake one that has ended its turn. So `ask`, `say`, `look`, `loop wait` and `request` say `notes: 1` in their answers while some are unread, and the bar says `Sent, not read yet` until one is. The 20 newest are kept, and unread ones always.

### 8. `ask` in one line

The card becomes one row, as wide as its words, that sits at the left on top of the bar, or of the collapsed line. It is the only thing that comes up by itself.

| | F5 | F6 | F7 |
| --- | --- | --- | --- |
| Asked | Record | Send the last 10 s | Skip |
| Recording | Stop | Start over | |
| Repeating | Send | Again | Skip |

F5 always goes on, F6 does it again, F7 skips, as in [ADR 0011](0011-ask-the-player.md). New is F6 in the first row: often the thing has just happened. It takes the 600 ticks up to now, or what is kept if that is at least 60. First it looks whether they can run again, saves them as a take, and starts the loop with them. From there all is as after `Stop` and `Send`: the first pass makes the pictures, and then the answer goes out. Until the loop starts, a step that fails leaves the game where it was and the question open, with the reason in the row. After that it is a repeating take like any other, and a trap or a picture that cannot be written ends as it does today after `Send`. It is not offered without a DVR, after a crash, or when the ticks cannot run again. On a pad it is SELECT + B. Words that do not fit in the row end in `…`, and the whole text is in the message row, which F1 shows.

The row is 34 high and covers that much of the picture's lower left while it is there. `[dev.deck] ask = "top"` in `sausage.toml` puts it at the upper edge, for a game with its own things at the bottom.

### 9. The console

A log, and a line to type in. Suggestions stand right over the prompt with their help, Tab completes, and paths of the state complete with their values. A click on a line of the log goes to its tick, and lines after the playhead are dimmed. The log has the game's `Telemetry.log`, builds, diagnostics and messages.

**One table describes every command**: name, arguments with their kinds, help, key, button. The bar, the suggestions, `sausage guide console` and the CLI are made from it, so a command cannot exist without its help, and a test compares the table with what the runner carries out. A slice adds the rows of what it builds. It has `hold`, `resume`, `back`, `step`, `goto`, `watch`, `unwatch`, `trail`, `loop`, `take`, `draw`, `hide`, `perf`, `log`, and `request`, which passes the rest of the line to the game's own `on_request` ([ADR 0057](0057-dev-request-and-reply.md)). There is no shell, and no command that sets a value: a state is changed by the game's own words, as before.

`sausage console "goto 412"` does the same from outside and answers when it is done. `sausage console --list` prints the table. Both people and agents write what is meant: `goto 412`, `goto -2s`, `back 2s` and `step 60` are read, an unknown word is `console.unknown_command` with `did_you_mean`, and a time or tick that is not kept names the nearest that is.

### 10. The commands, in one table

| | `say` | `notes` | `console` |
| --- | --- | --- | --- |
| Flags | `--at`, `--pen`, `--arrow`, `--ring`, `--box`, `--bbox`, `--label X,Y,TEXT` (all after the second comma is text), `--marks FILE`, `--in WxH`, `--wait [ID]`, `--clear ID` or `--all`, `--timeout` | `[ID]`, `--all` (read ones too), `--keep`, `--wait`, `--timeout` | `"COMMAND"`, `--list`, `--outcome ID`, `--timeout` |
| `--json` | `ok`, `id`, `tick`, `shown` (`bar`, `line` or `off`), `reply` | `ok`, `notes: [note]`, each with its folder, `read` and `claimed_at` | `ok`, `id`, `command`, `tick`, `held`, `result` |
| 0 | Taken, or the reply came | Printed, also none | Done |
| 1 | Refused, with the diagnostic | the same | the same |
| 2 | Wrong words | the same | the same |
| 4 | No reply in time, with the command to go on waiting | the same | the same, and whether it may still happen. `--outcome ID` asks again without doing it again, as in [ADR 0057](0057-dev-request-and-reply.md) |

`--timeout` is 100 seconds for a person and 10 for the runner. The three are new words in `VERBS`, and `sausage new` tells of them in the `AGENTS.md` it writes. `notes` in the answers of other commands is there only when it is not 0. `[dev.deck]` in `sausage.toml` has `ask` and `console_key`.

### 11. How it meets the invariants

- **Game-agnostic:** the deck knows ticks, paths, records and pictures. Fields of a game appear only as paths that somebody typed.
- **Rings:** `packages/deck` needs nothing. All windows, files and clocks are the runner's.
- **Postel's Law:** sections 6 and 9. Every refusal is a `core.Diagnostic`.
- **Zero allocations:** layers, lanes and rows are kept and cleared. A frame of the bar in which only numbers change allocates nothing (`@budget(max_heap_allocs: 0)`).
- **Dual parity:** `deck.Mark` and a note are Blood types with `std.Json`. Flags and files make the same values.
- **Observability:** `deck` in `.sausage/dev/state.json` has its size, word, colour, the inset, who has the keyboard, the open parts, messages, unread notes, and what the last frame of it cost. `sausage look --window` shows it.
- **Ship and dev:** `check.ship_imports_dev` refuses `packages/deck` in a game.

### 12. When something is missing

| | |
| --- | --- |
| No window | No deck. `say` is refused with `say.no_window`, as `ask` is. `console` works, but for what needs somebody to look |
| `--deck off` | Nothing of the deck is drawn but the row of an `ask`. F1 brings the bar. Messages wait and are told of in the terminal |
| `--dvr 0` | No tape of the past. Hold works at the newest tick; `goto`, `back` and pins are `dvr.empty` |
| Crashed | Reading and the tape work. What needs ticks to run is `dvr.game_stopped`, until somebody goes back into the past |
| Editor open | The bar says `Editing`. The tape and drawing wait, as they do today |
| The game ignores the inset | Its UI is under the deck. F1 collapses it |

## Rollout

Each slice is complete and leaves `sausage dev` usable. A slice takes out what it replaces.

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/deck` with bar, slashes and collapsing; draw lists as overlays in `render`; the inset; clicks on the deck; fonts; `look --window`; removes banner, dot and loop line; Ragball and `sausage new` follow the inset | — | Runner tests: a press that begins on one side and ends on the other, the wheel, the inset with the deck open, collapsed and off, and with the preset of a console; `view_h`, window and picture are the same in all three; each state has its word and colour. A tape made with the deck open repeats tick for tick without it. Allocation budget. `dev_proof --deck`, and Ragball looked at with the bar and without | built |
| 2a | Tape with events, frame cost, clocks, decisions and `This frame`; removes the F8 strip and the F9 HUD | 1 | What `hud_tests.blood` and `dev_proof` say of F8 and F9 holds of the tape, row for row of the table in section 5. 30 s with 32 events a tick are all there; with 96 the tape says how many were lost. The cost is no more than the strip and the HUD now, measured before and after | built |
| 2b | Watched values from looks and checkpoints; the state tree as a part; removes the F10 panel | 2a | Each dot is the value in `states.jsonl` of the same ticks. What `dev_proof --state` says of F10 holds of the part | built |
| 2c | Filling in, trail | 2b, takes repeat | A gap for each refusal of `state_after`. State, physics, mixer, loads and checkpoints are the same after filling in as before. A tick that traps on the way leaves a game that plays. A key stops it within one stretch. The trail lies on the watched thing in each viewport | planned |
| 3a | `say` with words, F3, `Reply` in a line of its own, marks, `--wait` | 1 | A test for each refusal; two agents that wait at once each get their own reply; a late reply; a pin whose past was played over; control characters and 400 letters; `dev_proof --deck`: `Show me`, and the mark lies on the same thing of the picture with the deck collapsed and open; the editor's card in the row | built |
| 3b | `ask` as a row, and the last 10 s | 1, takes repeat | The checks of ADR 0011 on the row; the last 10 s end in a take that loops, with pictures; each failure before the loop leaves the question open; at the upper edge; pads, also in a game that seats its own | built |
| 4 | Drawing and notes; `sausage notes` | 2a, 3a, takes repeat | `dev_proof --deck` draws, undoes, sends; two `sausage notes --wait` at once and one gets it; neither gets a reply; a note cut off while it is written is never seen; `note.json` read back gives the same marks; a note without a take says why | planned |
| 5 | Console, `sausage console` | 2b, 4 | Every row there is by then runs, from the console and the CLI, with the same answer; two requests typed at once keep their order; completion of paths; the game sees no key typed there and no key stuck | planned |

“Takes repeat” is not a slice of this. A bug by which takes of Ragball go another way than their recording is being looked at apart from this (`fix/deterministic-take-replay`). It has to be on `main` before the slices that name it.

## Alternatives considered

- **A window that grows with the deck:** the first draft had it. The user refused it: a window that changes its size by itself is bad to use, and each desktop would do it another way.
- **A smaller part of the window for the game:** the second draft had it. Nothing of the picture is covered, but its shape changes with each panel, marks no longer fit it, and input, window calls and the renderer all need to know of the split. An inset does most of that with what there is.
- **The deck at the top:** scores and clocks are there as often as prompts are below, and a timeline is looked for under the picture.
- **Panels in several places over the game, better drawn:** what there is today. They cover the most of the picture one stopped to look at, and the game cannot know where.
- **A second window:** covers nothing either, and could stand on another display. But it hides behind the game, needs a second swapchain in `sdl3`, takes the focus from the game with every click, and Wayland does not let us place it. The deck's layout would allow one later.
- **The picture shown smaller above the deck while held:** nothing is covered then, and the game need not know. It is left for later, should the tape be found to cover too much.
- **A tool in the browser or terminal:** more room and easier text. But one has to look away from the game, and it cannot draw on the picture. All that the deck knows is in the CLI as JSON for whoever wants to build one.
- **The whole bar in the colour of the state:** tried in the mockup. The user found it garish, and the slashes tell the same.
- **Letting `say` pop up:** an agent that says much would then cover the game. Only a question may.
- **Showing one mono font everywhere, or a bitmap font:** both tried. Labels got too wide, and bitmap letters looked dated and do not scale.

## Limits & risks

- **Pre-mortem, nobody follows the inset:** games are written without a deck in mind, and their prompts lie under it. *New games follow it from the start, and Ragball is the example. It is the same work that a television needs.*
- **Pre-mortem, keys:** the console keeps the keyboard, and the player thinks the game hangs. *A caret and a coloured field show who has it, a click on the game gives it back, and a test looks for stuck keys.*
- **Pre-mortem, nobody reads the notes:** a person draws, sends, and the agent has long ended its turn. *The bar says that it was not read. More than that we cannot do from here.*
- **Pre-mortem, the deck costs frames:** the tape changes what it measures. *What it takes to prepare is a span of its own (`ui_overlay` in `render`). Its share of the handing over and of the GPU is not, and slices 1 and 2a measure it with the deck open and off.*
- **The open deck covers the world behind it.** The bar covers 32 units, and the tape about 200 of 720. A game can move its UI, not its ground.
- **`look` shows the UI where the inset had it.** Collapse the deck, or use `--deck off`, to see the UI as it ships.
- **Text for people is English,** as in the rest of the tools, and there is no screen reader support.
- **Not measured yet:** all costs of the deck.

## As built

### Slice 1

2026-12-26. The bar, its line and the inset, as planned but for this:

- **What the bar's buttons do is what there is.** F8, F9 and F10 still open the old strip, HUD and panel, which stand above the bar until slices 2a and 2b take their place. So the tools are `Record`, `Cost` and `State`, and while held also a tick back, a tick on, `Record from here` and `Save take`. The `ask` card and the editor's notices are where they were, above the bar.
- **`--deck open` means the bar,** as nothing opens under it yet.
- **A crash opens nothing,** for the same reason. Its words, which name file and line where the trap does, stand in the message area of the bar, and the button beside `Crashed` says `Look back`. A failed build says that the terminal has the error.
- **`sausage host` and `state.json` tell of the inset** as the game hears of it, and `state.json` has `deck`: size, state, slashes, height, inset, who has the mouse, and what the last frame took.
- **The editor keeps off the bar too.** Its panels and words lie in what is left (`ViewportIn.covered`). The scene and its handles go by the whole window.
- **Overlay lists have clips but no masks** (`ui_draw.overlay_mask`).
- **A click on what the runner holds the cursor for** does not lock it for the game again, which `sdl3` had to learn (`sg_win_click`).
- **`game.draw` of `sausage new`, Ragball and `examples/fireflies` needs `platform.Host`,** so a test that calls it provides `platform.StaticHost`. Menus of `sausage new` do not follow the inset: they are laid out in the tick, where host facts must not be read. They stand in the middle.

**Measured** in Ragball at 1280 by 720, without a window, 300 frames each, once with the bar and once without: laying the bar out took 9 us in the frame we looked at, `ui_overlay` is under 0.05 ms in both, `gpu_submit` 0.6 and 0.5 ms and the frame 1.2 ms in both at the median. No tick used the heap. The time on the GPU was not measured.

**Checked:** `dev_proof --deck`, `--code`, `--edit`, `--state` and `--spine` on Linux, and pictures of Ragball in each state. A real window, a mouse in a hand, a display with a density above 1, Windows and macOS were not: `deck-by-hand` in `compat/checks.toml` says what to look at.

### Slice 2a

2026-12-26. The tape and `This frame`, as planned but for this:

- **A tick is a whole number of pixels wide, or a pixel a whole number of ticks.** Otherwise the lines of the costs flicker while the tape runs. So how many ticks are in sight follows from the width of the window: about nine seconds at 1280, and `-` and `=` halve and double it.
- **The Events lane** has the words of marks and cues in its first row, how many events each tick told of in the next when there are any, and windows and areas below, each in the first row that is free. An area is drawn from where somebody comes in to where they leave. The lane, and those of clocks (up to three), only grow while the tape is open, as a game moves its UI each time the deck changes its height. What finds no row is counted.
- **The bar tells of the tick under the mouse,** in place of a line of its own, and of the shown tick while the game is held. It says word for word what the strip said.
- **Decisions** stand at the right in windows at least 1000 units wide, and keep that place while the game is held, also at a tick without any. In a narrower one `sausage dvr timeline --at` has them.
- **`This frame` lies under the tape, over the whole width,** as there is no console beside it yet. Both ends of the Frame cost lane open it. It has the seven longest parts, or eight when that is all, with what is usual in the ten seconds before. While the game plays it changes four times a second.
- **Frame cost** is the tick and drawing it, on the processor. How long the frame took with its waiting is in the words about the tick and in `This frame`. The lane is as high as the most in sight needs, from 4 ms on, and says so. A tick above 16.67 ms is yellow, and one far above the usual is bright.
- **F8 and a crash open the tape only for as long as they last.** F9 opens it to stay. With `--deck off` neither shows anything, and F9 or F1 brings the deck.
- **Space and L** came with this slice, and a button for each. L goes round the marked part. The trail is in 2c.
- **An error has its row only when a crash opened the tape,** with `Look 1 s before` at its end. A failed build stays in the bar.
- **F9 waits while the editor is open,** as F5 to F8 and F10 did.
- **A click on the deck that runs ticks is carried out where the keys are.** In slice 1 that was outside of what catches a trap.
- **`state.json`:** `deck.open` has the parts that are drawn, and `deck.from` and `deck.to` the ticks in sight. `perf.hud` is still there: `Compact` is the tape, `Expanded` the tape with `This frame`.

**Measured** in Ragball at 1280 by 720, without a window, 300 frames each, in µs of processor time:

| | `ui_overlay` mean | half are under | 95 % are under | longest | `gpu_submit`, half are under | the frame, half are under |
| --- | --- | --- | --- | --- | --- | --- |
| Before, the strip | 95 | 70 | 244 | 446 | 354 | 970 |
| The tape | 125 | 114 | 216 | 313 | 301 | 917 |
| Before, the strip and the HUD | 106 | 86 | 247 | 412 | 278 | 887 |
| The tape and `This frame` | 133 | 119 | 246 | 410 | 354 | 974 |

So the slowest frames cost what they did, but **preparing a usual one takes about 0.03 ms more than before, which is above what we asked of this slice.** No tick used the heap. Other work ran on the machine, and the two sides were measured hours apart, so small differences say little. The time on the GPU was not measured.

**Checked:** `hud_tests.blood` is now `tape_part_tests.blood` and `tape_tests.blood`, and has a test for each row of the table in section 5 that is of F8 or F9. 1800 ticks with 32 events each are all on the tape, and with 96 it says that 115200 were lost. A test drags, steps, runs again and repeats a part with a mouse and keys in a running game. The parts `--deck`, `--state`, `--edit`, `--code`, `--show`, `--loads`, `--keeper`, `--spine` and `--session` of `dev_proof` pass on Linux. A real window with a hand on the mouse, a density above 1 on a real display, Windows and macOS were not checked.

### Slice 2b

2026-12-26. The state is a part of the deck, and watched values are lanes of the tape. As planned but for this:

- **The state lies under the tape, over the whole width, in columns.** The panel of before was as high as the window and 62 letters wide. This one is a quarter of the window high (176 to 360 units), and when a column is full the tree goes on in the next, so that at 1280 by 720 there are 32 rows in sight. While the game is held, `Changed` stands at the left of it.
- **It needs no tape.** F10 while the game plays with the bar alone brings the bar and the state, 208 units.
- **`This frame` and the state share one place,** and opening one closes the other. Both at once would leave less than 240 units of the picture at 720.
- **When there is no room** the lanes go first, then the state gets lower, down to 82 units, and then the tape gives way to it, as somebody asked for the state.
- **A click on a value watches it,** as there is nothing to unfold. The star is a yellow diamond, which a row shows while the mouse is over it. A row of `Changed` does the same.
- **Up to six lanes.** What else is watched is counted beside the ruler. Numbers have the least and the most in sight as their foot and top, false and true are 0 and 1, and all else is a box with its words for as long as each look found the same.
- **The value at the right is bright when it was read at the shown tick,** and dim when it is one of before. The bar says of the tick under the mouse what was read there, or that nothing was, and when it was read last.
- **Values are read also while the tape is closed,** so that they are there when the game is held. With `--deck off` and in the editor they are not. All of it together, with the checkpoints, takes a twentieth of the time at most while the game plays.
- **What another build played stays,** as it was so when it was played. A tick that somebody goes to has its dot made anew. What came after a tick goes when the game goes another way from there.
- **`deck.json` keeps the watched paths** and whether the state was open.
- **For agents and tests:** `deck.watched` in `state.json` has for each path how many dots there are, and the last one with its tick. The runner's command `watch` adds a lane or takes it away. The console of slice 5 will have it as `watch` and `unwatch`.

**Measured** in Ragball at 1280 by 720, without a window, 300 frames each, with a state of 29 KB. `ui_overlay` in µs of processor time:

| | mean | half are under | 95 % are under | longest |
| --- | --- | --- | --- | --- |
| The tape alone | 96 | 86 | 174 | 293 |
| With three watched values | 175 | 129 | 480 | 588 |
| With the state | 148 | 113 | 386 | 505 |
| With both | 195 | 119 | 659 | 760 |

The slow frames are those with a look, ten a second. No tick used the heap. Other work ran on the machine. The time on the GPU was not measured.

**Checked:** a runner test plays 90 ticks with a value watched and compares each dot with the state of its tick, run again as an export does for `states.jsonl`. It does the same after going back, after a request that changed a held tick, and for a path that is not there. The tests of the panel are now `state_part_tests.blood` here and in `packages/deck`: folding, finding, scrolling, picking a tick to compare with, what is typed, windows from 300 to 3840 pixels wide, and no memory taken by a frame in which nothing of it is new. `dev_proof --state` has a check for a lane. It was changed for this and not run, as it runs apart from merges. A real window with a hand on the mouse, a density above 1 on a real display, Windows and macOS were not checked.

### Slice 2c

### Slice 3a

2026-12-26. `sausage say` is built, with `Show me`, `Reply` and drawings. As planned but for this:

- **The message is in the bar while nothing is open.** With the tape open it has a row of its own right under the bar, 28 units high and 18 more for each further line. A click on words that do not fit, and `Reply`, open that row without the tape. The row gives way before the tape does, but not while somebody types.
- **F3 does what the message offers:** `Show me`, then `Hide`, and `Reply` where there is nothing to show. The game stays held after `Hide`.
- **A × puts a message away.** Whoever waits gets `say.dismissed` and exit code 1. Without it a message that wants no answer would stay for ever.
- **`2 of 3`** goes to the other open messages, as the console with the last 50 is slice 5. A new message does not push away one that is shown, or that somebody answers. When 50 are open the next is refused with `say.too_many`.
- **The slashes are blue only while the word is `Playing`,** as the table in section 3 has it. Held, they are yellow, and the message has a blue mark of its own. Collapsed, they are blue until somebody has seen the message.
- **A message about older code is still shown,** with a note that the code is newer. That tick is played again by the new code, so greying it out would take away every message whenever somebody saves.
- **`Played over` and `No longer kept`** stand where `Show me` was, grey.
- **While somebody types, the keyboard is the deck's.** What the game asked of text input is noted and holds again afterwards. Enter sends. Escape puts the line away and keeps the draft. F1, or a click on the game, ends typing too.
- **The editor's notices use the row,** with a yellow mark. With the deck off or collapsed the card of before is there.
- **With `--deck off`** the terminal of `sausage dev` prints the words, and `say` tells the agent that nobody sees them yet.
- **A letter that the font lacks is a `?`,** not a box.
- **`--json --wait` prints one document at the end,** and the id at once on the error stream. The number of an id is enough within one session. `reply_tick` says when the answer was given.
- **The newest 50 replies are kept** in `.sausage/dev/replies`.

**Measured** in Ragball at 1280 by 720 without a window: with a message in the bar, half of 300 frames spent under 0.05 ms on `ui_overlay`, as without one, and the longest was 0.4 ms. Held with the tape open, laying out the deck took 0.15 to 0.21 ms a frame, and 0.23 to 0.24 ms with a drawing of three marks. These are six frames each. No tick used the heap. The time on the GPU was not measured.

**Checked:** a runner test plays a game in which two agents speak, and somebody shows, hides, answers and dismisses. It has the refusals, a moment that was played over and one that is no longer kept, 50 open messages, and that no key reaches the game or the tape while somebody types. The CLI's tests have two agents who wait at once, a late reply, and one after `sausage dev` started again. The drawing of a held tick in Ragball is the same to the byte with the deck collapsed and open. `dev_proof --deck` has checks for all of this from outside. It was changed for this and not run, as it runs apart from merges. A reply typed by a person in a real window, a density above 1 on a real display, input methods for other scripts, Windows and macOS were not checked.

### Slice 3b

2026-12-26. `sausage ask` is a row, and F6 sends what was just played. As planned but for this:

- **Words that do not fit go on in further lines,** up to six and half of the picture, 18 units each. So all of the question is there also with the deck collapsed or off, and F1 is not needed for it. While somebody records it is one line that ends in dots, as the game has to be seen then.
- **F6 sends as many of the last ten seconds as can run again,** if that is at least one second, and the button says how many. After a reload that is what the new build has played. Without such a second there is no button, and F6 says why.
- **Held at a tick, it sends the ten seconds up to that one,** so somebody can go back to where it happened first.
- **What failed is said in the row** for eight seconds, with a red mark, and then the question is there again. `ask` goes on waiting.
- **The keys that are named are those of what was used last:** F5 to F7, or `SELECT +` and A, B and Y.
- **A game that seats its own pads** no longer sees SELECT and what goes with it while an agent asks. Before, only the seats of the window were watched, and there a pad could not answer.
- **The bar says `Sent`** once it was.

A pass of `Send last 10 s` ends as a recording by F5 does. In Ragball the first pass says `same: false` for both, and later ones `same: true`, while `loop run` finds none of the 600 ticks different. So the state is the same, and what differs is something else that a checkpoint has, such as sounds. It was so before, and why was not looked into.

**Checked:** a runner test asks, records, starts over, repeats and skips by keys and by a click on the row, and sends what was just played from a held tick with SELECT + B: the take has those ticks, its first pass ends as it did, and then the answer goes out. A folder that cannot be written leaves the held tick, the state, the tape and the question as they were. A game that seats its pads is answered by one and does not see it. The row is tested in windows from 1 to 3840 pixels, at the upper edge, over each size of the deck, and takes no memory in a frame in which only its seconds change. In Ragball, F6 sent 600 ticks with 12 pictures. `dev_proof --deck` has checks for it. It was changed for this and not run. A gamepad in a hand, a density above 1 on a real display, Windows and macOS were not checked.

### Slice 4

### Slice 5
