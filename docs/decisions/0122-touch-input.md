# ADR 0122: Touch Input: Fingers in the Tick, One Owner for Each, and Sticks on the Glass

- **Date:** 2026-12-31
- **Status:** Proposed
- **Builds on:** [ADR 0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md), [ADR 0072](0072-a-game-seats-its-own-pads.md), [ADR 0084](0084-headless-replay.md), [ADR 0114](0114-web-stack.md), [ADR 0120](0120-android-target.md), [ADR 0121](0121-openxr-stereo-and-6dof.md)
- **Requires:** [ADR 0120](0120-android-target.md) slices 1 to 3 for slice 6 only

## Open questions

1. **Are fingers a part of `InputFrame`?** It is how poses came in, and every take, loop and test then has them. The frame that is being played grows by 220 bytes, to 900. The recorder keeps nothing of it without a touch screen, and slice 1 also takes the 240 bytes of XR out of it. The other way is a service of its own, whose bytes the game would have to keep for replays. *(Recommended: in `InputFrame`.)*
2. **Browser first, or Android first?** ADR 0120 has not run on a device yet. A browser needs no APK, and any phone can open the page if it has WebGPU. *(Recommended: browser first, slice 5; Android is slice 6.)*
3. **Is Latin text enough on Android at first?** `NativeActivity` can show the system's keyboard, but only key events come back: no suggestions and no input methods, such as for Chinese. More needs `GameActivity`, and so Java, which ADR 0120 avoids. *(Recommended: yes, for names and codes. Decide about Java when a game needs more.)*

## Context

A game asks for two thumbs on sticks or a stick and the camera, and for a map that is dragged and pinched, on Android phones and tablets and in browsers.

### What the code has

- **One pointer.** `SeatInput` in [types.blood](../../packages/platform/src/types.blood) has one mouse. [input.ts](../../packages/web_host/web/input.ts) drops every pointer that is not primary, and makes a mouse of the first finger, which stays where the finger left. The page already has `touch-action: none` ([web.blood](../../packages/cli/src/web.blood)).
- **Android throws input away.** `sausage_android_idle` in [activity.c](../../packages/android_host/csrc/activity.c) empties the queue.
- **`ui` holds one thing at a time** (`CaptureOwner` in [pointer.blood](../../packages/ui/src/pointer.blood)), and a button sends when the mouse goes *down* (`press_item` in [focus.blood](../../packages/ui/src/focus.blood)). With a finger that would press whatever a scroll begins on.
- **The view is not in the game's state,** but `ScrollState` is. So what a finger holds cannot be remembered in the view alone: a tick that runs again from a checkpoint would not know it.
- **Facts are on no tape.** `HostFacts.safe_insets` and `WindowState.content_scale` are read outside of the input. A take from a phone, played on a desktop, would lay out its buttons elsewhere, and the same finger would miss them.
- **The recorder keeps whole frames.** [dvr.blood](../../packages/runner_core/src/dvr.blood) has room for 1,860 of 680 bytes, 1.26 MB, of which 446 KB are for XR, also without a headset. [tape.blood](../../packages/runner_core/src/tape.blood) has up to 36,000. `Seated` holds one more frame for games that seat their pads. Pads and bytes from outside are kept only from the first tick that has some.

### What others do

