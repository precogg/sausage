# ADR 0120: An Android Target (`packages/android_host`, APKs Without Gradle)

- **Date:** 2026-12-31
- **Status:** Proposed
- **Builds on:** [ADR 0074](0074-core-and-optional-modules.md), [ADR 0089](0089-content-packs-vfs-and-streaming.md), [ADR 0099](0099-one-reader-of-packs.md), [ADR 0114](0114-web-stack.md)

## Open questions

1. **Which GPU and physics stack on Android?** Only the pure-Blood one (`gpu_bgpu`, `box3d`, `audio_baudio`), or SDL3 and Jolt too? The first already links for arm64 without any C library of ours, and [ADR 0121](0121-openxr-stereo-and-6dof.md) needs it. The second would mean NDK builds of SDL3 and Jolt, and Java glue for SDL. *(Recommended: pure-Blood only. A game on Jolt needs a `box3d` target for Android, as it does for the web.)*
2. **Which devices first?** Quest 3 and 3S, or phones too? Phones add touch, rotation, insets and many GPU drivers. *(Recommended: Quest first. Phones are slice 5, after touch input has a design of its own.)*

## Context

The game *A Closer Look: Sea Life* asks for Android phones and for Meta Quest 3. Both need the same base: a build, a package, a host and a way to install and debug.

What was tried on 2026-12-31, with Blood 0.0.28 and NDK 29.0.14206865, on Linux:

| Tried | Result |
| --- | --- |
| `blood build … --emit cdylib --target android-arm64` of a small package | An arm64 library for bionic, with its segments aligned to 16 KB |
| The same for `box3d`, `gpu_bgpu` and `render` together, with default flags | 8.3 MB, built in 25 s. It needs only `libc`, `libm` and `libdl` |
| The same with `--emit staticlib` | Not tried: Blood's guide says that Android has none |
| Running any of it on a device | **Not done.** No device was connected |

Other facts from the code:

- [project.blood](../../packages/cli/src/project.blood) accepts `platform = "native"` or `"wasm32"` for a target. The browser build in [build.blood](../../packages/cli/src/build.blood) already makes a `cdylib` and puts packs beside it, which is most of what Android needs.
- `std.os.Os` has `Linux`, `MacOs`, `Windows` and `Wasm`. Android has no name of its own, so code that asks for `.Linux` must not take for granted that there is a desktop: [output.blood](../../packages/audio_baudio_native/src/output.blood) would look for PulseAudio or ALSA, and [storage.blood](../../packages/desktop_io/src/storage.blood) for XDG folders.
- bgpu makes a Vulkan surface from an `ANativeWindow` (`AndroidNdk` in [surface.blood](../../third_party/bgpu/pkg/bgpu-hal/vulkan/surface.blood)). `platform.NativeWindow` and `gpu_bgpu.Session.native` do not pass one on yet.
- baudio has devices for ALSA, PulseAudio, Core Audio and WASAPI, and none for Android.

