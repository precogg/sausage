# ADR 0120: An Android Target (`packages/android_host`, APKs Without Gradle)

- **Date:** 2026-12-31
- **Status:** Proposed
- **Builds on:** [ADR 0074](0074-core-and-optional-modules.md), [ADR 0089](0089-content-packs-vfs-and-streaming.md), [ADR 0099](0099-one-reader-of-packs.md), [ADR 0114](0114-web-stack.md)

## Open questions

1. **Which GPU and physics stack on Android?** Only the pure-Blood one (`gpu_bgpu`, `box3d`, `audio_baudio`), or SDL3 and Jolt too? The first already links for arm64 without any C library of ours, and [ADR 0121](0121-openxr-stereo-and-6dof.md) needs it. The second would mean NDK builds of SDL3 and Jolt, and Java glue for SDL. *(Recommended: pure-Blood only. A game on Jolt needs a `box3d` target for Android, as it does for the web.)*
2. **Which devices first?** Quest 3 and 3S, or phones too? Phones add touch, rotation, insets, photo export and many GPU drivers. *(Recommended: Quest first. Phones are slice 5, after touch input has a design of its own.)*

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
- `gpu_bgpu.Session` cannot give up its surface and get another one with the device kept.
- `std.os.Os` has no Android, so code that asks for `.Linux` gets a yes there: [storage.blood](../../packages/desktop_io/src/storage.blood) looks for XDG folders and shows errors with `zenity`, [output.blood](../../packages/audio_baudio_native/src/output.blood) tries PulseAudio and ALSA, and `Library.open_own` in [shipped.blood](../../packages/assets/src/shipped.blood) looks for packs beside the program, which on Android is the system's.
- baudio has no device for Android. What goes to stderr, such as Vulkan's validation messages, is not in Android's log.
- **Packs fit already.** `Pack.open_at` in [patty_read.blood](../../packages/assets/src/patty_read.blood) reads a pack that is a part of a larger file, from a file descriptor, a start and a length.

### What others do

Unity and Unreal build their Android packages with Gradle, and SDL's Android host is a Java activity around native code. The tools that Gradle runs at the end (`aapt2`, `zipalign`, `apksigner`) also work alone. We have no Java to build, and use them directly. Evidence is thin here: this is from how the tools are documented and from general knowledge, and not a survey of how games fare with it.

