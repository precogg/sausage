# ADR 0120: An Android Target (`packages/android_host`, APKs Without Gradle)

- **Date:** 2026-12-31
- **Status:** Accepted
- **Accepted:** 2026-12-31, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0074](0074-core-and-optional-modules.md), [ADR 0089](0089-content-packs-vfs-and-streaming.md), [ADR 0099](0099-one-reader-of-packs.md), [ADR 0114](0114-web-stack.md)

## Open questions (all answered as recommended)

1. **Which GPU and physics stack on Android?** Only the pure-Blood one (`gpu_bgpu`, `box3d`, `audio_baudio`), or SDL3 and Jolt too? The first already links for arm64 without any C library of ours, and [ADR 0121](0121-openxr-stereo-and-6dof.md) needs it. The second would mean NDK builds of SDL3 and Jolt, and Java glue for SDL. *(Recommended: pure-Blood only. A game on Jolt needs a `box3d` target for Android, as it does for the web.)* **Answered on 2026-12-31:** pure-Blood only.
2. **Which devices first?** Quest 3 and 3S, or phones too? Phones add touch, rotation, insets, photo export and many GPU drivers. *(Recommended: Quest first. Phones are slice 5, after touch input has a design of its own.)* **Answered on 2026-12-31:** Quest first.

## Context

The game *A Closer Look: Sea Life* asks for Android phones and for Meta Quest 3. Both need the same base: a build, a package, a host and a way to install and debug.

What was tried on 2026-12-31, with Blood 0.0.28 and NDK 29.0.14206865, on Linux:

| Tried | Result |
| --- | --- |
| `blood build … --emit cdylib --target android-arm64` of a small package | An arm64 library for bionic, with its segments aligned to 16 KB |
| The same for `box3d`, `gpu_bgpu` and `render` together, with default flags | 8.3 MB, built in 25 s. It needs only `libc`, `libm` and `libdl` |
| A program (`--emit exe`) that draws with bgpu | Links against bionic. Useful for tests that `adb shell` starts without an APK |
| Running any of it on a device | **Not done yet** |

### What the code has, and what is wrong in it for Android

