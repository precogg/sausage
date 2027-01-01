# ADR 0122: Touch Input: Fingers in the Tick, One Owner for Each, and Sticks on the Glass

- **Date:** 2026-12-31
- **Status:** Accepted
- **Accepted:** 2027-01-01, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md), [ADR 0072](0072-a-game-seats-its-own-pads.md), [ADR 0084](0084-headless-replay.md), [ADR 0114](0114-web-stack.md), [ADR 0120](0120-android-target.md), [ADR 0121](0121-openxr-stereo-and-6dof.md)
- **Requires:** [ADR 0120](0120-android-target.md) slices 1 to 3 for slice 7 only

## Open questions (all answered as recommended)

1. **Are fingers a part of `InputFrame`?** Poses are, and takes, loops and tests then have them. The frame that is being played grows by 216 bytes, to 896; the recorder keeps none of it without a touch screen. The other way is a service of its own, whose bytes the game would have to keep for replays. *(Recommended: in `InputFrame`.)* **Answered on 2027-01-01:** in `InputFrame`.
2. **Browser first, or Android first?** ADR 0120 has not run on a device yet, and a page needs only a phone with WebGPU. *(Recommended: browser, slice 6, then Android, slice 7. If no phone at hand has WebGPU, slice 7 closes the test on hardware.)* **Answered on 2027-01-01:** browser first.
3. **How does text get in on a phone, later?** Key events alone are not enough, as a system keyboard need not send any. *A bridge* of our own to Android's text input is a little Java, where the APK has none today. *A keyboard that the game draws* needs none and also serves gamepads and VR, but has no suggestions and no input methods, such as for Chinese. *`GameActivity`* has all of it, and brings Java and AndroidX. *(Recommended: none in the first version. Then the drawn keyboard for names and codes, and the bridge when a game needs chat.)* **Answered on 2027-01-01:** none in the first version, and the rest in that order.

## Context

A game asks for two thumbs on sticks or a stick and the camera, and a map to drag and pinch, on Android and in browsers.

### What the code has

- **One pointer.** `SeatInput` in [types.blood](../../packages/platform/src/types.blood) has one mouse. [input.ts](../../packages/web_host/web/input.ts) drops every pointer that is not primary, and makes a mouse of the first finger, which stays where the finger left.
- **Android throws input away** (`sausage_android_idle` in [activity.c](../../packages/android_host/csrc/activity.c)).
- **`ui` holds one thing at a time** (`CaptureOwner` in [pointer.blood](../../packages/ui/src/pointer.blood)), and a button sends when the mouse goes *down* (`press_item` in [focus.blood](../../packages/ui/src/focus.blood)). With a finger that would press whatever a scroll begins on.
- **The view is not in the game's state,** but `ScrollState` is. How far a wheel turned a list reaches it only a tick later, through the view (`scrolls_before` in [controls.blood](../../packages/ui/src/controls.blood)). A tick that runs again from a checkpoint would not know what a finger held. Games also build the same view twice, in `tick` and in `draw`.
- **Facts are on no tape.** `HostFacts.safe_insets` and `WindowState.content_scale` are read outside of the input. A take from a phone, played on a desktop, would lay out its buttons elsewhere.
- **The recorder keeps whole frames.** [dvr.blood](../../packages/runner_core/src/dvr.blood) has room for 1,860 of 680 bytes, of which 240 are for XR, also without a headset. [tape.blood](../../packages/runner_core/src/tape.blood) has up to 36,000.

### What others do