What the stores ask for: new apps on the Horizon Store must [target Android 14 (API 34) from 2027-01-15](https://developers.meta.com/horizon/blog/meta-quest-apps-android-14-march-1), and may keep `minSdkVersion` 32. Google Play asks for [API 36 on phones](https://developer.android.com/google/play/requirements/target-sdk) since 2026-08-31, and for [16 KB pages](https://developer.android.com/guide/practices/page-sizes), for updates too from 2027-02-01.

## Decision

- **Ring:** `packages/android_host` is Ring 2. The CLI's part is Ring 1. Ring 0 does not change.
- **Module tier:** Optional. It links into an Android target only, and `sausage check` refuses it elsewhere with `check.target_incompatible`.
- **Reload tier:** none on the device at first. A change of the host or of a backend restarts it. Work goes on under `sausage dev` on the desktop, through `[targets.quest.dev]` as web games do.

### Host

It is to Android what [`web_host`](../../packages/web_host/src/session.blood) is to the browser. It has two parts:

1. **The base:** the activity, its lifecycle, saves, options, packs, sound, gamepads and the log.
2. **A flat window**, for an app that draws to an `ANativeWindow`. With [ADR 0121](0121-openxr-stereo-and-6dof.md)'s `openxr` this part is not opened, as OpenXR owns the images.

- **Entry.** A `NativeActivity`, so no Java of ours and no `classes.dex` (`hasCode="false"`). The library exports `ANativeActivity_onCreate`, takes the callbacks on Android's thread, and hands them to one game thread through a queue. Things that have only a Java interface, such as hiding the system's bars and audio focus, are calls through JNI to classes of the system. The host gives `openxr` the `JavaVM` and the activity.
- **Lifecycle.** `onNativeWindowDestroyed` waits until the game thread has said that the surface is gone; the device and all on it stay. `gpu_bgpu.Session` gets `detach_surface` and `attach_surface` for this. `onPause` sets `HostFacts.suspended`, stops the clock and the sound, and writes saves. On resume no time has passed for the game.
- **Packs** are stored in the APK without compression. `AAsset_openFileDescriptor64` gives a descriptor, a start and a length for `Pack.open_at`, so there is one reader, as [ADR 0099](0099-one-reader-of-packs.md) says, and no copy of a whole pack in memory. An asset that was compressed has no descriptor, and the host refuses it with `android.pack_compressed`.
- **Saves** go to the app's `internalDataPath`, with the writes of `desktop_io`.
- **Sound** is AAudio, one more device in `audio_baudio_native`, asked for before PulseAudio and ALSA through `dlopen("libaaudio.so")`. When headphones come or go, AAudio ends the stream, and the host opens another.
- **Log.** stderr goes to Android's log through a pipe. A `core.Diagnostic` stays one line of JSON.
- **Facts.** `platform.HostFacts` gets `android: bool`, and `FormFactor` gets `Headset`. They are for games and for Ring 1. Ring 2 and `third_party` cannot ask for them, so there the host passes in what to use, or the library that is there decides.

`HostFacts` crosses two boundaries. This raises `SAUSAGE_API_VERSION` in [sausage_api.h](../../packages/guest/csrc/sausage_api.h) **and** `BACKEND_ABI` in [backend.blood](../../packages/runner_core/src/backend.blood), once, together with ADR 0121's slice 2 if both are in work.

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
2. `aapt2 compile` for the icon; `aapt2 link` against the platform's `android.jar`, with a manifest that the CLI writes.
3. Add `lib/arm64-v8a/*.so` (the game and every library that it needs) and `assets/*.patty` to the APK, **stored, not compressed**.
4. `zipalign -P 16 -f 4`, then `apksigner sign`, and then `zipalign -c -P 16 4`, `apksigner verify` and a look at the alignment of each library's segments.

The manifest has `android.app.lib_name`, `extractNativeLibs="false"`, `versionName` from `[project] version`, `exported`, and the `configChanges` that the host handles by itself. Only a build without `--release` is `debuggable`. An XR target gets more, which ADR 0121 lists.

Without a key in the environment it signs with a debug key, which it makes with `keytool` when there is none, and says that a store will refuse the file. A key's password is never in `sausage.toml`.

`sausage run --target quest` installs with `adb`, starts the app and follows its log. `sausage doctor` looks for the NDK, build tools 35 or later (`zipalign -P`), the platform, `adb` and a JDK, as `apksigner` and `keytool` need one. It accepts `ANDROID_HOME`, `ANDROID_SDK_ROOT` or `ANDROID_NDK_HOME`. It also names the two things that stop a headset under Linux: no permission for the USB device, and a headset that has not allowed this computer.

### Seeing what happens, and allocations

`android_host.Stats` is text and JSON like the browser host's: state of the lifecycle, surface, packs, sound, memory and the phone's or headset's thermal status. A tick of the pump, with events in the queue, has a test with `@budget(max_heap_allocs: 0)`.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | bgpu finds Vulkan and makes an Android surface; every `.Linux` in packages that Android reaches is looked at; `platform = "android"`, APK, signing, `doctor`, `run`; `android_host` with a flat window, lifecycle and log | — | On a Quest 3: starts as a flat app. The window is destroyed and made again ten times, **seen in the log**, and a texture from before the first time is still drawn right. No Vulkan validation errors, and one made on purpose shows in the log. The four checks of the build pass | planned |
| 2 | Packs, saves, options; `render` and `box3d` in `examples/sandbox_android` | 1 | The lit cube falls. A save outlives a forced stop. 150 MB of packs add less than 10 MB of memory when opened. The picture matches the desktop's within 2/255, apart from known rounding | planned |
| 3 | AAudio device, gamepads, `HostFacts`, both ABI numbers | 1 | 10 minutes without an underrun. Sound stops on pause, and comes back after that and after headphones are pulled. An old game library is refused, and a game on SDL runs as before | planned |
| 4 | Release signing, symbols kept beside the APK, entries in `compat/checks.toml` | 2 | A crash on the device becomes a trace with names. A signed release installs over the one before | planned |
| 5 | Phones: touch, rotation, insets, photo export to shared storage, quality by heat and power, `.aab` | 2, and an ADR for touch | Its own ADR sets this | deferred |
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
