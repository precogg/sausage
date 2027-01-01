# sandbox_touch

Three pages for fingers, in a browser and as an app for Android ([ADR 0122](../../docs/decisions/0122-touch-input.md), slices 6 and 7):

- **Sticks.** A stick where the left thumb comes down, the camera under the right one, and two buttons: A jumps, X runs. It presses into seat 0, so a keyboard and a gamepad play the same page.
- **Map.** One finger drags it, two pinch it, and a tap marks a town. What is under a finger stays there. Six buttons do the same.
- **List.** 30 rows that go with a finger. Most are lamps, and each fifth is a slider.

Under the tabs of the first two stand the size of the screen, its scale, what to keep clear of, and how many fingers came and were taken away.

Back of the system goes from the list to the map, from there to the sticks, and from there out of the game.

```sh
cd examples/sandbox_touch
../../build/sausage run --web               # builds it and says where it is; a desktop's mouse, keys and gamepad play it too
../../build/sausage build --target phone    # build/phone/sandbox_touch.apk; `sausage guide ship` says what it needs
../../build/sausage dev                     # with a window; `sausage touch` is the finger then
../../build/sausage test
```

The page needs `wasm-ld`: see `sausage guide ship`.

`bun test ./tools/touch_web.test.ts` in the engine's folder plays all of it in a headless Chrome with made-up fingers, a pen, a mouse and a gamepad, and leaves its pictures in `build/touch_web/`. `bun test ./tools/touch_take.test.ts` makes a take of a phone that is turned on the way, with `sausage x phone`, and a video of it in another size.

[`game/`](game/src/sandbox.blood) knows nothing of browsers. [`web_app/`](web_app/src/main.blood) is its page. Its `sandbox_*` exports are for the test, and a game needs none of them. [`android_app/`](android_app/src/main.blood) is the app.

## By hand, in the browser of a phone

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

## By hand, as an app for Android

Nobody has done this yet. `bun tools/android_proof.ts` shows all of it that needs no device. This part needs a phone with Android 16, and then a tablet. Each needs developer mode, a cable and Vulkan 1.3. In this folder:

```sh
ID=com.example.sandbox_touch; APP=$ID/android.app.NativeActivity
seen() { adb logcat -d -s sausage | grep -E 'seen:|asleep:|host:|over after' | tail -${1:-2}; }
../../build/sausage build --target phone && adb install -r build/phone/sandbox_touch.apk
adb logcat -c; adb shell am start -n $APP; sleep 5; seen
```

The log has a line `seen:` with the page, the screen, its insets, `came`, `cancelled` and `backs`, whenever one of these changes, and a line `host:` after it.

First do steps 1 to 8 of the list above, as an app. `KEEP CLEAR` has the camera's side in it, and the bars of the system are hidden until you swipe from an edge. Then:

**1. Turned while fingers are down.** The command turns the screen, so that nothing depends on how the phone is held. Keep one thumb on the stick and the other on the camera before you start it:

```sh
adb shell settings put system accelerometer_rotation 0; adb shell settings put system user_rotation 0
sleep 5; adb shell settings put system user_rotation 1; sleep 2; seen     # both thumbs on the glass all this time
adb shell settings put system user_rotation 3; sleep 2; seen              # the other side: the insets change sides, and w and h stay
adb shell settings put system user_rotation 0; adb shell settings put system accelerometer_rotation 1
```

After the first turn `"cancelled"` has grown by 2, `"fingers"` is `[]`, and `w` and `h` have changed places. The walker stands still although the thumbs are still there. They count again when they come down anew. The game did not start again: `came` goes on from where it was.

**2. A call comes in.** Call the phone from another one while a thumb is on the stick, and answer. Without a second phone, `adb shell am start -a android.intent.action.DIAL` takes the game's place too, but it is not a call.

```sh
seen 3                                              # "cancelled" has grown by 1, and no finger is left
adb shell am start -n $APP; sleep 2; seen           # after the call: the same page, and nobody walks
```

If the call only shows a banner over the game, answer it there, and write down whether the finger was cancelled.

**3. One Back is one.** Go to the list with a tap on LIST, and then:

```sh
adb shell input keyevent KEYCODE_BACK; sleep 1; seen        # "page":"Map","backs":1 more than before, and not 2
adb shell input keyevent KEYCODE_BACK; sleep 1; seen        # "page":"Sticks"
adb shell input keyevent KEYCODE_BACK; sleep 2; seen 1      # the game is over after 3 backs
adb shell pidof $ID                                         # nothing, or a process without the game
```

Do it again by hand, with the gesture from the edge and, if the phone can show them, with the three buttons. The first swipe only brings the bars back. A gesture that you take back half way counts as none.

**4. Target 36 on Android 16.** Step 3 has to hold on this device:

```sh
adb shell getprop ro.build.version.sdk                     # 36
adb shell dumpsys package $ID | grep -o 'targetSdk=[0-9]*' # targetSdk=36
```

**5. Nothing is left in the queue.** Play for a minute with ten fingers, turn it, send it away and bring it back. Then lift all fingers:

```sh
adb shell dumpsys input | grep -A14 "$ID" | grep -E 'OutboundQueue|WaitQueue'    # each is <empty> or has length 0
adb logcat -d | grep -E "ANR in $ID|not responding"                              # nothing
```

**6. A gamepad beside fingers,** as in step 7 of the list above. Its B button is no Back of the system and may not leave the game.

Then `adb uninstall $ID`, and record it in the engine's folder with `bun tools/compat.ts pass touch-android-by-hand --by NAME`. Write the devices and the delay into ADR 0122.