- [Unity](https://docs.unity3d.com/Packages/com.unity.inputsystem@1.14/manual/OnScreen.html) makes a gamepad up, which takes the device from the finger and back. [A click on the UI reaches the game too](https://docs.unity3d.com/Packages/com.unity.inputsystem@1.14/manual/UISupport.html).
- Godot has a [stick](https://docs.godotengine.org/en/stable/classes/class_virtualjoystick.html), fixed, floating or following. Its buttons need a mouse made of touches, and [stop working without it](https://forum.godotengine.org/t/multitouch-with-ui-buttons/133982).
- Unreal has sticks [in a layer of their own](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Engine/UTouchInterface), which [takes all touches](https://forums.unrealengine.com/t/virtual-joystick-captures-touch-input/350614).
- SDL3 gives fingers and [also a mouse by default](https://wiki.libsdl.org/SDL3/SDL_HINT_TOUCH_MOUSE_EVENTS).
- [Pointer Events](https://www.w3.org/TR/pointerevents3/) keep a pointer with what it went down on, and cancel it when the browser takes over.

**On size:** Android asks for [48 dp, about 9 mm](https://support.google.com/accessibility/android/answer/7101858?hl=en), Apple for [44 pt or 28 pt](https://developer.apple.com/design/human-interface-guidelines/game-controls), and WCAG for [44 CSS pixels](https://www.w3.org/WAI/WCAG22/Understanding/target-size-enhanced.html).

**We adopt** a finger that stays with what it began on, a floating stick and direct camera drag. **We reject** a mouse beside the touches, a layer above all for sticks, a made-up gamepad, and gestures from the system, which could not be replayed.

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
- **`poll_after` is told two things more,** and the loop of every host uses it: how many ended fingers wait for a tick, as for keys (ADR 0080), and whether a tick ran since the last poll.
- **The setting follows the build, as `bind_keys` does:** a build that is refused changes nothing, one that does not ask has it off, and a tick that runs again leaves it alone. A change cancels every finger and drops what was polled before it. If nothing changed, the trial tick of a new build gets the touches of the last tick after `after_tick`.
- **Ids** count up from 1 in one run of the host, whatever the system does with its own.
- **Flags** are `BEGAN` (1), `ENDED` (2) and `CANCELLED` (4), which always comes with `ENDED` and beats it. A tap shorter than a tick has `BEGAN` and `ENDED`; a finger that rests has none. An ended finger is in exactly one tick.
- **Places** are pixels of the view, as the mouse's. `from` is where it was in the tick before, or where it landed. `followed_by` joins fingers by id, with the first `from`, the last place and all flags. `after_tick` takes ended ones out, clears the flags and puts `from` to where the finger is.
- **A point** is 1 dp on Android and 1 CSS pixel in a browser. Every distance below is in points.
- **Eight fingers.** A ninth at the same time does not count until it is up, also when another lifts. One that only finds the places of ended fingers that no tick has seen yet waits in the host, also with its end, for the first poll with room. The host keeps 16. What finds no room there is dropped whole, and counted.
- **Broken input never gets into a tick:** what is not finite, a negative scale, an id twice, an unknown flag or a count above 8. The loops of the hosts and the runner check it, as the runner does for poses. All fingers are then cancelled, and it is told once (`input.bad_touches`).
- **Cancelled** means no tap, and a stick back in the middle. The host cancels when the system takes a finger, and cancels all when the view changes its size, the focus goes, or the game is suspended.
- **Not in it:** pressure, size, tilt, and several players on one screen. A pen that touches is a finger. All fingers belong to seat 0, as the keyboard does.

### 2. Who owns a finger

`platform.Fingers` is in the **game's state**, so every checkpoint has it, and it is the only place that knows. For each finger it has the owner (the pad, a view with a widget and the part of it, or the world), where it went down, how far it went, for how long, and what its owner has not been given yet. It has room for 16: eight that are down, and eight that ended in the tick before. It also keeps `points` and `safe` for `draw`, and whether a finger came last or a key or pad. It saves as `Writing` does, but does not belong in a player's save.

```blood
s.fingers.step(input.touch, dt)                  // first
let glass = s.pad.step(mut s.fingers, input, PAD, s.seats.family(0u32))
let seated = s.seats.step(pads, input, real_dt, glass)   // or glass.press_into(...) without a SeatManager
let d = s.fingers.drag(.World, 0u64)             // fingers, center, pan, zoom, tapped, ended, cancelled
v.take_fingers(s.fingers, 1u32)                  // one view after the other: a copy, and the view's number
// v.begin(...), the widgets, v.finish_draws(...)
s.fingers = v.ctx.fingers                        // and back, as with `writing` in ADR 0067
```

In `draw` it is `v.show_fingers(s.fingers, 1u32)`, and nothing is copied back: the view shows what is pressed, and takes, moves and sends nothing.

**Nothing of a finger crosses from one build to the next in the view,** as a `draw` may come between two ticks, or none. What `finish` finds for the next tick is in `Fingers` too: the place on a slider's track, how far a held list can go, and the `PointerSample` of an area.

1. **The buttons of the pad** take a new finger at once, so a jump is not late.
2. **Views** ask for one in `finish`, if it came down on something of theirs: a control, a `pointer_area`, a `scroll`, or a box whose ground can be seen. `Box.fingers` says `.Through` or `.Block` where that is wrong. The view with the highest number gets it, in whatever order they are built. Two views with one number in a tick are a fault, `ui.same_layer`, told only on a touch screen. A view acts from the tick after.
3. **What nobody took** goes in the next tick to a stick or look zone in `s.pad.step`, and else to the world. They hear of it one tick late, with the whole way so far.
4. **It stays there** until it ends, wherever it goes. Its end is told once, also when that was before its owner knew of it. One that was cancelled before anybody had it is told to nobody.
5. **A view can say that it is modal;** `View.dialog` for seat 0 and `input_ui`'s modal do. From the next tick every finger of a lower view, of the pad and of the world is cancelled, and they get no new ones.
6. **A finger is cancelled when its view is not built in a tick,** or when its widget cannot be reached any more: gone, off, or under a dialog. While the seat 0 that a view was given is not active, it sends nothing, and what it held is cancelled, but it still keeps what comes down on it from the world. `s.pad.on = false` cancels those of the pad.
7. **Known, new or ignored.** A finger with `BEGAN` is always new, whatever its id. One without it that the state does not know is ignored until it is up. One that had not ended, that the state knows and the frame does not have, is cancelled. **When live input follows a jump** (the end of a loop, the timeline, a trap), the runner leaves out every finger that is down until it is up, so what the state holds is cancelled. Equal ids, even at the same place, never make one finger of two.

**Slice 2 proves this table** with stand-ins for views and the pad, polled once before each tick where nothing else is said. Each row runs straight through, from a checkpoint after every tick, and with a reload after every tick, whose own tick comes between:

| Sequence | Tick 1 | Tick 2 | Tick 3 |
| --- | --- | --- | --- |
| Tap within tick 1 on a button of the pad | Pad, pressed | Released, free | — |
| The same on a view | The view asks | View: pressed and sent | Free |
| The same on nothing | Nobody's | World: one tap | Free |
| Down between two views, 1 and 2, built in either order | Both ask | View 2 | View 2 |
| Down on a stick zone, moving | Nobody's | Stick, the whole way | Stick |
| A view turns modal; fingers on pad, lower view, world | They keep them | All cancelled | Ignored until up |
| Its view is not built in tick 2 | The view asks | The view's, unheard | Cancelled, then ignored until up |
| Begins and is cancelled within tick 1 | Nobody's, nothing sent | Free | — |
| The pad holds id 5 at the end of a loop; a live id 5 rests at the same place | The pad's | Cancelled | Ignored until up |
| Eight taps, and eight more before the next poll | The first eight | The next eight, and the ends of the first | The ends of the next |
| Nine down; one of the eight lifts in tick 2 | Eight | Seven, and one end | The ninth still ignored |
| No tick for two polls, then three | One `BEGAN`, one way | Nothing twice | Nothing twice |

**The view has to be built in `tick`,** as ADR 0067 has it for text.

### 3. Sticks and buttons

`input.TouchPad` is state, and its layout is a typed struct. `input_ui.draw_touch_pad` draws it, or the game does.

- **A stick** has a zone and is fixed or floating (default). **A look zone** gives `mouse_dx` and `mouse_dy`, one for each point, or `look_x` and `look_y` if asked to be a stick. **A button** has a `BTN_*` and optionally a `UI_*`, a corner that it is anchored to, and a size.
- **It presses into seat 0,** as the keyboard does. The rules of a game that reads `SeatInput` do not change. The comment at `mouse_dx` says pixels, and is amended.
- **The one used last counts.** `SeatManager` decides that from keyboard, glass and gamepad **before** it puts them together, also when there is no gamepad (`choose_source`). It gets `.Touch` in `DeviceFamily` and `InputSource`. Seat 0 begins with it on a touch screen. While the family is a gamepad, only a finger on a control of the pad counts as use; else any does. Android's Back is `UI_CANCEL` with a new bit `UI_BACK`, which takes keep, and is no use of a keyboard, as Backspace is. When two are used at once, nothing changes, as today.
- **The pad hides** while the family that it is given is another. A finger in one of its zones or buttons brings it back and stays the pad's, but presses nothing.
- **Touch is neither keyboard nor gamepad.** What takes all that is not a keyboard for a gamepad has to learn it: `active_source`, `lose`, `spare` and `free_seat` in [seats.blood](../../packages/input/src/seats.blood), `apply_seat` in [apply.blood](../../packages/options/src/apply.blood), and [icons.blood](../../packages/text/src/icons.blood), where a prompt shows the button's own sign. `.Touch` is no family for a physical pad.

### 4. Gestures

They are arithmetic on `Fingers`, and so the same on every platform. A finger that went out and back within one tick is a tap.

- **Tap:** up before 0.5 s, never further than 10 points from where it went down, and its owner had no other finger meanwhile. **Drag:** further than that, or a second finger; the first `pan` then has the whole way. Both numbers are in `TouchOptions`.
- **Drag and pinch are one thing.** `pan` and `zoom` compare the *same* fingers at `from` and now: how far their middle went, and the ratio of their mean distance from it. With fewer than two fingers, or within 10 points of each other, `zoom` is 1.

**In `ui`:**

- Each finger has its own press, so two buttons work at once. Under a finger a button shows at once that it is pressed (`Style.pressed_bg`), and sends when the finger leaves **on** it. The mouse still sends on the way down. A tap beside a text box ends writing, as a click does.
- A drag in a `scroll` moves the list and takes the finger from the button under it. The innermost list that can go that way gets it. The way goes from `Fingers` into `ScrollState` where the scroll is declared, and is clamped there. `scrolls_before` does not count for a held list.
- In a list that can move, a tap works as elsewhere. A slider gets a drag after 10 points along its track, also in a list that goes that way, and a `pointer_area` after 10 points in a direction in which the list cannot go. Nothing is sent before. `ui_kit.prose` scrolls with a finger and does not select.
- **Nothing hovers** under a finger, and the ring of the focus shows only when a pad or key came last.
- **Size:** what lies right under the finger wins, the topmost first. Else it is the control with the nearest edge, if the finger is in the 48 points around its middle, as far as no clip cuts them. A part, such as `Less`, counts as a control here. `ui_probe` warns of what is drawn below 28 points, and of areas that overlap.
- **A view in units of its own** gives its scale with `take_fingers`, by default 1. Places, points and insets go through it.

### 5. The screen

- **Insets** are `TouchInput.safe` in `tick` when `points` is above 0, and `HostFacts.safe_insets` elsewhere, both from the host. A layout asks `points` whether there is a touch screen, and never `HostFacts`, which no take has; `draw` has both from `Fingers`. The browser has them from [`env(safe-area-inset-*)`](https://www.w3.org/TR/css-env-1/) with [`viewport-fit=cover`](https://webkit.org/blog/7929/designing-websites-for-iphone-x/), and Android through JNI, on the thread of its UI.
- **The browser** tells fingers, pens and mice apart by the type of the pointer. We capture every finger, and cancel it if the capture is lost early.
- **Rotation** is a new size and new insets, no event. `[targets.NAME.android] orientation` is `any` (default), `landscape` or `portrait`. Android 16 [ignores the wish on large screens](https://developer.android.com/about/versions/16/behavior-changes-16), but not for a game, which our manifest says the app is.
- **Gestures of the system:** on Android the bars stay hidden, which [turns the gestures at the edges off](https://developer.android.com/develop/ui/views/touch-and-input/gestures/gesturenav) until the player calls them back. Zones of the pad keep out of the insets.
- **Back** becomes one `UI_CANCEL`. An app that targets Android 16 [no longer gets it as a key](https://developer.android.com/about/versions/16/behavior-changes-16) unless its manifest sets `enableOnBackInvokedCallback` to false. We set that from target 33 on, as older SDKs do not know it. The other way is Java.

### 6. The recorder pays only for what there is

- **In memory,** the DVR and the tape keep a frame **without** `xr` and `touch`, 440 bytes, and so does `Seated`. Poses and touches are in lists beside it, made in the first tick that has some, as pads are; `Seated` has its own only where the seating changed them. A slot that is used again, a cut and a new start clear them too. All who read a frame still get a whole one.
- **On disk,** touches are a piece in `ticks.bin` with the key `ENGINE_KEYS + 3`, as poses are: a version, the facts, and 24 bytes for each finger, little-endian. It has room of its own beside the game's 65,536 bytes. Every tick with `points` above 0 has one, also without a finger, and no other. **A take with such a piece is of version 3,** so an older engine refuses it; versions 1 and 2 stay as they are.
- **Broken pieces** are `tape.bad_touches`, in the runner and in `take_diff`, by the same rules as live input, and for a wrong length. A piece that does not fit when a take is saved is an error, and no longer passed over. A game cannot write under the key.
- **A take keeps the size that it was played in.** While one with touches plays, `draw` gets that size too, and the picture is scaled to the window or video. `sausage ask` steps with the fingers at rest, as it does with hands.
- `Fingers`, `TouchPad`, and a view with fingers allocate nothing in a tick, held by `@budget(max_heap_allocs: 0)`.

### 7. Without a phone

- `platform.TouchScript` moves fingers between keys, tick by tick, as `xr.PoseScript` does for hands. The proofs of slices 2 to 4b use it.
- `state.json` gets a `touch` part: fingers, owners, and what the pad presses. An overlay draws fingers, zones and hit areas. `sausage touch down|move|up|cancel` is for a running game, as `sausage pad` is for pads.

### 8. For everyone

Players can set the size of the pad and have a fixed stick; `TouchOptions` has these for `options_ui`. [A pinch](https://www.w3.org/WAI/WCAG22/Understanding/pointer-gestures.html) or [a drag](https://www.w3.org/WAI/WCAG22/Understanding/dragging-movements.html) must not be the only way: the guide says so, and the map of the example has buttons to zoom and to move it.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | The recorder without XR: `dvr.blood`, `tape.blood`, `Seated`, and all who read them | — | Without a headset each kept frame is 440 bytes and no list of poses is made, counted in a test with and without seating. Poses that first come late, the ring going round, a cut, a seating that empties them, and a crash in the first tick with some. Today's tests keep what they assert. Takes are byte for byte as before | built |
| 2 | **All layouts at once:** `TouchInput`, `DeviceFamily.Touch`, `UI_BACK`, `take_touches`, `poll_after` with fingers, both ABI numbers, every provider, the C copies. Then `Fingers` with its claims, `TouchScript`, takes of version 3 | 1 | The table of section 2. A take with a tap inside one tick, a pinch, a cancel and a turn of the screen replays from disk in a new process to the same state, also from the middle of a drag, and with other `HostFacts`; its first ticks have no finger and still their insets. A reload right after a move and after a release, and a refused build. A press that stands for a finger, polled down and then up with no tick between and with one. Broken live input. Broken pieces and old libraries are refused. Without `take_touches`, and without a touch screen, the recorder keeps no byte more | built |
| 3 | `TouchPad`, `draw_touch_pad`, `TouchOptions`, `SeatManager`; `options` and `text` where section 3 names them | 2 | The rows of the pad again, with the real one. Stick, camera and a button with three fingers at once. A held button and a real pad do not flip the family. Space does, but not Back, nor Space and a finger at once. With a gamepad in use, a finger on a hidden button brings the pad back and presses nothing; one on the world does not. An idle pad that is lost while the screen is used pauses nothing. `games/ragball`'s rules are played by a script of touches, unchanged | built |
| 4a | `ui`: a press for each finger, send on release, hit areas, modal, scale; `ui_probe`. The modal of `input_ui` with "Continue on the screen". The template's menu, whose buttons are too low for a phone, and its prompt for a lost pad, which has none | 3 | The table again with real views and the real pad, with 0, 1 and 3 draws between two ticks; so too a slider. Two buttons at once. A second dialog opens under a finger on the first. A tap on a panel's heading does not reach the world, and one on an empty stage does. One beside a small button or a `Less` hits, unless a clip cuts it; the same at half scale. With seat 0 not active, a tap on a button does nothing anywhere. A lost pad is answered by touch. Each tick from a new view and from one that ran gives the same. No test with the mouse changes | built |
| 4b | `ui`: scrolling; sliders and `pointer_area` in a list; `ui_kit.prose` | 4a | A list of buttons and sliders scrolls without touching one. A seek into a drag, with a new view and with one that ran, ends at the same place. So does a list pulled past its end and back, with 0, 1 and 3 draws between two ticks | built |
| 5 | `state.json`, overlay, `sausage touch` | 3, 4a | `sausage touch` plays a round, and `state.json` names the owner in each step | built |
| 6 | Browser: touches, insets, points; the web template asks for touches, polls with `poll_after`, and hands over raw pads, which it leaves empty today; `examples/sandbox_touch` with sticks, a map and a list; guide; `compat/checks.toml` | 3, 4b | Chrome, sent [made-up touches](https://chromedevtools.github.io/devtools-protocol/tot/Input/): all of the sandbox, a cancelled one, a pen that hovers, a mouse beside a finger, a made-up gamepad beside fingers, and a game without `take_touches` that plays as before. The point of the map under two fingers stays under them. A take, turned on the way, as a video of another size. Then by hand on an Android phone and, if it has WebGPU, an iPhone or iPad | planned |
| 7 | Android: touches, insets, orientation, Back; one reader of the queue for these and for gamepads; `compat/checks.toml` | 4b, 6, ADR 0120 slices 1 to 3 | On a desktop: made-up motion events, with changing indexes and one finger cancelled among others, become the right touches, and an APK with target 32 still links. On a phone and a tablet: the sandbox, turned while fingers are down, a call coming in, one `UI_CANCEL` for a Back, also on Android 16 with target 36, and no event left in the queue | planned |
| 8 | Glide of a list after release, with its speed in `ScrollState` | 4b | Later | deferred |
| 9 | Long press: tooltips, and selecting in `prose` | 4b | Later | deferred |
| 10 | A stick that follows the thumb | 3 | Later | deferred |
| 11 | Touch screens of desktops, through `sdl3` | 4b | Later | deferred |
| 12 | Text on phones, by the answer to question 3 | 6, 7 | Later | deferred |
| 13 | `sausage host phone` and `tablet`, with the mouse as a finger | 5 | Later | deferred |

**Slices 1 to 5 need no device, and 6 only for its last step.** Slice 5 of [ADR 0120](0120-android-target.md) leaves touch, rotation and insets to slice 7 here.

## Alternatives considered

- **Keep the mouse that is made of a finger, and add touches beside it,** as SDL does by default. Every new game handles a press twice or loses its buttons.
- **The pad as a made-up gamepad,** as Unity has it. It would appear and vanish, and ADR 0026 would pause the game for it.
- **Sticks as widgets of `ui`.** Every button would be a tick late, and a game without `ui` would have no sticks.
- **The view's layout in the state,** so that no finger waits for a tick. It is large, and only taps in the world would gain.

## Limits & risks

- **Pre-mortem: games forget to copy `Fingers` back, or build their view only in `draw`,** and buttons ignore fingers. *Mitigation:* the template does it right, and the overlay shows whose a finger is.
- **Pre-mortem: it feels late.** One tick for the world, and one for a tap shorter than a tick, on top of what screen and system take. *Mitigation:* buttons of the pad do not wait, and slice 6 films a phone to measure the whole way.
- **Pre-mortem: on a phone, a hand covers the buttons.** *Mitigation:* the first version is done only when real devices have run it.
- **Back by the manifest** lasts only as long as Android has that setting, which it calls temporary.
- **A laptop with a touch screen** begins with the pad on the glass, until the first key or click.
- **Replays** are promised on one platform (ADR 0084): a phone's take on a desktop has the same fingers and layout, but floats may differ.
- **iOS** is not blocked: nothing in the contract is Android's.
- **Not verified:** nothing ran on a phone or in a browser for this ADR. Not known: whether iPhone and iPad have a WebGPU that our renderer can use, and whether Back reaches `NativeActivity` with that setting on each version of Android. The 10 points and 0.5 s are our choice.

## As built

### Slice 1

2027-01-01. As planned but for this:

- **What is kept is `LeanFrame`,** in [lean.blood](../../packages/runner_core/src/lean.blood): a `platform.InputFrame` without `xr`, 440 bytes. `InputFrame` and `platform.Seated` did not change, as games and libraries have them. What the seating made of a tick is 456 bytes: such a frame and 4 numbers for rumble.
- **The frames of a DVR of 30 s went from 1,264,800 bytes to 818,400,** those of a game that seats its pads from 2,559,360 to 1,666,560, without the pads themselves, and those of a full tape from 24,480,000 to 15,840,000.
- **The list beside the frames is `Beside<T>`.** A place without poses is None. In the DVR the first tick that has some makes all of it, and in the tape it goes as far as the last tick that has some. Slice 2 adds a `Beside<TouchInput>` in the same places. `lean()` names every field of `InputFrame`, so it does not compile until `touch` is kept somewhere.
- **The list of the seating** has only the ticks in which the game's seating gave other poses than it got, also none at all. They are compared to the bit, as on disk.
- **With a headset a tick costs 684 bytes,** 4 more than before, as None needs a mark.
- A new start drops both lists, so the next tick with poses makes them again. A cut of the DVR leaves the places, which nobody can read until a tick is written there. A list of the DVR stays after the headset is gone, until a new start.
- **Poses are whatever is not `XrInput {}` to the bit,** and that has rotations of (0, 0, 0, 1). A host that fills `xr` with zeros would have the lists made without a headset. None does.
- Files of takes are compared with those that the code before wrote, in `take_bytes_tests.blood`.

### Slice 2

2027-01-01. `SAUSAGE_API_VERSION` is 54, as slice 5a of ADR 0121 took 53 meanwhile, and `BACKEND_ABI` is 8. The contract is in [touch.blood](../../packages/platform/src/touch.blood), who owns a finger in [fingers.blood](../../packages/platform/src/fingers.blood), and fingers without a screen in [touch_script.blood](../../packages/platform/src/touch_script.blood). `InputFrame` went from 680 bytes to 896.

**Other than written above:**

- **`poll_after(input, ticked)`** instead of an argument with the fingers. `ticked` says whether a tick ran since the last poll, which the mouse that stands for a finger needs, and `waiting` has the fingers already. Every loop in this repository says it. **Games outside it have to add it** when they raise the engine.
- **`HostTouches` in `platform`** is what slices 6, 7 and 11 give the system's events to. It numbers fingers, holds back what has no room, and makes the mouse. Until then `take_touches` of SDL, the browser and Android is accepted and does nothing, and only a test or a take has fingers.
- **What is refused is a little more:** the id 0, `CANCELLED` without `ENDED`, and fingers or insets without `points`. So a take has a piece exactly where there is a touch screen.
- **The view's number is at most 63.** A bit of a word says which were shown in a tick.
- **The made mouse keeps one tap waiting** while it is on its way up from the one before. A third within that time is lost.
- **Key bindings refuse `UI_BACK`,** as no key should stand for the system's Back.
- **The trial tick of a build shifts the rows of section 2** that are played with a reload after every tick: what ended is over one tick earlier, and nothing is told twice.

**In the recorder:**

- **The piece** is a version, `points`, the insets and 24 bytes a finger, 24 to 216 bytes in all, under `ENGINE_KEYS + 3`. What is not a touch screen's is `tape.bad_touches`, in the runner and in `take_diff`.
- **The version of a take has to agree with its pieces:** 3 without a piece is refused, and so is 2 with one.
- **A take that does not fit is not saved** (`loop.take_too_long`). A crash then keeps all but its take, and says so.
- **Pausing also lets go of the fingers on the glass,** and so do saving a part of the past and reading a state of it, as all of them go back and forth in time. Steps have the fingers of the tick before, at rest.
- **A take with fingers is drawn in the size of each tick,** then fitted into the middle of the window or video. The inspector and the editor draw in the size of the window.

**What proves it:** `fingers_tests` and `touch_tests` in `platform` for the table and the press that stands for a finger, `touch_piece_tests` in `observe`, and `touches_tests` in `runner_core` with a game in C: a take in a new process, also from the middle of a drag and as a Steam Deck, builds that come, are refused or take none, jumps, broken input, steps, and that a game which does not ask has the same bytes as before.

### Slice 3

2027-01-01. The pad is in [touch_pad.blood](../../packages/input/src/touch_pad.blood), its picture in [touch_pad.blood](../../packages/input_ui/src/touch_pad.blood) of `input_ui`, and who wins in [seats.blood](../../packages/input/src/seats.blood). `SAUSAGE_API_VERSION` and `BACKEND_ABI` stay, as no layout that a host or the runner reads has changed. **`Fingers` and `SeatManager` have two fields more each in a saved state,** so the first reload with them goes by JSON, where new fields get their defaults.

**Other than written above:**

- **`TouchOptions` is a section of its own,** which a game names in its options, and not part of `InputOptions`. Else each game without a touch screen would show four rows that do nothing.
- **What is a tap goes into the state,** with `Fingers.set_tap`, which `TouchOptions.apply_taps` calls. So a take has the numbers that it was played with. They are clamped to 1 to 100 points and 0.05 to 5 s.
- **`draw_touch_pad` draws into a `ui.DrawList`** and needs no `ui.View`. In a view each button would be a control that wants the finger which the pad has. `DrawList.add_letters` is new for the labels.
- **`SeatManager.step` gets the glass as a last argument with a default,** so that games without a pad do not change. A game without a `SeatManager` has `TouchPress.press_into(frame)`.
- **Prompts and the pad have one sign,** `IconRegistry.touch_sign`: the icon `pad.touch.south`, which is a label until the game registers a picture.
- **Seat 0 learns of the screen in its first step,** so the pad is hidden in the very first tick. A finger that comes down in just that tick brings it back and presses nothing.
- **When the pad hides or `on` is false, it loses its fingers,** and they are ignored until they are up. Else a button would press again when the pad comes back.
- **Seat 0 without a gamepad goes back to the glass** where there is a screen, when its gamepad is taken away or it is vacated, as it goes to the keyboard elsewhere.
- **`UI_BACK` with its `UI_CANCEL` is no use of the keyboard,** but Backspace, which is `UI_CANCEL` alone, still is.
- **`Fingers.note_other` is still called by nobody.** Slice 4a needs it, for what hovers.
- **`TouchScript` moved a finger at rest by the last bit** in some ticks. It now stays where it is.

**What proves it:** `touch_pad_tests` in `input` plays the pad's rows of the table in section 2 with the real pad, `HostTouches` and a `SeatManager`, as they are, from saved states, and with a reload after every tick; then three fingers at once, and each way to win. `touch_pad_tests` in `input_ui` is the picture, `icons_tests` the sign, and `apply_tests` the options. Steps and drawing allocate nothing, by `@budget`. In `games/ragball`, `touch_tests` run, jump, dash and score by a script of touches, and a goal by a thumb ends as one by a stick does, to the last bit. Nobody has held the pad in their hands yet: sizes and places wait for slices 6 to 8.

### Slice 4a

2027-01-01. What a view does with fingers is in [fingers.blood](../../packages/ui/src/fingers.blood) of `ui`. `SAUSAGE_API_VERSION` and `BACKEND_ABI` stay, as no layout that a host or the runner reads has changed. **`Fingers` has more fields in a saved state,** and `TouchPad` has one, so the first reload with them goes by JSON.

**Other than written above:**

- **What a view finds for its next tick is a `platform.FingerNote` in `Fingers`:** the place on a slider's track, or what a `pointer_area` heard. There is room for 16, and a note is gone after the next tick, used or not.
- **A slider sends one tick after a button would.** A view knows where the track is only once its layout is done, and the message is made where the slider is declared. So a tap on a track counts in the third tick.
- **`take_fingers` and `show_fingers` are best called before `begin`.** `View.touch_insets` gives the insets for `begin`, in units of the view. `View.touch_units` says how large some points are where a widget is declared, in a stage too. `View.modal` comes after `begin`.
- **A second finger on a slider or an area moves nothing.** On a button each finger sends, as eight taps in one tick are eight.
- **Near a control, two more things count.** What lies over the place wins, unless layout has put it beside the control, and where a list does not let a click through, no finger gets through either. Right on a control that is off, the one beside it is not taken: nobody meant that.
- **Seat 0's focus goes along with a finger** but does not show, so a key or a pad goes on from there.
- **A mouse that moves while no finger is there came last,** so hovering is back. `note_other` is called by views, for what seat 0 presses, and by `TouchPad`, once when seat 0 goes to another device. Cancel does not count in a view, as it may be the system's Back.
- **Whoever writes is in the text box, also in a new view.** Until now a view that did not know the focus ended the writing, unless the game had kept `ctx.focus`. This holds for the keyboard too.
- **A tap does not wait for the keys of its tick,** as the click of a mouse does when somebody writes. It is a tick late already.
- **On a touch screen `SeatStepResult.ui[0]` is always active,** or a phone without a keyboard could not answer the prompt for a lost pad. The frame of the game still has nobody in seat 0 then. `SeatPrompt.on_screen` says that the way on is the screen.
- **`ui_probe` has `tap` and `touch_faults`** (`ui.small_target`, `ui.close_targets`). Of a slider it measures the row, as all of that takes hold of the track.

**In the template:**

- **The prompt for a lost pad has a button,** after 0.6 s as in `input_ui`, for a finger, a key and the mouse, and one to go on when the pad is back. While it blocks the game, `seat` puts what everybody presses for the prompt into the frame, without what the round reads.
- **Buttons are 48 points high on a touch screen,** up to 150 units of 1080. The options then have 3 rows to a page and no explanations.
- **It has no `TouchPad` and does not call `take_touches` yet.** No host gives fingers, and the round would lose the mouse that stands for one. Slice 6 does both, with the web template.

**What proves it:** `touch_views_tests` in `input_ui` plays the table with two real views, the prompt, the real pad, a `SeatManager` and `HostTouches`, also a slider. It does so in nine ways: with 0, 1 and 3 draws between two ticks, with views that ran and with new ones, from saved states, and with a reload after every tick; all but the last leave the same state to the byte. `fingers_tests` in `ui` has what is inside one view: two buttons at once, dialogs, headings and empty stages, small buttons and a `Less` with a clip and at half scale, and seat 0 away. `play_tests` of the template tap through its menus and answer a lost pad in four ways. Ticks with fingers allocate nothing, by `@budget`. Nobody has touched a real screen yet.

### Slice 4b

2027-01-01. It is in [fingers.blood](../../packages/ui/src/fingers.blood) of `ui` too, and what a text does with a finger in [prose.blood](../../packages/ui_kit/src/prose.blood). `SAUSAGE_API_VERSION` and `BACKEND_ABI` stay, as no layout that a host or the runner reads has changed. **`FingerNote` and `ProseState` have one field more each in a saved state,** so the first reload with them goes by JSON.

**How it goes:** a view finds in `finish` whose a finger is that went far, and gives it to the list with `Fingers.pass_on`. The list has it from the next tick on, with the whole way from where the finger came down. How far it can go is in the `FingerNote` of the list. So nothing of it is in the view.

**Other than written above, or said more exactly:**

- **The longer side of the way counts first.** A slider gets a drag after 10 points along its track only if the finger went at least as far along it as across. Else a quick flick up that is a little slant would move the slider that it began on. By the shorter side, once that alone is 10 points, it goes to who is left.
- **A list that is at its end cannot go that way.** The drag is then the list's around it, or the `pointer_area`'s, or nobody's. Nobody's stays with the button, which sends if the finger leaves on it, and goes to the list as soon as the finger is 10 points on the other side of where it came down. Once a list has a finger it keeps it, also past its end, and coming back moves it at once.
- **In a list that can move, a slider and an area hear of a tap when it is over,** and of a drag with its whole way. An area hears of a tap as `clicked` and `released` in one sample. One that went far where nobody could have it, and one that is taken away before that, they never hear of.
- **A `pointer_area` around a list counts as in it,** if the list is under the finger. That is how `prose` scrolls.
- **A swipe that is up before its list had it still counts.** Such a finger stays in `Fingers` for one tick more.
- **Two fingers on a list** move it as far as their middle goes, as `pan` does. A second one on the same slider or area still moves nothing.
- **Neither the wheel nor the focus moves a held list,** in any frame. What they did in the very tick in which it is given to the finger is lost.
- **A list does not follow a focus that seat 0 only happens to have while fingers are used,** as in a new view or when a dialog shuts. Nobody sees that focus, and the list would jump to it. It follows once a key or a pad comes, and at once where the game puts the focus itself.
- **A tap on `prose` ends the selection,** as a click does, and a drag leaves it. Under a finger `hovered_link` is none.
- **The edges of a `ui_kit.table`'s columns** are areas in a list that goes sideways. Where the columns do not fit, a finger on an edge moves the table, and not the edge.

**What proves it:** `touch_scroll_tests` in `ui` plays nearly all of it in eight ways: with 0, 1 and 3 draws between two ticks, with a view that ran and with new ones, from saved states, and with a reload after every tick. A seek is played from every tick of a drag, with a new view and with one that has seen the end of it. There are lists in lists, a `virtual_list`, a view at half scale, a stage, and a list on its side. `prose_touch_tests` in `ui_kit` has the text, and `fingers_tests` in `platform` what is passed on. Ticks in which fingers pull lists and texts allocate nothing, by `@budget`. The code was broken on purpose in sixteen places, one at a time, and a test failed each time. No test with the mouse changed. Nobody has touched a real screen yet.

### Slice 5

2027-01-01. `SAUSAGE_API_VERSION` and `BACKEND_ABI` stay. What is told goes over the lines of telemetry that there were, and the state of no game changes.

**Other than written above:**

- **The game tells whose its fingers are,** as the runner cannot know: `Fingers` is anywhere in a state, and zones and hit areas are only in the layout and the view. Last in its tick a game calls `TouchPad.tell`, `View.tell_touches` for each view, and `Fingers.tell` ([touch_told.blood](../../packages/platform/src/touch_told.blood)). They go over a channel of `platform.Telemetry`, `CHAN_TOUCH`, which only `sausage dev` listens to, and only while the game takes touches. In a game that ships they do nothing.
- **A game that does not tell is told so.** Its fingers are in `state.json` without an owner, and `problem` has a warning, `touch.untold`. So it is when a finger is on the screen and the game's `Fingers` do not have it, which is the pre-mortem above: somebody forgot to copy them back.
- **The `touch` part also has `ended`,** the last eight fingers that went up, each with its last owner. A tap is over before anybody can read whose it was. `areas` has what there is to press and where, by the name on it, so that an agent finds a button without a picture. Of each view and the pad 64 are told, and of all 128; `more_areas` says that there are others.
- **A finger on a list is on `list`,** as soon as that has it or the finger came down on its ground. A list is no area of `areas`: what is in it is.
- **It is there only while the game takes touches and there is a screen.** Without one, `state.json` has nothing new.
- **`sausage touch` makes a screen with its first finger,** in the size of the window, with its scale and its insets. That takes the place of the window's own until `sausage touch off`. Its fingers have new numbers, as no host gives one twice. It answers three ticks later, when the owner is known, and `state.json` has it by then.
- **It has five more words.** `play` takes the keys of a `TouchScript`, tick by tick, for what no row of commands can time. `off` takes the screen away. `show` and `hide` are the overlay, which is off until somebody asks for it. Alone, it prints the `touch` part.
- **No tick hears of a finger while the game is held, loops, has stopped or is in its editor,** so these refuse it, with the command that ends them. After a jump in time a finger that was down counts no more until it is up, as those of a real screen, and `move` says so (`touch.ignored`).
- **In the past there are fingers but no owners,** as a tick that runs again to get somewhere tells nothing. A loop plays its ticks, so it has both, and the overlay lies where the picture of another size does.

**Not built:** a key of the deck for the overlay, and the mouse as a finger, which slice 13 has.

**What proves it:** `tools/touch_round.test.ts` plays [examples/touch_round](../../examples/touch_round/README.md) under `sausage dev` with `sausage touch` alone: a button of a view, the stick and a button of the pad at once, a tap on the world, and one that the system takes. After each step it reads the owner from `state.json`. It plays the next round by a script, takes `take_touches` out of the game, and looks for the runner's words in the program that ships. `touch_part_tests` in `runner_core` has the ticks that a command reaches, each refusal, jumps, the window's own fingers after `off`, and the overlay. In `input` and `ui`, a finger that comes down in each area that was told is on just that. Telling and listening allocate nothing, by `@budget`.

### Slice 6

2027-01-01. `SAUSAGE_API_VERSION` and `BACKEND_ABI` stay: only what `web_host` and its own page tell each other changed.

**Other than written above:**

- **A pen that hovers is nobody in a game that takes touches,** and the mouse in one that does not, as before. Where it touches it is a finger, so the button on its side is no right button any more, in either kind of game.
- **The mouse that a finger stands for leaves the view after each tap,** in the browser too. Until now it stayed where the finger was last, and a button there stayed lit.
- **Keys and text that one tick has no room for wait in the page,** as on a desktop (ADR 0080). Until now the browser dropped them. `Input.poll()` stays for a loop that has a tick after each poll.
- **A finger is also cancelled when the page loses the focus or is hidden.** A game that has not been clicked yet still gets its first finger.
- **Insets are measured from the canvas** and not from the page, for one that does not fill it. They are in `HostFacts.safe_insets` too. Without `viewport-fit=cover` they are 0, so the page that `sausage build --web` writes has it now.
- **`TouchPress` can be kept in a state,** so that a game with a `seat` function can hand it to `TouchPad.tell` in its tick.
- **The template has a stick, a button to jump and one for the pause,** in `PAD` of `show.blood`, and its `on_reload` needs `platform.Input`. It is there in a round only. `TouchOptions` is not in its options. On desktops and on Android it is as it was, until a host gives fingers there.
- **The browser's pads go through `game.seat`,** so a pad that comes unplugged asks for an answer there as well.
- **`sausage x phone` makes the take for the video.** `sausage dev` has no screen that turns, and no browser records takes.

**What proves it:** `tools/touch_web.test.ts` plays [examples/sandbox_touch](../../examples/sandbox_touch/README.md), as `sausage build --web` makes it, in a headless Chrome: each item of the plan's row, and a turn with other insets. What is under each of two fingers stays within a pixel of it. `tools/touch_take.test.ts` makes the take that is turned on the way, plays it twice the same, and measures where its video has the picture before and after the turn. The tests of `web_host` have the same decoding without a browser, and hold a poll with fingers to no allocation. The template's own test plays and pauses a round with fingers.

**Open:** a phone. Nobody has held one yet, so neither the insets of a real notch, nor Safari, nor how late it feels is known. The steps are in the sandbox's README, and in `compat/checks.toml` as `touch-web-by-hand`. Firefox was not tried either.

### Slice 7

2027-01-01. All that needs no device. `SAUSAGE_API_VERSION` and `BACKEND_ABI` stay: what grew is between `android_host` and its own C, and neither the runner nor a host library reads it.

**Other than written above:**

- **Back does not leave the game by itself any more.** As every Back is used, the system has none left to act on. It is `UI_CANCEL | UI_BACK` in seat 0, when the key is let go of, and the game goes a page back or ends. An older app that ignores it cannot be left with Back. It counts once for each press, also when several polls come before a tick, and one that the system takes back is none.
- **`sausage new --android`** makes the app of a new game, beside `--web`: `[targets.phone]` and `android_app/`. No template had an app for Android. A round pauses when the game goes to sleep, and the saves are on the disk before it does. It asks for target 36.
- **No way of a finger comes out of Android's history.** A move can have older places with it, and we read only where each finger is now. A tick has one way, from the place in the tick before to the newest, so the older ones would change nothing. Downs, lifts and cancels are events of their own.
- **A finger that came down before a turn, a lost focus or a pause is refused by its time.** The queue of input and the callbacks come on two threads, so a touch from before may be read after. Without this it would stay down for ever.
- **Insets are looked for twice a second too,** on the thread of the UI, and not only when Android says that something changed. A turn from one side to the other changes neither the size nor the configuration, and no callback without Java tells of it.
- **The theme alone did not hide the bar at the lower edge.** The host now hides the bars through JNI, and lets the picture go under the camera, each time that it gets the focus.
- **A game that sleeps still answers its queue,** every half a second. Until now an event that came in its sleep could wait for longer than the 5 seconds after which Android ends an app.
- **Mice and keyboards are handed back to the system,** as before. In a game that takes no touches, the mouse that stands for the first finger is there.
- **The scale is that of `AConfiguration`,** in steps of 1/160, and is also `WindowState.content_scale`. Seat 0 without a gamepad has the family `.KeyboardMouse`, as in the browser; it had none before.

**What proves it:** the tests of `android_host` give made-up events to the same reader that Android's go to: ids whose place in the list changes, one finger cancelled among others, a lost focus, a pause, a turn and a window that goes while fingers are down, both sides of a turned phone, Back, pads and fingers in one batch of 48, and a queue that is empty after each pump, also in its sleep. A round with ten fingers allocates nothing. `bun tools/android_proof.ts` runs the C against stand-ins for Android, under the thread and address sanitizers: motions with history, `FLAG_CANCELED`, mice and hovering pens, and insets by Android 9, 14 and 16. It looks up each word that is said to Java in the SDKs 32 to 36. It builds the APKs of a new game, for target 36 and 32, of `sandbox_touch` and of `sandbox_android`, and reads what their manifests say about Back and turning. The code was broken on purpose in 19 places, and each was noticed.

**Open:** every device. No phone and no tablet has run this, so nobody knows yet whether a real turn cancels as the stand-ins do, what a call does, whether Android 16 gives Back as a key with target 36, or how late it feels. The steps are commands in the sandbox's README, and in `compat/checks.toml` as `touch-android-by-hand`.