| | What they do | What goes wrong |
| --- | --- | --- |
| [Unity](https://docs.unity3d.com/Packages/com.unity.inputsystem@1.14/manual/Touch.html) | Touches with id and phase; warns that polling the device misses changes. [On-screen controls](https://docs.unity3d.com/Packages/com.unity.inputsystem@1.14/manual/OnScreen.html) feed a made-up gamepad | [Nothing stops a click on the UI from reaching the game too](https://docs.unity3d.com/Packages/com.unity.inputsystem@1.14/manual/UISupport.html). The made-up pad and the finger take the device from each other in turn, and the stick jitters |
| Godot | [`VirtualJoystick`](https://docs.godotengine.org/en/stable/classes/class_virtualjoystick.html), fixed, where the thumb lands, or following it. [`TouchScreenButton`](https://docs.godotengine.org/en/stable/classes/class_touchscreenbutton.html) is not a UI control | Ordinary buttons need a mouse made of touches, so [with that off, buttons](https://forum.godotengine.org/t/multitouch-with-ui-buttons/133982) and [lists](https://forum.godotengine.org/t/scrollcontainer-fails-to-scroll-on-android-when/145698) stop working |
| Unreal | [`UTouchInterface`](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Engine/UTouchInterface): buttons and sticks as an asset, in a layer of their own | [Only what was touched first works](https://forums.unrealengine.com/t/virtual-joystick-conflicts-umg-buttons/314905), and [the layer on top takes all touches](https://forums.unrealengine.com/t/virtual-joystick-captures-touch-input/350614). Both threads are old |
| [SDL3](https://wiki.libsdl.org/SDL3/CategoryTouch) | Finger events, with cancel, from 0 to 1 across the window; [also a mouse by default](https://wiki.libsdl.org/SDL3/SDL_HINT_TOUCH_MOUSE_EVENTS) | Each program has to throw away one of the two |
| [Bevy](https://github.com/bevyengine/bevy/blob/main/crates/bevy_input/src/touch.rs) | Ids, four phases, and a warning that ids come again | [Pinch](https://github.com/bevyengine/bevy/blob/main/crates/bevy_input/src/gestures.rs) comes from the system, and only on macOS and iOS |
| [Pointer Events](https://www.w3.org/TR/pointerevents3/) | Mouse, pen and touch as one; a pointer that went down on an element stays with it; `pointercancel` when the browser takes over | `touch-action` has to be said beforehand |

**On size:** Android asks for [48 dp, about 9 mm](https://support.google.com/accessibility/android/answer/7101858?hl=en), Apple for [44 pt for controls in frequent use and 28 pt for others](https://developer.apple.com/design/human-interface-guidelines/game-controls), and WCAG for [24](https://www.w3.org/WAI/WCAG22/Understanding/target-size-minimum.html) or [44 CSS pixels](https://www.w3.org/WAI/WCAG22/Understanding/target-size-enhanced.html). Apple also advises a stick that appears under the thumb, and dragging the camera directly instead of a second stick.

**We adopt** ids and phases, a finger that stays with what it began on, a floating stick and direct camera drag. **We reject** a mouse beside the touches, a separate layer for sticks, a made-up gamepad, and gestures from the system, which are not the same everywhere and could not be replayed.

## Decision

| What | Ring | Module tier | Reload |
| --- | --- | --- | --- |
| `Touch`, `TouchInput`, `Fingers`, `TouchScript` in `platform` | 1 | Core | A changed layout of the first two needs a new host |
| `TouchPad` in `input`, its look in `input_ui`, fingers in `ui` | 1 | Optional, as they are | With the game's code |
| Touches in `web_host`, `android_host`, `sdl3` | 2 | As they are | Restarts the host |

No new package, and no native dependency.

### 1. The contract

```blood
pub struct Touch { pub id: u32, pub flags: u32, pub from_x: f32, pub from_y: f32, pub x: f32, pub y: f32 }
pub struct TouchInput {
    pub count: u32, pub points: f32              // pixels in one point; 0 without a touch screen
    pub safe: SafeInsets, pub keyboard: f32      // pixels at the bottom that the system's keyboard covers
    pub all: [Touch; 8]
}
// InputFrame.touch, and Input.take_touches(on: bool)
```

- **A game asks for it** with `Input.take_touches(true)` in `on_reload`. Until then the first finger is the left mouse button, as in the browser today, and `touch` is `TouchInput {}`. After it, touches come and no mouse is made of them. A tick that runs again leaves the live setting alone, as with `bind_keys`. A game never gets both. The mouse that stands for a finger leaves the view one poll after the finger does, so nothing stays hovered. A real mouse is always a mouse.
- **Ids** count up from 1 in the host and never come again, whatever the system does with its own.
- **Flags** are `BEGAN`, `ENDED` and `CANCELLED`. More than one can be set: a tap shorter than a tick has `BEGAN` and `ENDED`. A finger that rests has none. An ended finger is in exactly one tick.
- **Places** are pixels of the view, as the mouse's. `from` is where it was in the tick before, or where it landed. `followed_by` keeps the first `from` and adds up the flags; `after_tick` takes ended fingers out and puts `from` to where the finger is.
- **A point** is 1 dp on Android and 1 CSS pixel in a browser. Every distance below is in points.
- **Eight fingers.** A ninth does not count for as long as it is down, and the host's statistics say so. When eight ended or began within one tick, a new one waits for the next.
- **Cancelled** means: as if it had never been meant. No tap, no fling, and the stick goes back to the middle. What the finger did before stays done. The host cancels all fingers when the system takes them for a gesture of its own, and when the view changes its size, the focus goes, the game is suspended or `take_touches` changes.
- **Not in it:** pressure, size and tilt. A pen is a finger. All fingers belong to seat 0, as the keyboard does.
- What is not finite, an id twice or a count above 8 never leaves the host. In a take it is refused as `tape.bad_touches`.

### 2. Who owns a finger

`platform.Fingers` is in the **game's state**, so a checkpoint and a replay have it. It holds each finger's owner, where it went down, how far it was from there, and for how long.

```blood
s.fingers.step(input.touch, dt)                      // first, in `seat` or `tick`
s.pad.step(mut s.fingers, input.touch, PAD)          // sticks and buttons
input.seats[0] = s.pad.press_into(input.seats[0])
let d = s.fingers.drag(.World, 0u64)                 // fingers, center, pan, zoom, tapped, ended, cancelled
v.fingers(mut s.fingers, layer: 0u32)                // after v.begin; finish takes those that began on something
```

1. **The buttons of the pad** take a new finger at once, so a jump is not late. They come before every view, so a game switches the pad off while a menu is open (`s.pad.on = false`), which also lets go of what it held.
2. **Views** take one in `finish`, if it lies on something of theirs. Of several views the one with the highest `layer` gets it. A dialog takes all. A view acts on a finger from the tick after, so the order of the views does not matter.
3. **What nobody took** goes in the next `step` to a stick or look zone of the pad, or else to the world. They hear of it one tick late, with the whole way so far: a stick starts in its middle anyway, and a tap counts when the finger leaves.
4. **It stays there** until it ends, wherever it goes. A finger that slides off a button onto the map does not move the map.

So a large stick zone can lie under small buttons of the HUD, and nobody sorts layers. A finger that had not ended, and that the state knows and the frame does not have, is cancelled. One that is down without the state knowing it is ignored until it is up. That covers a reload, going back in time, a load, and a menu that opened meanwhile.

**The view has to be built in `tick`,** as ADR 0067 has it for text. `draw` cannot change the state, so a view built there cannot take fingers.

### 3. Sticks and buttons

`input.TouchPad` is state, and its layout is a typed struct. A text file for it can follow when a game wants one.

- **A stick** has a zone and is fixed, floating (default) or following. **A look zone** gives `mouse_dx` and `mouse_dy` in points, as a mouse that is locked, or `look_x` and `look_y` if asked to be a stick. **A button** has a `BTN_*` and optionally a `UI_*`, a corner that it is anchored to, and a size.
- **It presses into seat 0,** as the keyboard does, before `SeatManager.step`. A game that reads `SeatInput` needs the lines above, a layout and a call that draws it; its rules do not change. It is no made-up gamepad: that would appear and vanish, and ADR 0026 would pause the game for it.
- **With a real pad** the one used last counts. `SeatManager` has that rule for the keyboard already, and learns `.Touch` beside it. Only a finger on the pad counts as use: one on a menu or the world does not, so nothing flips back and forth. The pad hides when a real pad or key is used, and comes back with the next touch, which presses no button, as the player saw none.
- **Prompts:** `DeviceFamily` gets `Touch` at its end. A prompt then shows the button's own sign. When a pad is lost, "Continue on keyboard" becomes "Continue on the screen".
- **Drawing** is `input_ui.draw_touch_pad`, or the game's own, from where each control is and whether it is pressed.

### 4. Gestures

They are arithmetic on `Fingers`, in the game's code, and so the same on every platform and in every replay.

- **Tap:** up within 10 points of where it went down, and before 0.5 s. **Long press:** there for 0.5 s. **Drag:** further than 10 points. All are constants that a game can change. There is no double tap, as each single one would have to wait for it.
- **Drag and pinch are one thing.** `pan` is the way of the middle of all fingers of an owner, and `zoom` the ratio of their mean distance from it. In a tick in which a finger comes or goes, `pan` is 0 and `zoom` 1, so the map does not jump.

**In `ui`:**

- Each finger has its own press, so two buttons, or a button and a slider, work at once. Text selection has one finger.
- Under a finger a button shows at once that it is pressed, and sends when the finger leaves **on** it. The mouse keeps sending on the way down.
- A drag in a `scroll` moves the list and takes the finger from the button under it. The innermost list that can go that way gets it. On release the list glides on and slows down; its speed is in `ScrollState`. With reduced motion it stops at once.
- `PointerSample` gets `fingers`, `pan` and `zoom`, so a map in a `pointer_area` is pinched as one in the world is.
- **Nothing hovers.** A tooltip opens by long press, and that finger then sends nothing. The ring of the focus shows only after a pad or key was used.
- **Size:** what is smaller than 48 points is *hit* as if it were 48, around its middle. Where two such areas overlap, the nearer middle wins. `ui_probe` lists what is drawn below 28 points or whose areas overlap, as warnings.

### 5. The screen

- **Insets** are `TouchInput.safe` in `tick` on a touch screen, and `HostFacts.safe_insets` elsewhere, both from the host. The browser takes them from [`env(safe-area-inset-*)`](https://www.w3.org/TR/css-env-1/) with [`viewport-fit=cover`](https://webkit.org/blog/7929/designing-websites-for-iphone-x/), and Android from the system's insets, through JNI.
- **Rotation** is a new size and new insets, no event. `[targets.NAME.android] orientation` is `any` (default), `landscape` or `portrait`. The manifest says that the app is a game, as Android 16 [ignores the wish on large screens](https://developer.android.com/about/versions/16/behavior-changes-16) for other apps. A browser cannot promise it.
- **Gestures of the system.** On Android the bars stay hidden, which [turns the gestures at the edges off](https://developer.android.com/develop/ui/views/touch-and-input/gestures/gesturenav) until the player calls them back. Zones of the pad keep out of the insets. What the system still takes is cancelled. Back becomes `UI_CANCEL`.
- **Facts:** `HostFacts` gets `has_touch`. `has_pointer` is false on phones.
- **Text** stays `Window.set_text_input(on, rect)`. On a touch device it also shows the system's keyboard, whose height is in `keyboard`, and `v.fingers` scrolls the box that is written in above it. The browser host needs a hidden text field for it.

### 6. The recorder pays only for what there is

- In memory, the DVR and the tape keep a frame **without** `xr` and `touch`, 440 bytes. Poses and touches are in two lists beside it, made in the first tick that has some, as pads are. `Seated` has them only when the seating changed them. `Dvr.input` puts a frame together again, so nothing above it changes.
- On disk, touches are one more engine's piece in `ticks.bin`, as poses are: a version, the facts, and 24 bytes for each finger. Ticks without a touch screen have none. From this slice on, a piece with an engine's key that is not known is refused and not skipped.
- `Fingers`, `TouchPad`, their steps, and a view with fingers allocate nothing, held by `@budget(max_heap_allocs: 0)`. The one growth of the recorder is in `runner_core`, for development only.

### 7. Without a phone

- `platform.TouchScript` moves fingers between keys, tick by tick, as `xr.PoseScript` does for hands.
- `sausage touch tap|down|move|up|cancel|pinch` for a running game, as `sausage pad` for pads, and a `touch` part in `state.json`: fingers, owners, and what the pad presses. A debug overlay draws fingers, zones and hit areas.
- `sausage host phone` and `tablet` give insets and points, and make **the mouse a finger**. With Ctrl held a second one mirrors it, as in the [Android emulator](https://developer.android.com/studio/run/emulator).
- Chrome can be sent [real touches from a test](https://chromedevtools.github.io/devtools-protocol/tot/Input/). `sdl3` passes on those of a desktop's touch screen; `window_bgpu` has none.

### 8. For everyone

Players can set the size and opacity of the pad, swap its sides, and have a fixed stick; `TouchOptions` has these for `options_ui`. [A pinch or drag must not be the only way](https://www.w3.org/WAI/WCAG22/Understanding/pointer-gestures.html): the guide says so, and the example has zoom buttons. A long press is never the only way to anything in our own widgets. Screen readers cannot read a game on any of our hosts, and this does not change that.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | The recorder without XR: `dvr.blood`, `tape.blood`, `Seated` | — | 1,860 ticks without a headset keep at most 450 bytes each, counted in a test. All tests of poses, seeking, loops and crash takes pass unchanged. Takes are byte for byte as before | planned |
| 2 | `TouchInput`, `followed_by`, `after_tick`, `take_touches`, `Fingers`, `TouchScript`, the piece in `ticks.bin`, both ABI numbers and the C copies | 1 | A scripted take with a tap inside one tick, a pinch, a cancel and a turn of the screen replays from disk in a new process to the same state, also after a seek into the middle of a drag, and with other `HostFacts`. Broken pieces are refused. Without a touch screen the recorder keeps no byte more | planned |
| 3 | `TouchPad`, `input_ui.draw_touch_pad`, `.Touch`, `SeatManager` | 2 | In a test: stick, camera and a button with three fingers at once. A held button and a real pad do not flip the family. Losing a pad offers the screen. `games/ragball`'s rules are played by a script of touches, unchanged | planned |
| 4a | `ui`: a press for each finger, tap on release, layers, hit areas | 2 | Two buttons at once. A finger that began beside a button is free in the next tick. A dialog that opens under a finger. No test with the mouse changes | planned |
| 4b | `ui`: scrolling and glide, long press, pan and zoom in a `pointer_area` | 4a | A list with buttons scrolls without pressing one. A seek into a glide ends at the same place. The point under two fingers stays under them | planned |
| 5 | Browser: touches, insets, points; `sausage touch`, `sausage host phone`, overlay, `examples/sandbox_touch` with sticks, a map and a list | 3, 4b | Chrome, sent touches by a test: all of the sandbox, a cancelled one, and a game without `take_touches` that plays as before. Then by hand on one Android phone and, if it has WebGPU, one iPhone or iPad | planned |
| 6 | Android: touches, insets, orientation, Back | 2, 5, ADR 0120 slices 1 to 3 | On a desktop: made-up motion events, with changing indexes, become the right touches. On a phone and a tablet: the sandbox, turned while fingers are down, a call coming in, and no event left in the queue | planned |
| 7 | Text: the keyboard in browser and on Android, and its height | 5, 6 | A name is typed on both, and the box stays in sight | planned |
| 8 | `sdl3`: touch screens of desktops | 2 | A virtual SDL touch device in a test | planned |

**Slices 1 to 4b need no device, and 5 only for its last step.** 3 and 4a can be built side by side. Slice 5 of ADR 0120 keeps photo export, quality by heat, and `.aab`.

## Alternatives considered

- **Keep the mouse that is made of a finger, and add touches beside it,** as SDL and Godot do by default. Old games work, and every new one handles a press twice or loses its buttons.
- **The pad as a made-up gamepad** in `RawPadState`, as Unity has it. Not one line in a game that seats its pads, but the trouble above.
- **Sticks as widgets of `ui`.** One hit test for all, but every button of the pad would be a tick late, and a game without `ui` would have no sticks.
- **The view's layout in the state,** so that no finger has to wait for a tick. It is large, is there twice, and only a tap in the world would gain by it.
- **Poses and touches as bytes in the DVR's store** for data from outside. It is one code for memory and disk, but shares its 16 MB with netcode, and every seek would have to decode.
- **Ten fingers:** 48 bytes more. Two thumbs and two fingers are what we know to be used.

## Limits & risks

- **Pre-mortem: games build their view in `draw`,** and find that buttons ignore fingers. *Mitigation:* a view that got no `v.fingers` in a game that takes touches says so once (`ui.no_fingers`), with the fix.
- **Pre-mortem: it feels late.** One tick for the world, and one for a tap shorter than a tick, on top of what screen and system take, which we have not measured. *Mitigation:* buttons of the pad do not wait. Slice 5 films a phone to measure the whole way. If the tick matters, the view's hit areas can go into the state later without a change for games.
- **Pre-mortem: all is well on the desktop, and a hand covers the buttons on a phone.** *Mitigation:* slice 5 ends on real devices, and presets alone do not close it.
- **Pre-mortem: the change in `ui` breaks the mouse.** `CaptureOwner` is used in many places. *Mitigation:* the mouse stays its own press, and its tests may not change.
- **iOS** is not blocked: points, insets, cancel and ids fit it, and nothing in the contract is Android's. It is not designed here.
- **Left out:** vibration of the phone, several players on one screen, pens with pressure, sensors.
- **Not verified:** nothing ran on a phone or in a browser for this ADR. Not known: whether `focus()` on a hidden field opens the keyboard on an iPhone when it does not come straight from a touch, which the tick's way cannot offer; whether iPhone and iPad have a WebGPU that our renderer can use; whether a Steam Deck passes raw touches on. Unreal's guide on virtual joysticks could not be read, only its API page and its forum. The 10 points and 0.5 s are our choice, near to what systems do. The complaints are single forum threads, and say nothing about how common they are.

## As built