What the stores ask for: new apps on the Horizon Store must [target Android 14 (API 34) from 2027-01-15](https://developers.meta.com/horizon/blog/meta-quest-apps-android-14-march-1), and may keep `minSdkVersion` 32. Google Play asks for [16 KB pages](https://developer.android.com/guide/practices/page-sizes), for updates too from 2027-02-01.

## Decision

### Host

`packages/android_host` is Ring 2, Optional. It is to Android what [`web_host`](../../packages/web_host/src/session.blood) is to the browser: `Window`, `Input` (gamepads and keys at first), `Host`, `SaveStore`, `OptionStore` and the packs.

- The entry is a **`NativeActivity`**, so there is no Java and no `classes.dex` (`hasCode="false"`). The package exports `ANativeActivity_onCreate`, takes the callbacks on Android's thread, and hands them to one game thread through a queue.
- **Lifecycle.** The window can go and come back while the process lives. On `onNativeWindowDestroyed` the host gives up the surface before it returns, and keeps the device and everything on it. `onPause` sets `HostFacts.suspended`, stops the clock and the sound, and writes saves.
- **Packs** stay uncompressed in the APK and are mapped with `AAsset_getBuffer`. They go through the one reader of [ADR 0099](0099-one-reader-of-packs.md). If a mapped pack cannot be given to it without a copy, slice 2 says so and measures the cost.
- **Saves** go to the app's `internalDataPath`, with the writes of `desktop_io`.
- **Sound** is AAudio, as one more device in `audio_baudio_native`, reached with `dlopen` as the others are.
- **Facts.** `platform.HostFacts` gets `android: bool`, and `FormFactor` gets `Headset`. Code that means a Linux desktop asks the host, not `std.os.target()`.

### Build

```toml
[targets.quest]
package = "quest_app"
platform = "android"

[targets.quest.android]
id = "com.example.game"    # required
version_code = 1              # required, a whole number that grows with each upload
min_sdk = 32                  # default
target_sdk = 34               # default
```

`sausage build --target quest` runs: `blood build --target android-arm64 --emit cdylib`, then `aapt2 link` with a manifest that the CLI writes, then `zipalign -P 16`, then `apksigner`. **No Gradle.** Without a key in the environment it signs with the debug key and says that the store will refuse the file. A key's password is never in `sausage.toml`.

`sausage run --target quest` installs with `adb`, starts the app and follows its log, in which a `core.Diagnostic` stays one line of JSON. `sausage doctor` looks for the NDK, build tools, a platform and `adb`, and accepts `ANDROID_HOME`, `ANDROID_SDK_ROOT` or `ANDROID_NDK_HOME`.

### Developing

The first slices have no hot reload on the device. Work goes on under `sausage dev` on the desktop, through `[targets.quest.dev]` as web games do. Reload on a device is slice 6.

### Invariants

Nothing in Ring 0 or 1 changes but the two facts above. All FFI is in `android_host` and `audio_baudio_native`. The host links into an Android target only, and `sausage check` refuses it elsewhere with `check.target_incompatible`.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `platform = "android"`, APK, signing, `doctor`, `run`; `android_host` with a window, lifecycle and a cleared screen through `gpu_bgpu` | — | On a Quest 3: starts as a flat app, survives ten rounds of pause and resume, and no Vulkan validation errors. `zipalign -c -P 16` passes | planned |
| 2 | Packs, saves, options; `render` and `box3d` in `examples/sandbox_android` | 1 | The lit cube falls. A save outlives a forced stop. The picture matches the desktop's within 2/255, apart from known rounding | planned |
| 3 | AAudio device, gamepads, `HostFacts` | 1 | 10 minutes without an underrun. Sound stops on pause and comes back | planned |
| 4 | Release signing, symbols kept beside the APK, entries in `compat/checks.toml` | 2 | A crash on the device becomes a trace with names. A signed release installs over the one before | planned |
| 5 | Phones: touch, rotation, insets, `.aab` | 2, and an ADR for touch | Its own ADR sets this | deferred |
| 6 | Hot reload on a device over `adb` | 2 | Save to picture in less than 5 s. A bad build rolls back | undecided |

## Alternatives considered

- **SDL3's Android host:** brings touch, keyboard and sensors, but also Java, Gradle in practice, and a second owner of the activity beside OpenXR.
- **Gradle:** what everybody uses, and what plugins expect. We have no Java to build, and it would be the slowest and largest part of the toolchain. If a store SDK needs it one day, the library and packs can go into a Gradle project unchanged.
- **`GameActivity`:** better text input than `NativeActivity`, but needs Java and AndroidX. Revisit it with phones.

## Limits & risks

- **Pre-mortem: it links but does not run.** Blood's runtime on bionic (threads, traps, `dlopen` of Vulkan) has not run on a device here. *Mitigation:* slice 1 is only that, and everything else waits for it.
- **Pre-mortem: code takes Android for a Linux desktop.** *Mitigation:* slice 2 goes through every `std.os.target()` in packages that an Android target reaches.
- **Steam, ENet and voice** do not work on Android under this ADR. `sausage check` refuses them.
- An emulator does not replace a device: the one installed here is x86-64, and Blood names only arm64 for Android.
