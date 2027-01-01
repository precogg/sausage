# ADR 0122: Touch Input: Fingers in the Tick, One Owner for Each, and Sticks on the Glass

- **Date:** 2026-12-31
- **Status:** Proposed
- **Builds on:** [ADR 0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md), [ADR 0072](0072-a-game-seats-its-own-pads.md), [ADR 0084](0084-headless-replay.md), [ADR 0114](0114-web-stack.md), [ADR 0120](0120-android-target.md), [ADR 0121](0121-openxr-stereo-and-6dof.md)
- **Requires:** [ADR 0120](0120-android-target.md) slices 1 to 3 for slice 7 only

## Open questions

1. **Are fingers a part of `InputFrame`?** It is how poses came in, and every take, loop and test then has them. The frame that is being played grows by 216 bytes, to 896. The recorder keeps nothing of it without a touch screen, and slice 1 also takes the 240 bytes of XR out of it. The other way is a service of its own, whose bytes the game would have to keep for replays. *(Recommended: in `InputFrame`.)*
2. **Browser first, or Android first?** ADR 0120 has not run on a device yet. A browser needs no APK, and any phone can open the page if it has WebGPU. *(Recommended: browser first, slice 6; Android is slice 7. If no phone at hand has WebGPU, slice 7 closes the test on hardware.)*
3. **How does text get in on a phone, later?** Key events alone are not enough, not even for Latin letters: a system keyboard need not send any. There are three ways. *A bridge* of our own to Android's text input is a little Java, where the APK has none today. *A keyboard that the game draws* needs no Java and also serves gamepads and VR, but has no suggestions and no input methods, such as for Chinese. *`GameActivity`* has all of it, and brings Java and AndroidX. *(Recommended: none in the first version. Then the drawn keyboard for names and codes, and the bridge when a game needs chat.)*

## Context

A game asks for two thumbs on sticks or a stick and the camera, and for a map that is dragged and pinched, on Android phones and tablets and in browsers.

### What the code has

- **One pointer.** `SeatInput` in [types.blood](../../packages/platform/src/types.blood) has one mouse. [input.ts](../../packages/web_host/web/input.ts) drops every pointer that is not primary, and makes a mouse of the first finger, which stays where the finger left. The page already has `touch-action: none` ([web.blood](../../packages/cli/src/web.blood)).
- **Android throws input away.** `sausage_android_idle` in [activity.c](../../packages/android_host/csrc/activity.c) empties the queue.
- **`ui` holds one thing at a time** (`CaptureOwner` in [pointer.blood](../../packages/ui/src/pointer.blood)), and a button sends when the mouse goes *down* (`press_item` in [focus.blood](../../packages/ui/src/focus.blood)). With a finger that would press whatever a scroll begins on. Views have no numbers of their own: the root of each has the same id.
- **The view is not in the game's state,** but `ScrollState` is. How far a wheel turned a list reaches it only a tick later, through the view (`scrolls_before` in [controls.blood](../../packages/ui/src/controls.blood)). A tick that runs again from a checkpoint would not know what a finger held, or how far it went. Games also build the same view twice, in `tick` and in `draw`.
- **Facts are on no tape.** `HostFacts.safe_insets` and `WindowState.content_scale` are read outside of the input. A take from a phone, played on a desktop, would lay out its buttons elsewhere, and the same finger would miss them.
- **The recorder keeps whole frames.** [dvr.blood](../../packages/runner_core/src/dvr.blood) has room for 1,860 of 680 bytes, 1.26 MB, of which 446 KB are for XR, also without a headset. [tape.blood](../../packages/runner_core/src/tape.blood) has up to 36,000. Pads are kept only from the first tick that has some.

### What others do

