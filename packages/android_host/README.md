# android_host

What a game stands on in Android: a `NativeActivity` without Java of ours, its lifecycle, a flat window, the packs of the APK, a folder for saves, gamepads, audio focus, and the log ([ADR 0120](../../docs/decisions/0120-android-target.md)). It links into a target with `platform = "android"` only. How to build one is in `sausage guide ship`, and [examples/sandbox_android](../../examples/sandbox_android/README.md) is a small one.

```blood
@export("sausage_android_main")
pub fn start() {
    provide { std.sys.Host, std.Unsafe } { provide { android_host.Android, android_host.Device, bgpu.Gpu, std.Log.Null } {
        let host = android_host.Session.open() ?? return
        defer host.close()
        let window = host.first_window() ?? return
        let gpu = gpu_bgpu.Session.native(.Android { window: window.raw }, window.width, window.height) ?? return
        defer gpu.close()
        while true {
            match host.pump(mut gpu) {
                .Quit => break,
                .Suspended => { save(); let _ = disk.flush() },  // on the disk before the next pump
                .Frame => provide { gpu_bgpu.Live(gpu) } { draw(host.seconds()) },
            }
        }
    } }
}
```

Provide the GPU's layer for each frame, and not around the loop, as the pump changes the session that it is made from.

- **Two threads.** Android calls the activity on its own thread, which only puts events into a queue of 64. The game has one thread, on which all of `Session` is called. It is attached to the Java VM.
- **A window that goes** holds Android's thread until the pump has waited for the GPU and has taken the surface off it. The device and all on it stay.
- **A pause** holds it until the next pump, for 3 seconds at most. The game sees `.Suspended` in between, and writes its saves then. After that the pump sleeps, and `seconds()` stands still.
- **OpenXR** shows its own images: use `pump_base` in place of `pump`, and `java()` for the Java VM and the activity.
- **The end.** When the function returns, the activity is closed. A fault in it ends the process, with its message in the log.
- **The log** has what goes to stdout and stderr, under the tag `sausage`: one entry for each line, and a line of more than 4000 bytes in parts.
- **`stats()`** has the lifecycle, the windows, the queue, memory and the thermal status, as `text()` and `json()`.
- **Packs** are read where they are in the APK. `open_packs()` gives an `assets.Session`, and `packs()` the descriptors and places for a second reader, such as `desktop_io.Loader` with `assets.Library.open_slices`. Nothing is copied. A pack that a tool has compressed is refused with `android.pack_compressed`.
- **Saves and options** go to the folders of `folders()`, for `desktop_io.SaveDisk`, `desktop_io.SaveStore(disk)` and `desktop_io.OptionFile(disk)`. A thread writes them, and forces them to the disk. When the pump says `.Suspended`, save and then call `disk.flush()`, which returns when all is on the disk: Android's thread waits until the next pump, for 3 seconds at most. With a `save.SaveManager`, call its `drain` before. After that they outlive a process that is killed, and a battery that is pulled out.
- **Gamepads.** `provide android_host.Input(host.handle)` around the game's frame gives `platform.Input` with the same seats and deadzones as on other hosts. `poll_raw_pads` has the pads themselves, and `set_auto_seats(false)` leaves the seating to the game. The list of devices is read twice a second, and at once when an unknown pad speaks.
- **Events that the host does not use** go back to the system, so that Back on a phone or a headset leaves the game. Touch, keyboards and mice are among them for now.
- **Sound** comes from `audio_baudio_native`. Call `host.use_sound()` once, and `output.set_active(host.may_sound())` after each pump, also after `.Suspended`. The host then asks for the audio focus, and gives it back on a pause. It is not told when another app takes the sound while the game stays in front, as that needs Java.
- **Facts.** `provide android_host.Host(host.handle)` gives `platform.Host.facts()`, with `android` and `FormFactor.Headset`. `stats().device` has what they were made from.

Touch, keyboards, rumble, and hiding the system's bars by more than the theme are not here yet.

The tests play Android's part on a desktop. `bun tools/android_proof.ts` does so for the callbacks in C too, and looks at a whole APK.
