# sandbox_android

A flat app for Android that changes the colour of the screen and shows a texture of four squares ([ADR 0120](../../docs/decisions/0120-android-target.md), slice 1). The texture is made once. After each new window the app draws it into a small target, reads that back, and writes to the log whether it is still right.

`quest/` is the app for Android, `app/` the same picture on a desktop without a window, `picture/` what both draw, and `mistake/` one wrong call to Vulkan, to see that its complaint can be read.

```sh
export ANDROID_HOME=...      # with the NDK, build tools 35 or later and platform 34
../../build/sausage sync
../../build/sausage doctor
../../build/sausage build --target quest     # build/quest/sandbox_android.apk
```

`bun tools/android_proof.ts` in the engine's folder builds and inspects the APK without a device.

## The run on a headset

It needs developer mode, a cable, and "Always allow from this computer" in the headset. Keep the headset awake, on the head or with its sensor covered.

```sh
ID=com.example.sandbox_android; APP=$ID/android.app.NativeActivity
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

It passes with `surface 2` to `surface 11`, each with `texture right` and `wrong so far 0`, and with `10 went` in the last. If the count stays behind, the system kept the window: use `adb shell input keyevent KEYCODE_HOME` for the first command. The app never stops drawing for this, so the windows go while it is at a frame.

**Vulkan's validation.** Take `libVkLayer_khronos_validation.so` for arm64-v8a from a release of [Vulkan-ValidationLayers](https://github.com/KhronosGroup/Vulkan-ValidationLayers/releases). The app has to be a debug build.

```sh
adb push libVkLayer_khronos_validation.so /data/local/tmp/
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