- [project.blood](../../packages/cli/src/project.blood) accepts `platform = "native"` or `"wasm32"`. The browser build in [build.blood](../../packages/cli/src/build.blood) already makes a `cdylib` and puts packs beside it.
- **bgpu does not find Vulkan.** [loader.blood](../../third_party/bgpu/pkg/bgpu-vk/loader.blood) opens `libvulkan.so.1`, and Android has [`libvulkan.so`](https://source.android.com/docs/core/graphics/implement-vulkan). [instance.blood](../../third_party/bgpu/pkg/bgpu-hal/vulkan/instance.blood) never asks for `VK_KHR_android_surface`, which [surface.blood](../../third_party/bgpu/pkg/bgpu-hal/vulkan/surface.blood) then requires.
- [session.blood](../../packages/gpu_bgpu/src/session.blood) cannot change its surface: it lets go of the instance and adapter, which a new one needs, and a session without a surface counts as one without a window. `platform.NativeWindow` has no kind for Android.
- `std.os.Os` has no Android, so code that asks for `.Linux` gets a yes there: [storage.blood](../../packages/desktop_io/src/storage.blood) looks for XDG folders and shows errors with `zenity`, [output.blood](../../packages/audio_baudio_native/src/output.blood) tries PulseAudio and ALSA, and `Library.open_own` in [shipped.blood](../../packages/assets/src/shipped.blood) looks for packs beside the program, which on Android is the system's.
- baudio has no device for Android. What goes to stderr, such as Vulkan's validation messages, is not in Android's log.
- **Packs fit half way.** `Pack.open_at` in [patty_read.blood](../../packages/assets/src/patty_read.blood) reads a pack that is a part of a larger file, from a descriptor, a start and a length. What is above it, `Library` and `Session` in [shipped.blood](../../packages/assets/src/shipped.blood), opens only a folder or the program's own file.

### What others do

- **Unity** [uses Gradle for all Android builds](https://docs.unity.com/en-us/engine/current/manual/platform-specific/android/introducing/gradle-overview).
- **Godot** fills in an [APK that was built beforehand](https://docs.godotengine.org/en/stable/tutorials/export/exporting_for_android.html), and needs [Gradle](https://docs.godotengine.org/en/stable/tutorials/export/android_gradle_build.html) for `.aab` files, for Android SDKs in Java or Kotlin, and for changes of the template.
- **SDL** has [a small Java part](https://raw.githubusercontent.com/libsdl-org/SDL/main/docs/README-android.md) and a Gradle project. It builds its own tests without Gradle, with a JDK and `keytool`.
- **Rust** has [cargo-apk](https://github.com/rust-mobile/cargo-apk), "ideal for apps that provide a NativeActivity". [xbuild](https://github.com/rust-mobile/xbuild), which wanted to do more, is marked as unmaintained.

We take Godot's and cargo-apk's way: no Gradle while there is no Java. The price is the same as theirs: an `.aab` or a store's SDK needs Gradle or work of our own. This is from the projects' own pages. What their users complain about was not surveyed.

What the stores ask for: new apps on the Horizon Store must [target Android 14 (API 34) from 2027-01-15](https://developers.meta.com/horizon/blog/meta-quest-apps-android-14-march-1). For VR apps its [page on manifests](https://developers.meta.com/horizon/resources/publish-mobile-manifest/) takes 34 and nothing else, and recommends `minSdkVersion` 32. Google Play asks for [API 36 on phones](https://developer.android.com/google/play/requirements/target-sdk) since 2026-08-31, and for [16 KB pages](https://developer.android.com/guide/practices/page-sizes), for updates too from 2027-02-01.

## Decision

- **Ring:** `packages/android_host` is Ring 2. The CLI's part is Ring 1. Ring 0 does not change.
- **Module tier:** Optional. It links into an Android target only, and `sausage check` refuses it elsewhere with `check.target_incompatible`.
- **Reload tier:** none on the device at first. A change of the host or of a backend restarts it. Work goes on under `sausage dev` on the desktop, through `[targets.quest.dev]` as web games do.

### Host

It is to Android what [`web_host`](../../packages/web_host/src/session.blood) is to the browser. It has two parts:

1. **The base:** the activity, its lifecycle, saves, options, packs, sound, gamepads and the log.
2. **A flat window**, for an app that draws to an `ANativeWindow`. With [ADR 0121](0121-openxr-stereo-and-6dof.md)'s `openxr` this part is not opened, as OpenXR owns the images.

- **Entry.** A `NativeActivity`, so no Java of ours and no `classes.dex` (`hasCode="false"`). The library exports `ANativeActivity_onCreate`, takes the callbacks on Android's thread, and hands them to one game thread through a queue. Things that have only a Java interface, such as hiding the system's bars and audio focus, are calls through JNI to classes of the system. The game thread is attached to the `JavaVM`. The host keeps a global reference to the activity for as long as the process may use it, and gives both to `openxr`.
- **Lifecycle.** `onNativeWindowDestroyed` waits until the game thread has said that the surface is gone; the device and all on it stay. `gpu_bgpu.Session` keeps its instance and adapter, and gets `detach_surface`, which waits until the GPU is done, and `attach_surface`. Between them `begin_screen` says that there is no screen, which is not the same as having no window. `onPause` sets `HostFacts.suspended`, stops the clock and the sound, and writes saves. On resume no time has passed for the game.
- **Packs** are stored in the APK without compression. `AAsset_openFileDescriptor64` gives a descriptor, a start and a length, and the asset is closed at once. `assets` gets `Session.open_slices`, which takes such descriptors, owns them from then on, closes all of them also when it fails, and looks into no folder. So there is one reader, as [ADR 0099](0099-one-reader-of-packs.md) says, and no copy of a whole pack in memory. An asset that was compressed has no descriptor, and the host refuses it with `android.pack_compressed`.
- **Saves** go to the app's `internalDataPath`, with the writes of `desktop_io`.
- **Sound** is AAudio, one more device in `audio_baudio_native`, asked for before PulseAudio and ALSA through `dlopen("libaaudio.so")`. When headphones come or go, AAudio ends the stream, and the host opens another.
- **Log.** stderr goes to Android's log through a pipe. A `core.Diagnostic` stays one line of JSON.
- **Facts.** `platform.HostFacts` gets `android: bool`, and `FormFactor` gets `Headset`. They are for games and for Ring 1. Ring 2 and `third_party` cannot ask for them, so there the host passes in what to use, or the library that is there decides.

`HostFacts` crosses two boundaries, so slice 3 raises `SAUSAGE_API_VERSION` in [sausage_api.h](../../packages/guest/csrc/sausage_api.h) **and** `BACKEND_ABI` in [backend.blood](../../packages/runner_core/src/backend.blood). Each slice here and in ADR 0121 that changes such a layout raises the numbers that it touches when it lands, and whoever merges second raises them again.

### Build

```toml
[targets.quest]
package = "quest_app"
platform = "android"

[targets.quest.android]
id = "com.example.game"    # required
version_code = 1              # required, a whole number that grows with each upload
min_sdk = 32                  # default
target_sdk = 34               # default. Google Play asks for 36 on phones
icon = "assets/icon.png"      # required for a release
```

`sausage build --target quest` does this, **without Gradle**:

1. `blood build --target android-arm64 --emit cdylib`.
2. Put the icon into a `res/mipmap-xxxhdpi/` of its own and run `aapt2 compile`, or leave both out of a debug build without an icon; `aapt2 link` against the platform's `android.jar`, with a manifest that the CLI writes.
3. Add `lib/arm64-v8a/*.so` (the game and every library that it needs) and `assets/*.patty` to the APK, **stored, not compressed**, and the notices of [ADR 0074](0074-core-and-optional-modules.md) as `assets/licenses/`. `build.missing_license` refuses the build as on other platforms.
4. `zipalign -P 16 -f 4`, then `apksigner sign`, and then four checks of the signed file: `zipalign -c -P 16 4`; `apksigner verify`; each library's segments; and that libraries and packs are stored and the notices are there.

The manifest has `android.app.lib_name`, `extractNativeLibs="false"`, `versionName` from `[project] version` (a release without one fails with `project.no_version`), the label from `[project] name`, `exported`, and the `configChanges` that the host handles by itself. Only a build without `--release` is `debuggable`. A target whose packages include `openxr` is an XR target and gets more, which ADR 0121 lists. [project.blood](../../packages/cli/src/project.blood) and [backends.blood](../../packages/cli/src/backends.blood) learn the new keys, `[targets.<name>.dev]` for Android, and which packages do not go there.

Without a key in the environment it signs with a debug key, which it makes with `keytool` when there is none, and says that a store will refuse the file. A key's password is never in `sausage.toml`.

`sausage run --target quest` installs with `adb`, starts the app and follows its log. `sausage doctor` looks for the NDK, build tools 35 or later (`zipalign -P`), the platform, `adb` and a JDK, as `apksigner` and `keytool` need one. It accepts `ANDROID_HOME`, `ANDROID_SDK_ROOT` or `ANDROID_NDK_HOME`. It also names the two things that stop a headset under Linux: no permission for the USB device, and a headset that has not allowed this computer.

### Seeing what happens, and allocations

`android_host.Stats` is text and JSON like the browser host's: state of the lifecycle, surface, packs, sound, memory and the phone's or headset's thermal status. A tick of the pump, with events in the queue, has a test with `@budget(max_heap_allocs: 0)`.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | bgpu finds Vulkan and makes an Android surface; every `.Linux` in packages that Android reaches is looked at; `platform = "android"`, APK, signing, `doctor`, `run`; `android_host` with a flat window, lifecycle and log | — | On a Quest 3: starts as a flat app. The window is destroyed and made again ten times, also while a frame is being drawn, **seen in the log**, and a texture from before the first time is still drawn right. No Vulkan validation errors, and one made on purpose shows in the log. The four checks of the build pass | planned |
| 2 | Packs, saves, options; `render` and `box3d` in `examples/sandbox_android` | 1 | The lit cube falls. A save outlives a forced stop. With 150 MB of packs, opening them adds less than 10 MB of memory, and reading every asset once leaves no more than what the game kept. A compressed pack is refused. Opening and closing ten times leaves no descriptor open. The picture matches the desktop's within 2/255, apart from known rounding | planned |
| 3 | AAudio device, gamepads, `HostFacts`, both ABI numbers | 1 | 10 minutes without an underrun. A gamepad moves the cube, and the sandbox prints the facts of a headset. Sound stops on pause, and comes back after that and after headphones are pulled. An old game library is refused, and a game on SDL runs as before | planned |
| 4 | Release signing, symbols kept beside the APK, entries in `compat/checks.toml` | 2 | A crash on the device becomes a trace with names. A signed release installs over the one before | planned |
| 5 | Phones: photo export to shared storage, quality by heat and power, `.aab`. Touch, rotation and insets are slice 7 of [ADR 0122](0122-touch-input.md) | 2 | Set when it is taken up | deferred |
| 6 | Hot reload on a device over `adb` | 2 | Save to picture in less than 5 s. A bad build rolls back | undecided |

## Alternatives considered

- **SDL3's Android host:** brings touch, keyboard and sensors, but also Java, Gradle in practice, and a second owner of the activity beside OpenXR.
- **Gradle:** what everybody uses, and what plugins expect. It would be the slowest and largest part of the toolchain. If a store SDK needs it one day, the library and packs can go into a Gradle project unchanged.
- **`GameActivity`:** better text input than `NativeActivity`, but needs Java and AndroidX. Revisit it with phones.
- **`AAsset_getBuffer` for packs:** the reader for packs in memory takes bytes that it owns and checks all of them on opening, so the whole set, 147 MB for this game, would be in memory at the start.

## Limits & risks

- **Pre-mortem: it links but does not run.** Blood's runtime on bionic (threads, traps, `dlopen` of Vulkan) has not run on a device here. *Mitigation:* slice 1 is first and small, and everything else waits for it.
- **Pre-mortem: code takes Android for a Linux desktop,** in silence. *Mitigation:* the search is in slice 1, and what was found is above.
- **Steam, ENet and voice** do not work on Android under this ADR. `sausage check` refuses them.
- bgpu's own OpenGL search for Linux displays also runs on Android. `gpu_bgpu` asks for Vulkan only there.
- An emulator does not replace a device: the one installed here is x86-64, and Blood names only arm64 for Android.

## As built

### Slice 1

Built and tested without a device. **The proof on a Quest 3 has not run**, so this slice is not done. The commands are in [sandbox_android](../../examples/sandbox_android/README.md).

- **The NDK's functions are looked up with `dlopen`,** as Blood 0.0.28 has no section for Android's libraries in `package.blood` and refuses libraries that no manifest names. `linux` in `ffi` does not apply to Android either.
- **Blood links for API 28, which has no `statx`,** and bgpu's code for Linux displays names it. `android_host` has a hidden stand-in that answers `ENOSYS`. That code never runs on Android.
- **The system's bars** are hidden by the activity's theme, not through JNI. Audio focus waits for slice 3.
- **The build also looks at the library itself:** it has to export the entry, and may need only libraries that are in the APK or that Android offers to apps.
- **`apksigner` is started as `java -jar`,** so its script does not have to find a JDK. With `min_sdk = 32` it signs with scheme v3 only.
- **A release key from the environment** is here already, ahead of slice 4: `SAUSAGE_ANDROID_KEYSTORE`, `_KEY_ALIAS`, `_KEYSTORE_PASSWORD` and `_KEY_PASSWORD`.
- **`desktop_io` and `audio_baudio_native` are refused** in an Android target until slices 2 and 3, as they take Android for a Linux desktop. Packs go into the APK, but the host cannot open them yet.
- **Size of the sandbox's APK:** 14.5 MB for debug and 6.6 MB for release.

### Slice 2

Built and tested without a device. **Nothing of the acceptance proof has run on a headset**, so this slice is not done. The commands are in [sandbox_android](../../examples/sandbox_android/README.md).

- **`open_slices` makes the same library as packs in a folder,** so a game reads them through `assets.Live`. `Library.open_slices` is the same for `desktop_io.Loader`, which needs descriptors of its own. Which packs may be missing follows the rules for packs in memory of [ADR 0114](0114-web-stack.md). Mods, optional packs that come later and `stage` find nothing, as no folder is looked into.
- **`PackSlice.of` takes the open file itself** and not its number, so that only `android_host` in Ring 2 touches raw descriptors.
- **A place that is not in its file,** a file that is there twice, and a name that is there twice are `content.bad_slice`.
- **A missing descriptor is taken for compression,** as Android does not say why there is none. Only too many open files is told apart, as `android.pack_unread`.
- **`android_host` names the folders** (`folders()`), and the app gives them to `desktop_io`. `find_storage` and `error_dialog` know Android by `ANDROID_ROOT` and `ANDROID_DATA`, which the system sets for each app: the first fails with `storage.android`, and the second writes to the log. `HostFacts` is not there yet, and would not reach a start that fails before the host is open.
- **The writes of `desktop_io` are forced to the disk,** as [ADR 0028](0028-save-data-and-storage-paths.md) asks, and a thread does them. At first they were not: Blood's `write_atomic` renames without `fsync`, and a battery that was pulled out could have cost the save and its backup.
- **Saves on a pause** have to be on the disk before the next pump, which lets Android go on. `desktop_io.SaveDisk.flush` waits for that. The pump of slice 1 holds Android until the game comes back to it, and a test shows the order.
- **On the desktop, from an APK with 150 MB of packs:** opening 2 packs took less than 2 MB, and reading all 32 assets left about 5 MB with the allocator, about one of the largest. Ten times open and closed left no file open. A program killed 20 times while it wrote saves had the last one whole each time.
- **Size of the sandbox's APK** with `render` and `box3d`: 20.3 MB for debug and 9.6 MB for release, with sound.

### Slice 3

Built and tested without a device. **The proof on a Quest 3 has not run**, so this slice is not done. The commands are in [sandbox_android](../../examples/sandbox_android/README.md#sound-gamepads-and-facts).

- **AAudio has no callback of ours.** The thread that already fed PulseAudio and ALSA writes to the stream without waiting. So nothing of ours can block AAudio's thread, and a lost stream is never replaced from there. The thread sees the loss as a failed write, as the stream's state, or as a second without progress. The buffer is 20 ms.
- **`libaaudio.so` decides** that this is Android. PulseAudio and ALSA are not tried after it, even if it fails.
- **The game connects focus and sound** with `use_sound`, `may_sound` and `set_active`, as neither package knows the other.
- **Nobody tells the host of a lost focus** while the game stays in front, as a listener needs a Java class. Focus is asked for on resume and when the window gets it back, every second while it is refused, and given back on a pause.
- **Pads are found by asking twice a second,** as a listener for devices needs Java too. A pad that speaks before that is asked for at once. Rumble, keyboards and mice are not there.
- **A headset is known** by the mode of its interface, its features or its maker. Which of them a Quest 3 answers to is not known yet.
- **`SAUSAGE_API_VERSION` is 51 and `BACKEND_ABI` is 6.** `HostFacts` kept its 36 bytes, as `android` took the place of padding. Only the numbers tell an old library from a new one.
- **The pad pushes the cube** of the sandbox, since both slices are one app.

### Slice 4

Built and tested without a device. **No device has run any of it**: no release was installed over another, and no crash of a device was read. So this slice is not done. The commands are in [sandbox_android](../../examples/sandbox_android/README.md#a-release-and-a-crash).

- **A release refuses a debug key,** and does not start to build without a key of its own (`android.no_key`, `android.debug_key`). This departs from the decision above, by which a build without a key is signed with a debug key and says that a store will refuse it. That still holds without `--release`. A player's app that was once installed with a debug key takes no update with another, so the warning came too late.
- **A debug key is known by the name in its certificate,** `CN=Android Debug`, which Android Studio and we give it. One with another name is not noticed.
- **`sausage build --release --over OLD.apk`** fails when the new APK could not replace the old one: another id, another key, or a `version_code` that is not higher. Without it nothing is compared, as the CLI does not know what players have. Android decides the same by itself, and here only the SDK's tools have said so.
- **Passwords** are read from the environment by `apksigner` itself, so no list of processes has them, and the CLI takes them out of what a failed tool says. The proof looks at the arguments of all processes while it signs.
- **Android builds use Blood's `--symbols`,** debug ones too. It gives the library a build id and the tables to walk up the stack, both of which a release did not have before: a device could not have named the library, nor have found the callers. `llvm-strip` then takes the names and lines out of the APK's copy, and the tables stay.
- **The symbols are `NAME.symbols/libgame.so`** beside `NAME.apk`, about 50 to 65 MB for the sandbox. The build checks that both have the same build id. Each build replaces them, so whoever hands out a release has to keep the folder.
- **`sausage crash`** reads the log of the device, a file or a tombstone, takes the newest crash of the app, and asks the NDK's `llvm-symbolizer`, which also knows what was inlined. Blood's own `binfmt` reads the same lines but not that. Symbols of another build are `android.other_symbols`.
- **A fault that Blood stops has no stack any more** when the host calls `abort`, as Blood has unwound to the exported function. The report then has Blood's message, with the innermost function and its line, and the trace shows only the host. Callers would need a hook in Blood at the place of the fault. Wrong addresses in native code or through `std.Unsafe` have their whole stack.
- **The C code of the host** has names but no lines, as Blood compiles it without them.
- **Size of the sandbox's APK:** 16.4 MB for debug and 10.2 MB for release. The debug one is smaller than in slice 3, as it lost its names, and the release larger, by the tables.
