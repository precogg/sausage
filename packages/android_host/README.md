# android_host

What a game stands on in Android: a `NativeActivity` without Java of ours, its lifecycle, a flat window, the packs of the APK, a folder for saves, fingers, gamepads, audio focus, and the log ([ADR 0120](../../docs/decisions/0120-android-target.md), [ADR 0122](../../docs/decisions/0122-touch-input.md)). It links into a target with `platform = "android"` only. How to build one is in `sausage guide ship`, and [examples/sandbox_android](../../examples/sandbox_android/README.md) is a small one.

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
- **Fingers.** A game that calls `platform.Input.take_touches(true)` has them in `InputFrame.touch`, with the scale of the screen and the insets of its bars and its camera. Without the call the first one is the left mouse button. A loop that polls more often than it ticks uses `input.followed_by(host.poll_after(input, ticked))`, so that no tap is lost. A turn, a lost focus, a pause and a window that goes cancel every finger that is down. One that Android takes back alone, such as a palm, is cancelled alone. A pen that touches is a finger, and one that hovers is nobody.
- **Back** of the system is one `UI_CANCEL | UI_BACK` in seat 0, which a tick sees once, when the key is let go of. **It no longer leaves the game by itself:** the game goes a page back, and calls `host.quit()` or returns when there is none. Without that, nobody can leave with Back.
- **One reader** takes all that is in Android's queue in each pump and answers it at once, also while the game sleeps, twice a second. Android ends an app that leaves an event there for 5 seconds.
- **Events that the host does not use** go back to the system. Keys of keyboards, mice and touchpads are among them for now.
- **The screen.** The bars are hidden, and a swipe from an edge brings them back for a moment. The picture goes under the camera too, so a layout keeps clear of `touch.safe`, or of `HostFacts.safe_insets` where there is no touch screen. `[targets.NAME.android] orientation` says which way up. A turn is a new size or new insets, and never a new start.
- **Sound** comes from `audio_baudio_native`. Call `host.use_sound()` once, and `output.set_active(host.may_sound())` after each pump, also after `.Suspended`. The host then asks for the audio focus, and gives it back on a pause. It is not told when another app takes the sound while the game stays in front, as that needs Java.
- **Facts.** `provide android_host.Host(host.handle)` gives `platform.Host.facts()`, with `android` and `FormFactor.Headset`. `stats().device` has what they were made from.

Keyboards, mice and rumble are not here yet, and no phone has run the part with fingers: [sandbox_touch](../../examples/sandbox_touch/README.md) says how to.

The tests play Android's part on a desktop. `bun tools/android_proof.ts` does so for the callbacks in C too, and looks at whole APKs; with `--host` it stops after the C.
