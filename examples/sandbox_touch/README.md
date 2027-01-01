# sandbox_touch

Three pages for fingers, in a browser ([ADR 0122](../../docs/decisions/0122-touch-input.md), slice 6):

- **Sticks.** A stick where the left thumb comes down, the camera under the right one, and two buttons: A jumps, X runs. It presses into seat 0, so a keyboard and a gamepad play the same page.
- **Map.** One finger drags it, two pinch it, and a tap marks a town. What is under a finger stays there. Six buttons do the same.
- **List.** 30 rows that go with a finger. Most are lamps, and each fifth is a slider.

Under the tabs of the first two stand the size of the screen, its scale, what to keep clear of, and how many fingers came and were taken away.

```sh
cd examples/sandbox_touch
../../build/sausage run --web               # builds it and says where it is; a desktop's mouse, keys and gamepad play it too
../../build/sausage dev                     # with a window; `sausage touch` is the finger then
../../build/sausage test
```

It needs `wasm-ld`: see `sausage guide ship`.

`bun test ./tools/touch_web.test.ts` in the engine's folder plays all of it in a headless Chrome with made-up fingers, a pen, a mouse and a gamepad, and leaves its pictures in `build/touch_web/`. `bun test ./tools/touch_take.test.ts` makes a take of a phone that is turned on the way, with `sausage x phone`, and a video of it in another size.

[`game/`](game/src/sandbox.blood) knows nothing of browsers. [`web_app/`](web_app/src/main.blood) is its page. Its `sandbox_*` exports are for the test, and a game needs none of them.

## By hand, on a phone

Nobody has done this yet. A browser has WebGPU only on a page from `localhost` or over HTTPS.

**Android,** with Chrome 121 or later, developer mode and a cable:

```sh
../../build/sausage run --web --port 8000 --no-open     # leave it running
adb reverse tcp:8000 tcp:8000
adb shell am start -a android.intent.action.VIEW -d http://localhost:8000/
```

**iPhone or iPad,** if its Safari has WebGPU: `../../build/sausage build --web`, and put all of `build/web/` on a server with HTTPS that the device reaches. Do it once in Safari and once from the Home Screen, as the insets differ.

The page says so when there is no WebGPU. Then write that down, with the device and its browser.

What to do, upright and on its side:

1. Walk, look around and jump, all at once, with two thumbs. No finger may scroll, zoom or select the page.
2. Nothing lies under the camera, the round corners or the bar at the lower edge, and `KEEP CLEAR` has numbers there.
3. Turn the phone with a thumb on the stick. The walker stops, and the count of `CANCELLED` goes up.
4. Put a thumb on the stick, and swipe home or pull the notifications down. After you come back nobody walks.
5. On the map: pinch it with two fingers, turn and drag them. The towns stay under them. Lift one and go on with the other: the map does not jump.
6. In the list: drag it from a button and over a slider. Nothing is pressed. Then press a lamp and move a slider.
7. With a gamepad: its first button takes the pad off the glass, and the first touch brings it back.
8. **How late it is.** Film the screen and a thumb with another phone at 240 pictures a second. Put the thumb on the left half, rest, and flick it aside. Count the pictures from when the thumb moves until the knob does, ten times, and divide the middle one by 0.24 for milliseconds. Write it into the ADR, with the device and its refresh rate.

`bun tools/compat.ts` has this as `touch-web-by-hand`.
