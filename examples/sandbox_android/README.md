# sandbox_android

A flat app for Android in which a lit cube falls, again and again ([ADR 0120](../../docs/decisions/0120-android-target.md), slices 1 to 3). Its size and colour come from a pack in the APK, and how often it fell is kept in a save. The left stick of a gamepad pushes it over the ground, and the south button beeps. The app hums quietly all the time, so that a gap can be heard. A texture of four points, made once and shown in the corner, is drawn into a small target after each new window and read back, and the log says whether it is still right.

`quest/` is the app for Android and `app/` the same on a desktop without a window. `cube/` and `picture/` are what both play and draw, and `mistake/` is one wrong call to Vulkan, to see that its complaint can be read.

```sh
export ANDROID_HOME=...      # with the NDK, build tools 35 or later and platform 34
../../build/sausage sync
../../build/sausage doctor
../../build/sausage build --target quest     # build/quest/sandbox_android.apk
```

`bun tools/android_proof.ts` in the engine's folder builds and inspects the APK without a device. It opens the packs of the APK at their places in it, reads 150 MB of them, and ends a program that writes saves 20 times. It leaves three APKs in `build/android_proof/` there, which the run below uses.

## The run on a headset

Run `bun tools/android_proof.ts` first.

It needs developer mode, a cable, and "Always allow from this computer" in the headset. Keep the headset awake, on the head or with its sensor covered.

```sh
ID=com.example.sandbox_android; APP=$ID/android.app.NativeActivity; PROOF=../../build/android_proof
../../build/sausage run --target quest        # installs, starts and follows the log; Ctrl+C leaves the app running
```

The log has to say `surface 1: texture right`. Look at the picture too: `adb exec-out screencap -p > build/shot.png`.

**Ten windows.** In a second terminal. Settings comes over the app and takes its window:

```sh
for i in $(seq 10); do
  adb shell am start -a android.settings.SETTINGS; sleep 2
  adb shell am start -n $APP; sleep 3
done
adb logcat -d -s sausage | grep -E 'surface|suspended|WRONG'
```

It passes with `surface 2` to `surface 11`, each with `texture right` and `wrong so far 0`, and with `10 went` in the last. A `saved:` stands before each `suspended`. If the count stays behind, the system kept the window: use `adb shell input keyevent KEYCODE_HOME` for the first command. The app never stops drawing for this, so the windows go while it is at a frame.

**The packs.** `big.apk` has 150 MB of them, and `compressed.apk` one that is compressed. The proof signs with a key of its own, so the app has to go before and after:

```sh
adb uninstall $ID
adb install $PROOF/compressed.apk; adb logcat -c
adb shell am start -n $APP; sleep 5
adb logcat -d -s sausage                      # {"code":"android.pack_compressed",...}, and the app is gone
adb install -r $PROOF/big.apk; adb logcat -c
adb shell am start -n $APP; sleep 15
adb logcat -d -s sausage | grep -E 'packs|background'
```

It passes with `packs right` and `read in the background: true the cube has fallen`. `packs right` means that opening took less than 10 MB, that after reading all assets once not much more was left than the allocator may keep of the largest two, and that no file was open after ten times. The numbers stand behind it. Look at the headset: the cube falls, turns and lies still, with its shadow under it.

**The save.** HOME sends the app to sleep, and only then it writes:

```sh
adb shell input keyevent KEYCODE_HOME; sleep 2
adb logcat -d -s sausage | grep saved: | tail -1     # saved: {"starts":1,"falls":3,"writes":1}
adb shell am force-stop $ID
adb shell am start -n $APP; sleep 5
adb logcat -d -s sausage | grep kept: | tail -1      # kept: the same numbers, options first_start = false
```

The line with `saved:` has to come before the one with `suspended`, and the same `falls` after the forced stop.

**The picture.** At each start the app draws the cube at tick 40 into a picture of 320x180:

```sh
adb exec-out run-as $ID cat files/logs/shot.png > build/headset.png
(cd ../.. && bun tools/android_proof.ts --compare examples/sandbox_android/build/headset.png)
adb uninstall $ID
```

It passes when at most 57 of the 57600 pixels, which lie on edges, differ by more than 2/255. NVIDIA's driver and lavapipe differ in 1. If more do, compare `cube at` in the log with what the desktop says, to tell physics from drawing.

**Vulkan's validation.** Take `libVkLayer_khronos_validation.so` for arm64-v8a from a release of [Vulkan-ValidationLayers](https://github.com/KhronosGroup/Vulkan-ValidationLayers/releases). The app has to be a debug build.

```sh
adb push libVkLayer_khronos_validation.so /data/local/tmp/
../../build/sausage build --target quest && adb install build/quest/sandbox_android.apk
adb shell run-as $ID cp /data/local/tmp/libVkLayer_khronos_validation.so .
adb shell settings put global enable_gpu_debug_layers 1
adb shell settings put global gpu_debug_app $ID
adb shell settings put global gpu_debug_layers VK_LAYER_KHRONOS_validation
adb shell setprop debug.sausage.validation 2
adb shell am force-stop $ID; adb shell am start -n $APP; sleep 5
adb logcat -d -s sausage | grep VUID          # VUID-VkBufferCreateInfo-size-00912, the mistake made on purpose
adb shell setprop debug.sausage.validation 1
adb logcat -c; adb shell am force-stop $ID; adb shell am start -n $APP
# the ten windows again, and then
adb logcat -d -s sausage | grep VUID          # nothing
```

Only the first answer shows that the second one means something. `adb logcat -c` clears the device's log. Afterwards:

```sh
adb shell settings delete global enable_gpu_debug_layers
adb shell settings delete global gpu_debug_app
adb shell settings delete global gpu_debug_layers
adb shell setprop debug.sausage.validation 0
adb uninstall $ID
```

## Sound, gamepads and facts

The log has a line every 10 seconds, and one more for each pad, button and pause.

```sh
adb shell am force-stop $ID; adb logcat -c; adb shell am start -n $APP; sleep 5
adb logcat -d -s sausage | grep -E 'facts:|sound'
```

- **Facts.** On a headset the line `facts:` has `"form_factor":"Headset"` and `"android":true`. After `from` it has what the system said, which is what to look at if the form factor is wrong.
- **10 minutes without an underrun.** Keep the headset awake and the app in front, and then compare the first and the last line. `underruns` and `streams` may not grow, and the hum may not click.

  ```sh
  sleep 600; adb logcat -d -s sausage | grep ' falls: ' | sed -n '1p;$p'
  ```

- **A gamepad.** Connect one over Bluetooth or USB. The log says `1 gamepads:`, the left stick pushes the cube, and the south button beeps. Switch it off and on again: `0 gamepads:` and `1 gamepads:`. Connect a second one too, if there is one. Back of the system itself still has to leave the app.
- **Pause.** The hum has to stop while Settings is in front, and to come back after it:

  ```sh
  adb shell am start -a android.settings.SETTINGS; sleep 3
  adb shell dumpsys audio | grep -A8 'Audio Focus stack'     # no $ID
  adb shell am start -n $APP; sleep 3
  adb shell dumpsys audio | grep -A8 'Audio Focus stack'     # $ID
  ```

- **Headphones.** Plug them in and pull them out while it hums, three times. The hum goes on in the other place within about a second, and `streams` grows in the next line.