| | What they do | What goes wrong |
| --- | --- | --- |
| [Unity](https://docs.unity3d.com/Packages/com.unity.inputsystem@1.14/manual/Touch.html) | Touches with id and phase; warns that polling the device misses changes. [On-screen controls](https://docs.unity3d.com/Packages/com.unity.inputsystem@1.14/manual/OnScreen.html) feed a made-up gamepad | [Nothing stops a click on the UI from reaching the game too](https://docs.unity3d.com/Packages/com.unity.inputsystem@1.14/manual/UISupport.html). Made-up pad and finger take the device from each other |
| Godot | [`VirtualJoystick`](https://docs.godotengine.org/en/stable/classes/class_virtualjoystick.html), fixed, where the thumb lands, or following it. [`TouchScreenButton`](https://docs.godotengine.org/en/stable/classes/class_touchscreenbutton.html) is not a UI control | Ordinary buttons need a mouse made of touches, so [with that off, buttons](https://forum.godotengine.org/t/multitouch-with-ui-buttons/133982) and [lists](https://forum.godotengine.org/t/scrollcontainer-fails-to-scroll-on-android-when/145698) stop working |
| Unreal | [`UTouchInterface`](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Engine/UTouchInterface): buttons and sticks as an asset, in a layer of their own | [Only what was touched first works](https://forums.unrealengine.com/t/virtual-joystick-conflicts-umg-buttons/314905), and [the layer on top takes all touches](https://forums.unrealengine.com/t/virtual-joystick-captures-touch-input/350614). Both threads are old |
| [SDL3](https://wiki.libsdl.org/SDL3/CategoryTouch) | Finger events, with cancel, from 0 to 1 across the window; [also a mouse by default](https://wiki.libsdl.org/SDL3/SDL_HINT_TOUCH_MOUSE_EVENTS) | Each program has to throw away one of the two |
| [Pointer Events](https://www.w3.org/TR/pointerevents3/) | Mouse, pen and touch as one; a pointer that went down on an element stays with it; `pointercancel` when the browser takes over | `touch-action` has to be said beforehand |

**On size:** Android asks for [48 dp, about 9 mm](https://support.google.com/accessibility/android/answer/7101858?hl=en), Apple for [44 pt for controls in frequent use and 28 pt for others](https://developer.apple.com/design/human-interface-guidelines/game-controls), and WCAG for [24](https://www.w3.org/WAI/WCAG22/Understanding/target-size-minimum.html) or [44 CSS pixels](https://www.w3.org/WAI/WCAG22/Understanding/target-size-enhanced.html). Apple also advises a floating stick, and dragging the camera directly.

**We adopt** ids and phases, a finger that stays with what it began on, a floating stick and direct camera drag. **We reject** a mouse beside the touches, a separate layer for sticks, a made-up gamepad, and gestures from the system, which are not the same everywhere and could not be replayed.

## Decision

| What | Ring | Module tier | Reload |
| --- | --- | --- | --- |
| `Touch`, `TouchInput`, `Fingers`, `TouchScript` in `platform` | 1 | Core | A changed layout of the first two needs a new host |
| `TouchPad` in `input`, its look in `input_ui`, fingers in `ui` | 1 | Optional, as they are | With the game's code |
| Touches in `web_host`, `android_host` | 2 | As they are | Restarts the host |

No new package, and no native dependency. **The first version** is slices 1 to 7.

### 1. The contract

```blood
pub struct Touch { pub id: u32, pub flags: u32, pub from_x: f32, pub from_y: f32, pub x: f32, pub y: f32 }
pub struct TouchInput {
    pub count: u32, pub points: f32              // pixels in one point; 0 without a touch screen
    pub safe: SafeInsets
    pub all: [Touch; 8]                          // in the order in which they came down
}
// InputFrame.touch, and Input.take_touches(on: bool)
```

- **A game asks for it** with `Input.take_touches(true)` in `on_reload`. Until then the first finger is the left mouse button, as in the browser today, and `touch` is `TouchInput {}`. After it, touches come and no mouse is made of them. That mouse goes up only after a tick has seen it down, and leaves the view in the tick after. A real mouse is always a mouse.
- **The setting follows the build, as `bind_keys` does:** a build that is refused changes nothing, one that does not ask has it off, and a tick that runs again leaves it alone. A change cancels every finger and drops what was polled before it. The trial tick of a new build gets its fingers without flags.
- **Ids** count up from 1 in one run of the host, whatever the system does with its own.
- **Flags** are `BEGAN` (1), `ENDED` (2) and `CANCELLED` (4), which always comes with `ENDED` and beats it. A tap shorter than a tick has `BEGAN` and `ENDED`; a finger that rests has none. An ended finger is in exactly one tick.
- **Places** are pixels of the view, as the mouse's. `from` is where it was in the tick before, or where it landed. `followed_by` joins fingers by id, with the first `from`, the last place and all flags. `after_tick` takes ended ones out, clears the flags and puts `from` to where the finger is.
- **A point** is 1 dp on Android and 1 CSS pixel in a browser. Every distance below is in points.
- **Eight fingers.** A ninth at the same time does not count until it is up. One that only finds the places of ended fingers that no tick has seen yet waits in the host, also with its end: `poll_after` is told how many those are, as it is for keys (ADR 0080). The host keeps 16. What finds no room there is dropped whole, and counted.
- **Cancelled** means: as if it had never been meant. No tap, and the stick goes back to the middle. What the finger did before stays done. The host cancels when the system takes a finger, and cancels all when the view changes its size, the focus goes, or the game is suspended.
- **Not in it:** pressure, size, tilt, and several players on one screen. A pen that touches is a finger. All fingers belong to seat 0, as the keyboard does.

### 2. Who owns a finger

`platform.Fingers` is in the **game's state**, so every checkpoint has it, and it is the only place that knows. For each finger it has the owner (the pad, a view with a widget and the part of it, or the world), where it went down, how far it went, for how long, and what its owner has not been given yet. It has room for 16: eight that are down, and eight that ended in the tick before. It saves as `Writing` does.

```blood
s.fingers.step(input.touch, dt)                  // first
s.pad.step(mut s.fingers, input, PAD)            // sticks and buttons, before SeatManager.step
input.seats[0] = s.pad.press_into(input.seats[0])
let d = s.fingers.drag(.World, 0u64)             // fingers, center, pan, zoom, tapped, ended, cancelled
v.take_fingers(s.fingers, 1u32)                  // before v.begin: a copy, and the number of this view
// v.begin(...), the widgets, v.finish_draws(...)
s.fingers = v.ctx.fingers                        // and back, as with `writing` in ADR 0067
```

In `draw` it is `v.show_fingers(s.fingers, 1u32)`, and nothing is copied back: the view shows what is pressed, and takes and sends nothing.

1. **The buttons of the pad** take a new finger at once, so a jump is not late.
2. **Views** ask for one in `finish`, if it came down on something of theirs: a control, a `pointer_area`, a `scroll`, or a box whose ground can be seen. `Box.fingers` says `.Through` or `.Block` where that is wrong. The view with the highest number gets it, in whatever order they are built. Two views with one number in a tick are a fault, `ui.same_layer`. A view acts from the tick after.
3. **What nobody took** goes in the next `step` to a stick or look zone of the pad, or else to the world. They hear of it one tick late, with the whole way so far.
4. **It stays there** until it ends, wherever it goes. Its end is told once, also when that was before its owner knew of it.
5. **A view can say that it is modal;** `View.dialog` for seat 0 and `input_ui`'s modal do. From the next tick every finger of a lower view, of the pad and of the world is cancelled, and they get no new ones. So is a finger that was down in the dialog's own view.
6. **A finger is cancelled when its view is not built in a tick,** or the widget is gone. A view takes fingers only while the seat 0 that it was given is active. `s.pad.on = false` cancels those of the pad.
7. **A stranger is ignored until it is up:** a finger that is down without `BEGAN` and that the state does not know, or whose `from` is not where the state last saw it. One that the state knows and the frame does not have is cancelled. That covers a reload, a load, the end of a loop, and going back in time and on again. `Fingers` and `TouchPad` do not belong in a save.

**Slice 2 proves this table,** row by row, with stand-ins for views, each once straight through and once from a checkpoint after every tick:

| Sequence | Tick 1 | Tick 2 | Tick 3 |
| --- | --- | --- | --- |
| Tap within tick 1 on a button of the pad | Pad, pressed | Released, free | — |
| The same on a view | The view asks | View: pressed and sent | Free |
| The same on nothing | Nobody's | World: one tap | Free |
| Down between two views, 1 and 2, built in either order | Both ask | View 2 | View 2 |
| Down on a stick zone, moving | Nobody's | Stick, the whole way | Stick |
| A view turns modal; fingers on pad, lower view, world | They keep them | All cancelled | Ignored until up |
| Its view is not built in tick 2 | The view asks | Cancelled, not the world's | Ignored until up |
| Begins and is cancelled within tick 1 | Nobody's, nothing sent | Free | — |
| A load puts in a state that has id 5 elsewhere | Id 5 is the pad's | Cancelled | Ignored until up |
| Eight taps, and eight more before a tick | The first eight | The next eight, and the ends of the first | The ends of the next |
| No tick for two polls, then three | One `BEGAN`, one way | Nothing twice | Nothing twice |

**The view has to be built in `tick`,** as ADR 0067 has it for text. What a finger meets may not depend on what the view remembers, which a seek does not bring back.

### 3. Sticks and buttons

`input.TouchPad` is state, and its layout is a typed struct.

- **A stick** has a zone and is fixed or floating (default). **A look zone** gives `mouse_dx` and `mouse_dy`, one for each point, or `look_x` and `look_y` if asked to be a stick. **A button** has a `BTN_*` and optionally a `UI_*`, a corner that it is anchored to, and a size.
- **It presses into seat 0,** as the keyboard does. A game that reads `SeatInput` needs the lines above, a layout and a call that draws it; its rules do not change. The comment at `mouse_dx`, which says pixels, gets the points.
- **The one used last counts.** `SeatManager` has that rule for keyboard and pad, and gets `.Touch` beside them in `DeviceFamily` and `InputSource`. Seat 0 begins with it on a touch screen. While the family is the keyboard, any finger counts as use; while it is a gamepad, only one on a control of the pad. Android's Back is no use of a keyboard. When two are used at once, nothing changes, as today.
- **The pad hides** while the family is another. A finger in one of its zones or buttons brings it back, and is the pad's until it is up, but presses nothing, as the player saw nothing.
- **Touch is neither keyboard nor gamepad.** What takes all that is not a keyboard for a gamepad has to learn it: `active_source`, `lose`, `spare` and `free_seat` in [seats.blood](../../packages/input/src/seats.blood), `apply_seat` in [apply.blood](../../packages/options/src/apply.blood), and [icons.blood](../../packages/text/src/icons.blood), where a prompt shows the button's own sign. `.Touch` is no family for a physical pad.
- **Drawing** is `input_ui.draw_touch_pad`, or the game's own.

### 4. Gestures

They are arithmetic on `Fingers`, and so the same on every platform. What happens between two ticks is not seen: a finger that went out and back within one is a tap.

- **Tap:** up before 0.5 s, never further than 10 points from where it went down, and its owner had no other finger meanwhile. **Drag:** further than that, or a second finger; the first `pan` then has the whole way. Both numbers are in `TouchOptions`. There is no double tap: each single one would have to wait for it.
- **Drag and pinch are one thing.** `pan` and `zoom` compare the *same* fingers at `from` and now: how far their middle went, and the ratio of their mean distance from it. So nothing jumps when one comes or goes. With fewer than two fingers, or within 10 points of each other, `zoom` is 1.

**In `ui`:**

- Each finger has its own press, so two buttons work at once. Under a finger a button shows at once that it is pressed (`Style.pressed_bg`), and sends when the finger leaves **on** it. The mouse keeps sending on the way down. A tap beside a text box ends writing, as a click does.
- A drag in a `scroll` moves the list and takes the finger from the button under it. The innermost list that can go that way gets it. The way goes from `Fingers` into `ScrollState` where the scroll is declared, and not through the view.
- In a list that can move, a slider or a `pointer_area` gets a finger only after 10 points along its own direction, or with a tap, and nothing is sent before. `ui_kit.prose` scrolls with a finger and does not select.
- `PointerSample` gets `fingers`, `pan` and `zoom`, so a map in a `pointer_area` is pinched as one in the world is.
- **Nothing hovers** under a finger, and the ring of the focus shows only after a pad or key was used.
- **Size:** what lies right under the finger wins, the topmost first. Else it is the control with the nearest edge, if the finger is in the 48 points around its middle, as far as no clip cuts them. `ui_probe` warns of what is drawn below 28 points, and of areas that overlap.
- **A view in units of its own** gives its scale with `take_fingers`, by default 1. Places, points and insets go through it.

### 5. The screen

- **Insets** are `TouchInput.safe` in `tick` when `points` is above 0, and `HostFacts.safe_insets` elsewhere, both from the host. A layout asks `points` whether there is a touch screen, and never `HostFacts`, which no take has. The browser has them from [`env(safe-area-inset-*)`](https://www.w3.org/TR/css-env-1/) with [`viewport-fit=cover`](https://webkit.org/blog/7929/designing-websites-for-iphone-x/), and Android through JNI, on the thread of its UI.
- **The browser** tells fingers, pens and mice apart by the type of the pointer, and has a primary one for each. We capture every finger, and cancel it if the capture is lost before it ends.
- **Rotation** is a new size and new insets, no event. `[targets.NAME.android] orientation` is `any` (default), `landscape` or `portrait`. Android 16 [ignores the wish on large screens](https://developer.android.com/about/versions/16/behavior-changes-16), but not for a game, which our manifest says the app is.
- **Gestures of the system.** On Android the bars stay hidden, which [turns the gestures at the edges off](https://developer.android.com/develop/ui/views/touch-and-input/gestures/gesturenav) until the player calls them back. Zones of the pad keep out of the insets.
- **Back** becomes one `UI_CANCEL`. An app that targets Android 16 [no longer gets it as a key](https://developer.android.com/about/versions/16/behavior-changes-16) unless its manifest sets `enableOnBackInvokedCallback` to false. We set that, as the other way is Java.

### 6. The recorder pays only for what there is

- **In memory,** the DVR and the tape keep a frame **without** `xr` and `touch`, 440 bytes, and so does `Seated`. Poses and touches are in lists beside it, made in the first tick that has some, as pads are; `Seated` has its own only where the seating changed them. A slot that is used again, a cut and a new start clear them too. All who read a frame get a whole one from `Dvr.input`, `Dvr.seated` and their like in the tape.
- **On disk,** touches are a piece in `ticks.bin` with the key `ENGINE_KEYS + 3`, as poses are: a version, the facts, and 24 bytes for each finger, little-endian. It has room of its own beside the game's 65,536 bytes. A tick without a touch screen has none. **A take with such a piece is of version 3,** so an older engine refuses it instead of playing it without fingers; versions 1 and 2 stay as they are.
- **Broken pieces** are `tape.bad_touches`, in the runner and in `take_diff`: a wrong length, count, flag or scale, an id twice, or what is not finite. A piece that does not fit when a take is saved is an error, and no longer passed over. A game cannot write under the key.
- **A take keeps the size that it was played in.** A video of one with touches scales the picture, not the view. `sausage ask` steps with the fingers at rest, as it does with hands.
- `Fingers`, `TouchPad`, and a view with fingers allocate nothing in a tick, held by `@budget(max_heap_allocs: 0)`. The lists of the recorder are in `runner_core`, for development only.

### 7. Without a phone

- `platform.TouchScript` moves fingers between keys, tick by tick, as `xr.PoseScript` does for hands. All proofs up to slice 4b use it.
- `state.json` gets a `touch` part: fingers, owners, and what the pad presses. A debug overlay draws fingers, zones and hit areas. `sausage touch down|move|up|cancel` is for a running game, as `sausage pad` is for pads.
- Chrome takes [made-up touches from a test](https://chromedevtools.github.io/devtools-protocol/tot/Input/).

### 8. For everyone

Players can set the size and opacity of the pad, swap its sides, and have a fixed stick; `TouchOptions` has these for `options_ui`. [A pinch](https://www.w3.org/WAI/WCAG22/Understanding/pointer-gestures.html) or [a drag](https://www.w3.org/WAI/WCAG22/Understanding/dragging-movements.html) must not be the only way: the guide says so, and the map of the example has buttons to zoom and to move it. Screen readers cannot read our games, as before.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | The recorder without XR: `dvr.blood`, `tape.blood`, `Seated`, and all who read them | — | Without a headset each kept frame is 440 bytes and no list of poses is made, counted in a test with and without seating. Poses that first come late, the ring going round, a cut, a seating that empties them, and a crash in the first tick with some. The tests of poses, seeking, loops and crash takes keep what they assert. Takes are byte for byte as before | planned |
| 2 | **All layouts at once:** `TouchInput`, `DeviceFamily.Touch`, `take_touches`, `poll_after` with fingers, both ABI numbers, every provider, the C copies. Then `Fingers` with its claims, `TouchScript`, takes of version 3 | 1 | The table of section 2. A take with a tap inside one tick, a pinch, a cancel and a turn of the screen replays from disk in a new process to the same state, also from the middle of a drag, and with other `HostFacts`. Reload, refused build and loop with a finger down. Broken pieces and old libraries are refused. Without `take_touches`, and without a touch screen, the recorder keeps no byte more | planned |
| 3 | `TouchPad`, `draw_touch_pad`, `TouchOptions`, `SeatManager`; `options` and `text` where section 3 names them | 2 | Stick, camera and a button with three fingers at once. A held button and a real pad do not flip the family. Back does not. An idle pad that is lost while the screen is used pauses nothing. `games/ragball`'s rules are played by a script of touches, unchanged | planned |
| 4a | `ui`: a press for each finger, send on release, hit areas, modal, scale; `ui_probe`. The modal of `input_ui` with "Continue on the screen". The template's menu and its prompt for a lost pad, which has no button today | 3 | The table again with real views, through `tick` **and** `draw`. Two buttons at once. A dialog opens under a finger, which is cancelled. A lost pad is answered by touch. Each tick from a new view and from one that ran gives the same. No test with the mouse changes | planned |
| 4b | `ui`: scrolling; sliders and `pointer_area` in a list, pan and zoom; `ui_kit.prose` | 4a | A list of buttons and sliders scrolls without touching one. A seek into a drag, with a new view and with one that ran, ends at the same place. The point under two fingers stays under them | planned |
| 5 | `state.json`, overlay, `sausage touch` | 3, 4a | `sausage touch` plays a round in a running game, and `state.json` names the owner in each step | planned |
| 6 | Browser: touches, insets, points; the web template asks for touches and hands over raw pads, which it leaves empty today; `examples/sandbox_touch` with sticks, a map and a list; guide; `compat/checks.toml` | 3, 4b | Chrome, sent touches by a test: all of the sandbox, a cancelled one, a pen that hovers, a mouse beside a finger, a made-up gamepad beside fingers, and a game without `take_touches` that plays as before. Then by hand on an Android phone and, if it has WebGPU, an iPhone or iPad | planned |
| 7 | Android: touches, insets, orientation, Back; one reader of the queue for these and for gamepads; `compat/checks.toml` | 4b, 6, ADR 0120 slices 1 to 3 | On a desktop: made-up motion events, with changing indexes and one finger cancelled among others, become the right touches. On a phone and a tablet: the sandbox, turned while fingers are down, a call coming in, one `UI_CANCEL` for a Back, and no event left in the queue | planned |
| 8 | Glide of a list after release, with its speed in `ScrollState` | 4b | Set with the slice | deferred |
| 9 | Long press: tooltips, and selecting in `prose` | 4b | Set with the slice | deferred |
| 10 | A stick that follows the thumb | 3 | Set with the slice | deferred |
| 11 | Touch screens of desktops, through `sdl3` | 4b | Set with the slice | deferred |
| 12 | Text on phones, by the answer to question 3 | 6, 7 | Set with the slice | deferred |
| 13 | `sausage host phone` and `tablet`, with the mouse as a finger | 5 | Set with the slice | deferred |

**Slices 1 to 5 need no device, and 6 only for its last step.** When this is accepted, slice 5 of [ADR 0120](0120-android-target.md) leaves touch, rotation and insets to slice 7 here.

## Alternatives considered

- **Keep the mouse that is made of a finger, and add touches beside it,** as SDL and Godot do by default. Old games work, and every new one handles a press twice or loses its buttons.
- **The pad as a made-up gamepad** in `RawPadState`, as Unity has it. It would appear and vanish, and ADR 0026 would pause the game for it.
- **Sticks as widgets of `ui`.** One hit test for all, but every button of the pad would be a tick late, and a game without `ui` would have no sticks.
- **The view's layout in the state,** so that no finger has to wait for a tick. It is large, is there twice, and only a tap in the world would gain by it.
- **The height of the system's keyboard in the contract now.** Text is deferred. Adding it later raises the same numbers as any change of a layout, and the piece in a take has a version.

## Limits & risks

- **Pre-mortem: games forget to copy `Fingers` back, or build their view only in `draw`,** and buttons ignore fingers. *Mitigation:* the template does it right, and the overlay and `state.json` show fingers that nobody owns.
- **Pre-mortem: it feels late.** One tick for the world, and one for a tap shorter than a tick, on top of what screen and system take, which we have not measured. *Mitigation:* buttons of the pad do not wait. Slice 6 films a phone to measure the whole way.
- **Pre-mortem: all is well on the desktop, and a hand covers the buttons on a phone.** *Mitigation:* the first version is done only when real devices have run it.
- **Pre-mortem: the change in `ui` breaks the mouse.** `CaptureOwner` is used in many places. *Mitigation:* the mouse stays its own press, and its tests may not change.
- **Back by the manifest** lasts only as long as Android has that setting, which it calls temporary.
- **A laptop with a touch screen** begins with the pad on the glass, until the first key or click.
- **The first version has no text on phones.**
- **Replays** are promised on one platform (ADR 0084). A take from a phone that is played on a desktop has the same fingers and the same layout, but floats may differ. How a take gets off a phone is not designed.
- **iOS** is not blocked: points, insets, cancel and ids fit it, and nothing in the contract is Android's.
- **Not verified:** nothing ran on a phone or in a browser for this ADR. Not known: whether iPhone and iPad have a WebGPU that our renderer can use, and whether Back reaches `NativeActivity` with that setting on each version of Android. Unreal's guide on virtual joysticks could not be read, only its API page and its forum. The 10 points and 0.5 s are our choice, near to what systems do. The complaints are single forum threads.

## As built
