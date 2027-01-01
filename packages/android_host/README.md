# android_host

What a game stands on in Android: a `NativeActivity` without Java of ours, its lifecycle, a flat window, the packs of the APK, a folder for saves, and the log ([ADR 0120](../../docs/decisions/0120-android-target.md)). It links into a target with `platform = "android"` only. How to build one is in `sausage guide ship`, and [examples/sandbox_android](../../examples/sandbox_android/README.md) is a small one.

```blood
@export("sausage_android_main")
pub fn start() {
    provide { std.sys.Host, std.Unsafe } { provide { android_host.Android, bgpu.Gpu, std.Log.Null } {
        let host = android_host.Session.open() ?? return
        defer host.close()
        let window = host.first_window() ?? return
        let gpu = gpu_bgpu.Session.native(.Android { window: window.raw }, window.width, window.height) ?? return
        defer gpu.close()
        while true {
            match host.pump(mut gpu) {
                .Quit => break,
                .Suspended => save(),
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
- **Saves and options** go to the folders of `folders()`, for `desktop_io.SaveDisk` and `desktop_io.OptionFile`. Write them when the pump says `.Suspended`: Android's thread waits for that, for 3 seconds at most. They outlive a process that is killed. The writes are not forced to the disk, so that a headset whose battery is pulled out right after may lose the last one.

Input events are handed back unread, so that Back leaves the game. Sound, gamepads, and hiding the system's bars by more than the theme are not here yet.

The tests play Android's part on a desktop. `bun tools/android_proof.ts` does so for the callbacks in C too, and looks at a whole APK.
