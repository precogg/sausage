# ADR 0104: Releases, Versioning, and Toolchain Installation

- **Date:** 2026-12-26
- **Status:** Accepted
- **Accepted:** 2026-12-26, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0004](0004-consumer-dependencies-and-sync.md), [ADR 0008](0008-build-run-dev.md), [ADR 0034](0034-windows-as-built.md), [ADR 0053](0053-scripts-in-bun.md), [ADR 0054](0054-compatibility-matrix.md), [ADR 0074](0074-core-and-optional-modules.md)
- **Amends:** [ADR 0004](0004-consumer-dependencies-and-sync.md), [ADR 0053](0053-scripts-in-bun.md)
- **Extends:** [ADR 0008](0008-build-run-dev.md)
- **Amended by:** [ADR 0111](0111-build-once-tag-last.md) (section 7: build-once candidate workflow, GHCR release containers, tag-last publishing), [ADR 0114](0114-web-stack.md) (packs `third_party/` vendored Blood sources and pre-bundled browser runtime/rendezvous assets into releases)

## Open questions (all answered on 2026-12-26 as recommended)

1. **Public archive hosting (`precogg/sausage`):** *Answered on 2026-12-26 by the user:* `precogg/sausage` goes public before `v0.0.1`, hosting release archives and `SHA256SUMS.txt` on GitHub Releases directly (matching Blood's `anomalyco/blood` layout), while `sausage-engine.org` hosts release manifests and bootstrap scripts.
2. **Publishing `sausage-engine.org` static release files (`stable.json`, `versions/vX.Y.Z.json`, `install.sh`, `install.ps1`):** Automate deployment from `.github/workflows/release.yml` (e.g. Cloudflare Pages / R2 or GitHub Pages behind `sausage-engine.org`), or upload manually per release? *(Recommended: automate publishing from `release.yml` as the final step after re-downloading and verifying the GitHub Release assets, so manifests and archives never drift.)*
3. **Optional native libraries in release archives (`voice` / `libopus`):** Bundle `libopus` (~1 MB) inside every platform's release archive (built via `bun tools/build_deps.ts --with voice`) so `packages/voice_native` ([ADR 0075](0075-voice-comms.md)) works out of the box without CMake/C++, or ship it as a separate downloadable component? *(Recommended: bundle `libopus` in the release archive; ~1 MB is negligible next to SDL3 and Jolt and avoids split-download failures, while `dxc` stays opt-in via `SAUSAGE_DXC` or `<SAUSAGE_DIR>/tools/dxc/`.)*
4. **Linux `glibc` build container baseline:** Build official `linux-x86_64` releases in a pinned Debian 11 (`glibc 2.31`, covers Ubuntu 22.04 `glibc 2.35`, Debian 11/12, and RHEL 9 `glibc 2.34`) or Debian 12 (`glibc 2.36`, excludes Ubuntu 22.04) container with Clang 16+ (note Blood targets `glibc 2.27+` and GitHub's `ubuntu-22.04` image ships Clang 13–15 and is retiring)? *(Recommended: pinned Debian 11 container with Clang 16+, `glibc 2.31` floor, so Ubuntu 22.04 LTS users are supported.)*
5. **Automatic `BLOOD_TOOLCHAIN` passthrough for older Blood pins:** Blood `0.0.24` refuses a checkout pinned to an older Blood version (`"older than the minimum allowed checkout pin ... set BLOOD_TOOLCHAIN=X.Y.Z if you trust this checkout"`). Should `sausage` pass `BLOOD_TOOLCHAIN=<B>` automatically when a project's `workspace.blood` pin matches the running Sausage release's own Blood pin `<B>` (letting side-by-side Sausage versions keep building after a newer Blood becomes default), or refuse and require the user to set `BLOOD_TOOLCHAIN` themselves? *(Recommended: pass `BLOOD_TOOLCHAIN=<B>` automatically for pins matching the installed Sausage release's Blood version, with a leak-prevention marker so nested child processes aren't pinned.)*
6. **PATH modification in `install.sh` and `install.ps1`:** On POSIX, print `export PATH="$HOME/.sausage/bin:$PATH"` without editing dotfiles by default (with opt-in `--modify-path`), matching Blood's `README.md`; on Windows, match Blood's `install.ps1` (add `%LOCALAPPDATA%\Programs\Sausage\bin` to user `PATH` by default unless `-NoPathUpdate` is passed) or require `-ModifyPath` on Windows too? *(Recommended: match Blood on both platforms — print `export PATH` without editing dotfiles on POSIX unless `--modify-path`, and add user `PATH` on Windows unless `-NoPathUpdate`.)*
7. **Bootstrap installer exception to [ADR 0053](0053-scripts-in-bun.md) and `AGENTS.md` Hard Invariant 8:** Grant a narrow exception permitting `tools/install/install.sh` (POSIX `sh`) and `tools/install/install.ps1` (PowerShell) because end users run them before Bun or Blood is installed (recorded in ADR 0053 and `AGENTS.md` in the acceptance commit)? *(Recommended: yes.)*

## Context

### Current state in Sausage

Today Sausage can only be used from a local source checkout:

- **No engine version or `--version` flag:** All 51 `packages/*/package.blood` files carry placeholder `version: "0.1.0"`, there are no Git tags or release workflows, and [packages/cli/src/main.blood](../../packages/cli/src/main.blood) has no `--version` / `-V` flag.
- **Checkout-only engine discovery:** [packages/cli/src/project.blood](../../packages/cli/src/project.blood) accepts only `[engine] path = "..."` in `sausage.toml`. [packages/cli/src/sync.blood](../../packages/cli/src/sync.blood) (`resolve_engine_root`) checks `--engine`, `$SAUSAGE_HOME`, and `[engine] path`, failing with `sync.no_engine_source` otherwise — so even `sausage new hello` fails unless pointed at a checkout.
- **Native build toolchain required on every machine:** Every user must install Bun, CMake, Ninja, and a C/C++ compiler and run `bun tools/build_deps.ts` ([tools/build_deps.ts](../../tools/build_deps.ts)) to compile SDL3, JoltPhysics, ENet, libsodium, and (with `--with voice`) libopus.
- **Complete engine-root footprint today:** Auditing every read from `engine_root` in `packages/cli/src/` ([sync.blood](../../packages/cli/src/sync.blood), [closure.blood](../../packages/cli/src/closure.blood), [scaffold.blood](../../packages/cli/src/scaffold.blood), [assets.blood](../../packages/cli/src/assets.blood), [licenses.blood](../../packages/cli/src/licenses.blood), [build.blood](../../packages/cli/src/build.blood), [modules.blood](../../packages/cli/src/modules.blood), [dev.blood](../../packages/cli/src/dev.blood), [replay.blood](../../packages/cli/src/replay.blood)) shows `sausage` reads seven things from an engine root:
  1. `workspace.blood` (read by `pin_of` for the required Blood `toolchain` version) and `package.lock` (copied by `seed_package_lock` into new games).
  2. `packages/<name>/` (all engine packages except `cli` and `cook`, minus engine `*_tests.blood`), including `packages/core/licenses/`, `packages/render/src/shaders_gen.blood` (read by `engine_formats` in [assets.blood](../../packages/cli/src/assets.blood)), `packages/render/licenses/`, and `packages/runner/font/` (with its OFL notice).
  3. `packages/cli/templates/game/` — copied wholesale by `sausage new` ([scaffold.blood](../../packages/cli/src/scaffold.blood)), **including** the starter's own test files (`app/src/keep_tests.blood`, `sim/src/round_tests.blood`, `tests/src/play_tests.blood`).
  4. `shaders/` (built-in WGSL shaders read by `cook_setup`).
  5. Prebuilt static native libraries, C headers/sources (`stb_vorbis.c`), and third-party license texts for Ring 2 packages (`sdl3`, `audio`, `jolt`, `net`, `voice_native`; `steam` loads Valve's `steam_api` at runtime and has no static archive). Currently `libSDL3.a` (~6.6 MB) plus SDL3's `include/SDL3/` headers (~4.4 MB) are duplicated 3× across `packages/{sdl3,audio,voice_native}/vendor/` (~48 MB total across all 5 packages vs. ~26 MB deduplicated).
  6. Optional DXC path `<engine_root>/.local/dxc/` (fallback when `SAUSAGE_DXC` is unset, [assets.blood](../../packages/cli/src/assets.blood)).
  7. Checkout-assumed remediation advice in [modules.blood](../../packages/cli/src/modules.blood), [build.blood](../../packages/cli/src/build.blood), [licenses.blood](../../packages/cli/src/licenses.blood), [assets.blood](../../packages/cli/src/assets.blood), [packages/cook/src/shader_targets.blood](../../packages/cook/src/shader_targets.blood), and [packages/cli/src/guide_voice.blood](../../packages/cli/src/guide_voice.blood) (telling users to run `bun tools/build_deps.ts` or `bun tools/build_shaders.ts`) and required `cmake` in `sausage doctor` ([main.blood](../../packages/cli/src/main.blood)).
- **Ring 1 and Blood `0.0.24` constraints:** `packages/cli` is Ring 1 (zero `allow_ffi`). Blood `0.0.24` provides `std.sys.Process.self_path()`, `std.sys.Fs.lock()`, `std.sys.Fs.symlink()`, `std.sys.AtomicFile`, `std.sys.Stdio.is_tty()`, `std.sys.Signals`, and `std.sys.spawn_io` inside `std.sys.Host` (`std.sys.exec_replace` requires `std.sys.ProcSys`, outside `Host`). Blood's `UPGRADE.md` warns that `std.crypto`, `pkg/tls`, and `pkg/http/tls` are unaudited and not for production. Blood `0.0.24` refuses `workspace.blood` pins older than itself (`0.0.23` exits 2 with `"set BLOOD_TOOLCHAIN=0.0.23 if you trust this checkout"`) and refuses `blood toolchain use 0.0.23` even when `0.0.23` is installed; setting `BLOOD_TOOLCHAIN=0.0.23` succeeds when `0.0.23` is installed.
- **Existing pre-release legal gate:** [ADR 0074](0074-core-and-optional-modules.md) records the user's decision (2026-12-25) that a lawyer reviews the complete license list before the first public release.

### External precedent & developer pain points

- **Blood ([github.com/anomalyco/blood](https://github.com/anomalyco/blood)):** Installs to `~/.blood/` on POSIX (`default -> toolchains/vX.Y.Z`, `bin/blood -> ../default/blood`, `toolchains/vX.Y.Z/`, `.default.lock`, `.install-X.Y.Z.lock`, `.archive-sha256`, `.source-repo`, `share/migrations/{UPGRADE.md,api-diff.txt}`, `share/skill/`) and `%LOCALAPPDATA%\Programs\Blood\` on Windows (with side-by-side Windows toolchains in `%LOCALAPPDATA%\Blood\toolchains\vX.Y.Z`, [releasing.md](https://github.com/anomalyco/blood/blob/v0.0.24/docs/releasing.md#use-a-release-in-another-repository)); caches live in `~/.cache/blood/`. `blood` self-dispatches to the version pinned by `workspace.blood` (`toolchain: "X.Y.Z"`), prompting interactively if missing and refusing in non-TTY, CI, and coding-agent environments unless `BLOOD_TOOLCHAIN_AUTO=1`. `blood update` is strictly on-demand, fetches `stable.json` (sending only `User-Agent` and `If-None-Match`), downloads from GitHub Releases, requires both SHA-256 digests to match, and inspects archive entries prior to extraction in [install.sh](https://github.com/anomalyco/blood/blob/v0.0.24/tools/install/install.sh).
  - *Sausage adopts:* Blood's directory structure, `toolchain` / `update` verb grammar, archive naming (`sausage-<X.Y.Z>-<target>.<ext>`), env-var model, self-dispatching binary, on-demand updates, dual SHA-256 verification, pre-extraction archive inspection, and `share/{migrations,skill}/` layout — under Sausage's **own** root (`~/.sausage/`), never writing inside `~/.blood/`.
  - *Deliberate differences from Blood:* (1) Sausage adds `sausage toolchain uninstall <ver>`; (2) Sausage does **not** enforce a minimum-pin floor blocking older installed Sausage toolchains (game repos stay on older engine releases side by side); (3) Sausage supports `toolchain install|default|use|uninstall` on Windows from Slice 3 via `default.txt` instead of symlinks; (4) Sausage uses `SAUSAGE_DIR` for the install root because `SAUSAGE_HOME` already means local engine checkout path ([ADR 0004](0004-consumer-dependencies-and-sync.md), `tools/compat.ts`); (5) if Open Question 5 is accepted, `sausage` passes `BLOOD_TOOLCHAIN=<B>` automatically for projects whose `workspace.blood` matches the active Sausage release's Blood pin.
- **Go `GOTOOLCHAIN` ([go.dev/doc/toolchain](https://go.dev/doc/toolchain)):** Go 1.21+ defaults to `GOTOOLCHAIN=auto` and documents `GOTOOLCHAIN=local` to disable surprise network fetches in controlled/offline CI builds (practitioner frustration with unexpected CI downloads is widely discussed in Go issue trackers — thin evidence).
  - *Sausage rejects:* silent auto-downloads in non-interactive runs; follows Blood's prompt-in-TTY / refuse-in-CI-and-agents rule unless `SAUSAGE_TOOLCHAIN_AUTO=1`.
- **Rustup ([rust-lang.github.io/rustup](https://rust-lang.github.io/rustup/)):** Uses per-project pins and avoids requiring Windows Developer Mode by falling back from symlinks when unprivileged accounts cannot create them.
  - *Sausage adopts:* zero symlink requirement on Windows (`default.txt` + copied/rename-aside `bin\sausage.exe`), while keeping one root (`~/.sausage/`) instead of Rustup's two (`~/.rustup` + `~/.cargo`).
- **Godot ([docs.godotengine.org](https://docs.godotengine.org/en/stable/tutorials/export/exporting_projects.html)):** Separates the editor executable from per-version export templates, which third-party managers (`fgvm`, `GodotEnv`) must coordinate separately for headless exports.
  - *Sausage rejects:* split host-build downloads for engine assets/native libs. Each Sausage release archive bundles all Sausage engine sources, shaders, templates, and host native static libraries in one artifact (requiring no CMake, Ninja, C++ compiler, or Bun; Blood's own `.Blood` stdlib packages such as `toml` and `lz4` are still fetched once into Blood's package cache on first build).
- **Unity CLI ([use-unity-cli](https://docs.unity.com/en-us/unity-cli/use-unity-cli), [migrate-hub-cli](https://docs.unity.com/en-us/unity-cli/reference/migrate-hub-cli)):** Documented migration from desktop Hub headless invocation to a standalone CLI with structured output, predictable exit codes, and explicit OS/`glibc` requirements.
  - *Sausage adopts:* standalone CLI, zero login, zero background updates, `--json` and deterministic exit codes everywhere, explicit OS/`glibc` floor.
- **macOS Gatekeeper & Notarization ([developer.apple.com](https://developer.apple.com/documentation/security/notarizing_macos_software_before_distribution)):** Browser downloads receive `com.apple.quarantine` and require Developer ID signing (`--options runtime`) plus notarization (`xcrun notarytool`), while `curl` downloads omit quarantine.
  - *Thin evidence:* macOS builds are not yet proven in [compat/checks.toml](../../compat/checks.toml); this ADR specifies macOS archive naming and paths to match POSIX/Blood and defers Apple signing/notarization until `macos-arm64` joins the release matrix.

## Decision

### Classification & Hard Invariants (`AGENTS.md`)

- **Ring:** **Ring 1** (`packages/cli`, zero `allow_ffi`). Filesystem, locking, symlink, TTY detection, signal-forwarding dispatch, and atomic writes use `std.sys` services in `std.sys.Host`. HTTPS downloads, SHA-256 hashing, and archive inspection/extraction invoke system `curl`, `sha256sum`/`shasum`/`Get-FileHash`, and `tar` (by full path under `%SystemRoot%\System32\` on Windows) via `std.sys.Process` so `packages/cli` never relies on Blood's unaudited `pkg/tls` or `std.crypto` at the installation trust boundary and never enables `allow_ffi`. Release scripts live in `tools/` (Bun TypeScript, [ADR 0053](0053-scripts-in-bun.md)). Only `tools/install/install.sh` and `tools/install/install.ps1` are POSIX `sh` / PowerShell (Open Question 7).
- **Module tier ([ADR 0074](0074-core-and-optional-modules.md)):** **Dev / CLI** (`packages/cli` never links into a game's `app/` binary).
- **Reload tier ([ARCHITECTURE.md](../ARCHITECTURE.md)):** **Outside game hot-reload.** Engine-version mismatches across reloads are actively enforced (`hot.other_engine`, `dev.other_engine`, `sync.dev_running`, §4 below).
- **Hard Invariants:** Zero game-specific concepts; strict Ring 1 isolation; Postel's Law + `core.Diagnostic` (`code`, `path`, `field`, `expected`, `actual`, `did_you_mean`, `fix`); `--json` on every version/toolchain/update verb; ship builds link zero toolchain-management code.

### 1. Versioning & Blood Coupling

- **Pre-1.0 SemVer starting at `0.0.1`:** No backward-compatibility guarantee before `1.0.0` (matching Blood's `0.0.x` cadence).
- **Tag vs. manifest spelling:** Git tags are `vX.Y.Z` (e.g. `v0.0.1`). Manifests (`sausage.toml`, `package.blood`, `stable.json`, `.sausage-version`) and release archive filenames (`sausage-0.0.1-<target>.<ext>`) use bare `X.Y.Z` without `v`, matching Blood (`blood-0.0.24-...`). CLI subcommands (`sausage toolchain install|default|use|uninstall`) accept `vX.Y.Z` shorthand and normalize to `X.Y.Z`; `sausage.toml` rejects a leading `v` with a `core.Diagnostic` fix hint (`version = "0.0.1"`).
- **Single source of truth & post-release bump:** Root `VERSION` file holds `X.Y.Z`. `bun tools/release.ts bump X.Y.Z` updates `VERSION`, `packages/cli/src/version.blood` (`ENGINE_VERSION` and `BLOOD_TOOLCHAIN`), and `version: "X.Y.Z"` in every `packages/*/package.blood`. Immediately after tagging `vX.Y.Z`, `main` bumps `VERSION` to the next unreleased version (`0.0.2`); `bun tools/release.ts check` fails if `VERSION`, `version.blood`, root `workspace.blood` `toolchain`, `package.lock` `.Blood` dependency tags, `packages/core/licenses/blood.txt`, or any `packages/*/package.blood` disagree, OR if Git tag `v<VERSION>` already exists on a different commit (ensuring a post-release checkout never collides with an installed release version).
- **Coupled Blood pin & side-by-side Blood invocation:** Every Sausage release `X.Y.Z` ships its `workspace.blood` pinning one Blood version `B` (e.g. `0.0.24`).
  - `sausage --version` / `-V` reports both: `sausage 0.0.1 (blood 0.0.24)` for an installed release (detected via sibling `.sausage-version`, or on Windows via `<root>\bin\sausage.exe` alongside `<root>\default.txt` and `<root>\toolchains\v<default>\.sausage-version`), or `sausage 0.0.2-dev (blood 0.0.24)` for a source-checkout build. With `--json`, it returns `{"ok":true,"version":"0.0.1","launcher_version":"0.0.1","dev":false,"blood_toolchain":"0.0.24","target":"linux-x86_64","toolchain_root":"...","project_pin":...}`.
  - **Side-by-side Blood passthrough (subject to Open Question 5):** When `blood_command` ([main.blood](../../packages/cli/src/main.blood)) runs in a workspace whose `workspace.blood` pin equals the running Sausage release's `BLOOD_TOOLCHAIN` `<B>` and the caller did not set `BLOOD_TOOLCHAIN`, `sausage` sets both `BLOOD_TOOLCHAIN=<B>` and `SAUSAGE_INJECTED_BLOOD_TOOLCHAIN=<B>` in the child environment. `plain_env()` strips `BLOOD_TOOLCHAIN` (and the marker) whenever `BLOOD_TOOLCHAIN == SAUSAGE_INJECTED_BLOOD_TOOLCHAIN`, so nested `sausage`/`blood` processes spawned inside `blood run` or `blood test` never inherit Sausage's injected pin as a user override.

### 2. Directory Layout & Deduplicated `vendor/`

Sausage owns **`~/.sausage/`** on POSIX and **`%LOCALAPPDATA%\Programs\Sausage\`** on Windows. Sausage **never** writes into `~/.blood/` or `~/.blood/bin/`.

**Install-root discovery:** When `SAUSAGE_DIR` is set, it is the install root. Otherwise, if the resolved `self_path()` is `<root>/toolchains/v<ver>/sausage[.exe]` or `<root>/bin/sausage[.exe]` **and** `<root>/toolchains/` exists (so `/usr/bin/sausage` never treats `/usr` as an install root), `<root>` is the install root — making `install.sh --root /custom/path` work permanently without exporting `SAUSAGE_DIR`. Otherwise it defaults to `~/.sausage` (POSIX) or `%LOCALAPPDATA%\Programs\Sausage` (Windows). If `SAUSAGE_HOME` points at an install root (`toolchains/` + `bin/` instead of `packages/core/package.blood`), fail with a diagnostic suggesting `SAUSAGE_DIR`.

Caches live in **`$XDG_CACHE_HOME/sausage`** (default `~/.cache/sausage/`) on POSIX (mode `0700`; refused with a `chmod go-w` fix hint if group/world-writable, matching Blood `0.0.23`) and **`%LOCALAPPDATA%\sausage\cache\`** on Windows.

```text
POSIX: ~/.sausage/                           Windows: %LOCALAPPDATA%\Programs\Sausage\
├── default -> toolchains/v0.0.1             ├── default.txt          ("0.0.1")
├── .default.lock.d/       (portable lock)   ├── .default.lock.d\     (portable lock)
├── bin/                                     ├── bin\
│   └── sausage -> ../default/sausage        │   └── sausage.exe      (self-dispatching CLI)
└── toolchains/                              └── toolchains\
    ├── .install-0.0.1.lock.d/                   ├── .install-0.0.1.lock.d\
    └── v0.0.1/                                  └── v0.0.1\
        ├── sausage                                  ├── sausage.exe
        ├── .sausage-version   ("0.0.1")             ├── .sausage-version
        ├── .archive-sha256    (mode 0600)           ├── .archive-sha256
        ├── .source-repo       (mode 0600)           ├── .source-repo
        ├── workspace.blood    (Blood pin)           ├── workspace.blood
        ├── package.lock                             ├── package.lock
        ├── LICENSE-MIT                              ├── LICENSE-MIT
        ├── LICENSE-APACHE                           ├── LICENSE-APACHE
        ├── THIRD_PARTY_NOTICES.md                   ├── THIRD_PARTY_NOTICES.md
        ├── packages/          (Ring 0/1/2 + core/licenses + render/licenses + runner/font;
        │                       cli/templates/game/** copied wholesale WITH its tests;
        │                       engine *_tests.blood excluded)
        ├── vendor/            (deduplicated files + packages.json; zero symlinks in archive)
        ├── shaders/           (built-in WGSL shaders)
        └── share/
            ├── migrations/
            │   └── UPGRADE.md
            └── skill/         (SKILL.md, .version, guide exports)
```

**Canonical deduplicated `vendor/packages.json` (`schema_version: 1`):**
To eliminate ~22 MB of duplicated `libSDL3.a` + `include/SDL3/` files across `sdl3`, `audio`, and `voice_native` without symlinks or hardlinks in archives, `tools/release.ts` stores each unique native file once under `<toolchain>/vendor/files/` (collision-checked during packaging) and writes `<toolchain>/vendor/packages.json`:

```json
{
  "schema_version": 1,
  "packages": {
    "audio": [
      { "src": "files/lib/libSDL3.a", "dst": "lib/libSDL3.a" },
      { "src": "files/include/SDL3/SDL.h", "dst": "include/SDL3/SDL.h" },
      { "src": "files/include/stb_vorbis.c", "dst": "include/stb_vorbis.c" },
      { "src": "files/licenses/SDL3.txt", "dst": "licenses/SDL3.txt" },
      { "src": "files/licenses/stb_vorbis.txt", "dst": "licenses/stb_vorbis.txt" }
    ]
  }
}
```

- Every `src` and `dst` must satisfy the same portable relative-path grammar as archive entries (§6: normalized relative POSIX path, no `..`, no leading `/`, no drive letters or Windows reserved names, no case-insensitive duplicate `dst` within a package).
- Before modifying `.sausage/packages/<name>/vendor/`, [packages/cli/src/sync.blood](../../packages/cli/src/sync.blood) validates that every mapped `src` file exists under `<engine_root>/vendor/` (not merely that `lib/` exists), failing cleanly with `build.missing_archives` if the installed toolchain is damaged.
- When `<engine_root>/packages/<name>/vendor/` exists (source checkouts), `link_vendor` uses it as today; otherwise it reconciles `.sausage/packages/<name>/vendor/` **exactly** from `vendor/packages.json` (removing stale files and empty subdirectories on both POSIX symlinks and Windows copies, fixing `copy_vendor` stale-file retention when switching releases or layouts).
- **Source-aware remediation & DXC:** `missing_archive` ([build.blood](../../packages/cli/src/build.blood)), `licenses_of` ([licenses.blood](../../packages/cli/src/licenses.blood)), `builds` ([modules.blood](../../packages/cli/src/modules.blood)), `driver_without_code` ([assets.blood](../../packages/cli/src/assets.blood)), [packages/cook/src/shader_targets.blood](../../packages/cook/src/shader_targets.blood), and [packages/cli/src/guide_voice.blood](../../packages/cli/src/guide_voice.blood) branch advice on installed toolchain vs. source checkout (recommending `sausage toolchain install <ver> --force` instead of `bun tools/build_deps.ts` for damaged releases, and noting `voice` ships prebuilt in release archives). `find_dxc` checks `SAUSAGE_DXC`, then `<SAUSAGE_DIR>/tools/dxc/`, then `<engine_root>/.local/dxc/`.

### 3. Project Manifest (`sausage.toml`) & `sausage new`

Extend `[engine]` in [packages/cli/src/project.blood](../../packages/cli/src/project.blood) to accept either `version` or `path` (amending [ADR 0004](0004-consumer-dependencies-and-sync.md)'s Git-URL pinning clause in the acceptance commit):

```toml
# Standard game repo (pinned release):
[engine]
version = "0.0.1"

# Local engine co-development / in-repo games (e.g. games/ragball, examples/*):
[engine]
path = "../sausage"
```

- **Mutually exclusive:** Setting both `version` and `path` fails with `project.engine_both` (`fix`: keep one; use `--engine <path>` or `SAUSAGE_HOME` for temporary local overrides).
- **Unpinned project:** Omitting `[engine]` (or both keys) uses the default installed toolchain (or checkout root when run from a checkout binary) and emits a `sync.unpinned_engine` warning during `sausage sync`.
- **`sausage new <target>` ([scaffold.blood](../../packages/cli/src/scaffold.blood)):**
  - From an **installed toolchain** (no `--engine`, no `SAUSAGE_HOME`): writes `[engine] version = "<ENGINE_VERSION>"` in `sausage.toml` and `toolchain: "<BLOOD_TOOLCHAIN>"` in `workspace.blood`.
  - With `--engine <path>`, `SAUSAGE_HOME`, or from a **source checkout** (`build/sausage`): writes `[engine] path = "<relative-or-abs-path>"` as today.
- **`sausage.lock`:** Stays strictly the staged package list (`packages = [...]`), avoiding spurious diffs when engine versions match (it still updates if a different engine changes the package closure).

### 4. Forward-Compatible Dispatch, Verb Classes & Hot-Reload Enforcement

#### Tolerant pre-dispatch reader & raw forwarding

Before full verb parsing or `load_project`, `sausage` uses a small, stable pre-dispatch scanner (`peek_engine_pin`) that reads **only** `[engine] version` and `[engine] path` from `sausage.toml` — ignoring unknown tables, unknown keys, and `[dev.commands]` entries!

- An older default CLI therefore never rejects a newer project's `sausage.toml` keys, a newly added verb/flag, or a `VERBS` collision before dispatching to the project's pinned version.
- When dispatching to another toolchain executable, the parent keeps the **original `cwd`** and forwards the **raw `argv` unchanged** (including `x -- ...`, relative paths, and unknown flags), letting the target CLI perform full argument and manifest validation.
- `dev --stop`, `doctor`, and `--version` also use `peek_engine_pin`, so they never fail on unfamiliar manifest keys or `VERBS` collisions.

#### Verb classes (explicit across all 27 verbs, adding `toolchain` and `update` to `VERBS` in [command.blood](../../packages/cli/src/command.blood))

1. **Always non-dispatching (run in the invoked binary):** `toolchain`, `update`, `--version` / `-V`, `doctor`, and `dev --stop`. They never fail because the current directory's `sausage.toml` pins an uninstalled release.
2. **Best-effort pin-dispatching (docs & format tools):** `guide`, `help`, `font`, `tape` (except `tape video`), and `pack` (except `pack plan`). When invoked inside a pinned project whose pinned version is **already installed**, they dispatch to that version (so `sausage guide` documents the project's engine and `pack`/`font`/`tape` match its format). If the pinned version is **not** installed, they run in the invoked binary and print a one-line note on stderr naming the uninstalled pin.
3. **Operand-scoped verbs:**
   - `new <target>`: never inherits an unrelated enclosing `sausage.toml`; resolves from `--engine` > `SAUSAGE_HOME` > `SAUSAGE_TOOLCHAIN` > own/default root.
   - `sync [DIR]`: resolves `project_dir` from explicit `DIR` (defaulting to walking up from cwd) **before** dispatch, so `sausage sync ../other-game` uses `../other-game/sausage.toml`, not cwd's.
4. **Project-scoped verbs (and any unrecognized future verb):** `check`, `test`, `cook`, `edit`, `pack plan`, `build`, `run`, `dev` (except `--stop`), `editor`, `loop`, `ask`, `look`, `dvr`, `tape video`, `perf`, `audio`, `x`, `request`, `pad`, `host`, plus any unknown verb inside a pinned project. Walk up from cwd to the nearest `sausage.toml` to resolve `project_dir` once; once in the target CLI, normalize user-supplied relative file paths (`-o`, `edit look OUT.png`, etc.) against original cwd and run both `maybe_auto_sync` and the verb against `project_dir`.

#### Precedence table (both `executable` and `engine_root` defined for every row)

| Priority | Trigger | `executable` | `engine_root` |
|---|---|---|---|
| 1 | `--engine <path>` or `SAUSAGE_HOME=<path>` | Invoked binary (no dispatch) | `<path>` (validated by identity guard below) |
| 2 | `SAUSAGE_TOOLCHAIN=local` | Invoked binary (no dispatch) | `[engine] path` if set; else own toolchain dir, else own checkout root, else (Windows `bin\sausage.exe`) `default.txt`'s toolchain dir |
| 3 | `SAUSAGE_TOOLCHAIN=<X.Y.Z>` | `<root>/toolchains/v<X.Y.Z>/sausage[.exe]` | `<root>/toolchains/v<X.Y.Z>` |
| 4a | `project_dir/sausage.toml` has `[engine] path` | Invoked binary (no dispatch) | Resolved `[engine] path` (validated by identity guard below) |
| 4b | `project_dir/sausage.toml` has `[engine] version = "X.Y.Z"` | `<root>/toolchains/v<X.Y.Z>/sausage[.exe]` | `<root>/toolchains/v<X.Y.Z>` |
| 5 | No pin (or `new`) | If invoked from `<root>\bin\sausage.exe` on Windows, `<root>\toolchains\v<default>\sausage.exe`; else invoked binary | (a) Own toolchain dir (`.sausage-version` beside exe), else (b) own source checkout (`<repo>/packages/core/package.blood` above exe), else (c) `<root>/toolchains/v<default>` |

- **Engine identity guard (every non-dispatching root):** For every non-dispatching `engine_root` (Rows 1, 2, 4a), read `.sausage-version` (installed toolchain) or `VERSION` (source checkout). Fail with `toolchain.version_mismatch` if: (a) neither file exists (e.g. a pre-Slice-1 checkout), (b) the root's version differs from the running CLI's `ENGINE_VERSION`, or (c) an installed release binary (`dev == false`) is pointed at a source checkout (has `VERSION` without `.sausage-version`). The diagnostic names `<engine_root>/build/sausage` (`fix: build and run <engine_root>/build/sausage, or run 'blood build packages/cli -o build/sausage' in <engine_root>`).
- **Loop guard & signal forwarding:** Compare canonicalized target `executable` against `std.sys.Fs.resolve(std.sys.Process.self_path()?)`: if equal, run in-process (no dispatch env var needed). When spawning a different toolchain binary, use a dedicated dispatch wrapper modeled on `run_tool` ([command.blood](../../packages/cli/src/command.blood)) with a toolchain-specific spawn-failure diagnostic (never `command.blood`'s `"delete that file"`). On POSIX, `SIGTERM`/`SIGHUP` (and non-TTY `SIGINT`) are forwarded to the child while TTY `Ctrl-C` reaches the foreground process group directly; on Windows, `Ctrl-C` is delivered to the console process group (`SIGTERM` has no native Windows equivalent).
- **Missing pinned version behavior (no silent CI/agent downloads):**
  - If `SAUSAGE_OFFLINE=1`, `--offline`, or `SAUSAGE_TOOLCHAIN_AUTO=0`: fail (exit `3`, code `toolchain.not_installed`, `fix: "run 'sausage toolchain install <X.Y.Z>'"`).
  - Else if `SAUSAGE_TOOLCHAIN_AUTO=1`: install `<X.Y.Z>`, then dispatch.
  - Else if `std.sys.Stdio.is_tty(0)` and `std.sys.Stdio.is_tty(2)` **and** no CI/agent env var is set (`CI`, `GITHUB_ACTIONS`, `GITLAB_CI`, `BUILDKITE`, `JENKINS_URL`, `CLAUDECODE`, `CODEX_CI`, `CODEX_SANDBOX`, `CODEX_THREAD_ID`, `CURSOR_AGENT`, `ANTIGRAVITY_AGENT`, `GEMINI_CLI`, `AMP_CURRENT_THREAD_ID`, `OPENCODE`, `OPENCODE_SESSION_ID`, `AGENT`): prompt on stderr (`Sausage <X.Y.Z> is required by sausage.toml. Install now? [y/N]`); install on `y`/`yes`, else exit `3`.
  - Else (non-TTY, CI, or coding agent): fail (exit `3`, code `toolchain.not_installed`, `fix: "run 'sausage toolchain install <X.Y.Z>' (or set SAUSAGE_TOOLCHAIN_AUTO=1)"`).
- **Enforced `sausage dev` restart boundary & project staging lock:**
  - Define canonical **engine identity** as `{ version, kind: "toolchain" | "checkout", root: <canonical_path> }`.
  - Add a project staging lock (`.sausage/sync.lock` via `std.sys.Fs.lock`) serializing all full syncs, `only_new` syncs, and `dev` startup staging, and persist `.sausage/staged-engine.json` atomically after each sync.
  - Each live `sausage dev` session holds an OS file lock on `.sausage/dev/sessions/<pid>.lock` recording its startup engine identity (separate from the existing single-PID request lock file that `dev --stop` parses with `parse_u64`). Multiple concurrent `sausage dev` sessions are all protected until their locks close on exit/crash.
  - `sync` holds `.sausage/sync.lock` and checks all locked files in `.sausage/dev/sessions/`; if any live session's engine identity differs from the incoming engine, full sync fails with `sync.dev_running` (`fix: stop running sausage dev sessions first`).
  - Generated dev glue ([glue.blood](../../packages/cli/src/glue.blood)) exports `sausage_game_engine` read from verified `.sausage/staged-engine.json` (not the CLI's own constant), and `dev.blood` revalidates `.sausage/staged-engine.json` and `peek_engine_pin` before every reload build, refusing mismatches with `dev.other_engine` / `hot.other_engine` (`fix: restart sausage dev`).

### 5. CLI Surface, Blood Migration & Offline Propagation

| Command | Behavior |
|---|---|
| `sausage --version` / `-V` | Print invoked Sausage version (resolving active default on Windows `bin\sausage.exe`), Blood pin, and any enclosing project pin (`--json` supported). |
| `sausage toolchain install <ver> [--force] [--offline]` | Download, verify, and atomically install `v<ver>` (`--offline` exits `2`; `--json` supported). Prints a note that the first game build needs network access for Blood's package cache (`toml`, `lz4`) if cold, and checks required Blood `<B>`: prints Blood's installer if `blood` is missing, `blood toolchain install <B>` on POSIX, or Blood's [versioned Windows install](https://github.com/anomalyco/blood/blob/v0.0.24/docs/releasing.md#use-a-release-in-another-repository) (`%LOCALAPPDATA%\Blood\toolchains\v<B>`) on Windows — never modifies `~/.blood/`. |
| `sausage toolchain list` | List installed versions (`*` marks active, `(default)` marks default; `--json` supported). |
| `sausage toolchain default <ver>` | Switch default to installed `<ver>` under `.default.lock.d` (atomic symlink swap on POSIX; `default.txt` + copy-then-rename `bin\sausage.exe` on Windows). |
| `sausage toolchain use <ver> [--replace-path]` | Comment-preserving edit setting `[engine] version = "<ver>"` in `sausage.toml`. Refuses if `[engine] path` is set unless `--replace-path` is passed. Checks **both** Blood compiler pin and `.Blood` dependency entries in `package.lock` (catching new deps even when the Blood version is unchanged): prints distinct instructions for first install, upgrade (`blood toolchain install <B>`, `blood toolchain use <B>`, `sausage sync`, `blood pkg update`), and downgrade under a newer default Blood (`~/.blood/toolchains/v<B>/blood toolchain use <B>` or editing `workspace.blood`, `sausage sync`, `BLOOD_TOOLCHAIN=<B> blood pkg update`, plus Windows versioned-slot instructions). |
| `sausage toolchain uninstall <ver>` | Remove `<root>/toolchains/v<ver>/`. Refuses to remove the current default (switch default first so `bin/sausage` never dangles). On Windows, refuses if `v<ver>\sausage.exe` is running. |
| `sausage update [--check] [--offline]` | On-demand check against `SAUSAGE_RELEASE_URL` (`https://sausage-engine.org/release/stable.json`). `--check` exits `0` (current or newer), `1` (update available), or `2` (error/offline). Without `--check`: refuses to downgrade if current default is already newer than `stable.json`; otherwise downloads/installs latest (acquiring `.default.lock.d` only for the commit, not during download), prints `share/migrations/UPGRADE.md` path and any Blood upgrade steps, and **never** edits `sausage.toml`. |
| `sausage doctor` | Reports Sausage version, project pin (if any), required vs. active Blood version, `curl`/`tar` (optional for offline builds, required for `toolchain install`/`update`), and marks `cmake` required **only** inside an engine source checkout (optional for installed game devs). |

**Environment variables:** `SAUSAGE_DIR` (install root), `SAUSAGE_HOME` (engine source checkout path), `SAUSAGE_TOOLCHAIN` (`X.Y.Z` or `local`), `SAUSAGE_TOOLCHAIN_AUTO` (`1`/`0`), `SAUSAGE_OFFLINE` (`1`), `SAUSAGE_RELEASE_URL` (override `stable.json` URL), `SAUSAGE_TOOLCHAIN_REPO` (override archive GitHub repo `owner/repo`).

**Offline propagation:** When `SAUSAGE_OFFLINE=1` or `--offline` is active, `sausage` refuses all its own network calls **and** passes `BLOOD_OFFLINE=1` to all managed Blood subprocesses (`blood_command`) plus `--offline` to `blood pkg fetch` ([licenses.blood](../../packages/cli/src/licenses.blood)). Arbitrary user game code/tests are outside this scope.

### 6. Hosting, Manifest Schema, Trust Boundary & Atomic Transactions

- **Literal URL layout:**
  - **Default (public `precogg/sausage` + `sausage-engine.org`):**
    - Policy & latest manifest: `https://sausage-engine.org/release/stable.json`
    - Immutable per-version manifest: `https://sausage-engine.org/release/versions/v<ver>.json`
    - Archive: `https://github.com/precogg/sausage/releases/download/v<ver>/sausage-<ver>-<target>.<ext>`
    - Checksums: `https://github.com/precogg/sausage/releases/download/v<ver>/SHA256SUMS.txt`
    - Bootstrap scripts: `https://sausage-engine.org/install.sh` and `https://sausage-engine.org/install.ps1`
  - **Repo override (`SAUSAGE_TOOLCHAIN_REPO=owner/repo`):** Replaces `precogg/sausage` in archive and `SHA256SUMS.txt` URLs (`https://github.com/<owner>/<repo>/releases/download/v<ver>/...`).
  - **Manifest override (`SAUSAGE_RELEASE_URL=<base>/stable.json`):** Reads `<base>/stable.json` and `<base>/versions/v<ver>.json`. If `SAUSAGE_TOOLCHAIN_REPO` is also set, archives/checksums come from that repo; if unset, single-origin mirror layout uses `<base>/v<ver>/sausage-<ver>-<target>.<ext>` and `<base>/v<ver>/SHA256SUMS.txt` (single-origin mirrors do not provide independent-host dual verification).
- **Archive targets & extensions:** `linux-x86_64` (`.tar.gz`), `windows-x86_64` (`.zip`); `macos-arm64` (`.tar.gz`) and `linux-arm64` (`.tar.gz`) added once proven in [compat/checks.toml](../../compat/checks.toml).
- **Manifest schema (`schema_version: 1`, no `"repo"` field):**

```json
{
  "schema_version": 1,
  "sequence": 1,
  "version": "0.0.1",
  "blood_toolchain": "0.0.24",
  "tag": "v0.0.1",
  "released_at": "2026-12-27T00:00:00Z",
  "notes_url": "https://github.com/precogg/sausage/releases/tag/v0.0.1",
  "revoked_versions": [],
  "targets": {
    "linux-x86_64": {
      "file": "sausage-0.0.1-linux-x86_64.tar.gz",
      "sha256": "<64-lowercase-hex>",
      "size": 24117248
    }
  }
}
```

#### Verification matrix (fail-closed, live revocation & monotonic sequence)

| Flow | Metadata fetched | Required checks | Failure policy |
|---|---|---|---|
| `sausage update` | `stable.json` + `SHA256SUMS.txt` | Enforce `sequence >= cached_sequence` (stored in cache dir); reject if `version` in `revoked_versions`; require `tag == "v"+version`, `file == expected`, byte length `== size`, and archive SHA-256 matching **both** `stable.json` and `SHA256SUMS.txt` | Fail closed on missing, unreachable, malformed, duplicate, regressed-sequence, revoked, or conflicting entries |
| `sausage toolchain install <ver>` (explicit, historical, or auto-install) | `stable.json` (live policy) + `versions/v<ver>.json` + `SHA256SUMS.txt` | Enforce `stable.sequence >= cached_sequence`; reject if `<ver>` is in `stable.revoked_versions`; require exact version/tag/file/size match and archive SHA-256 matching **both** `versions/v<ver>.json` and `SHA256SUMS.txt` | Fail closed (already-installed offline versions still run, printing a warning if cached `stable.json` revokes them) |
| `install.sh` / `install.ps1` | Same (`stable.json`, plus `versions/v<ver>.json` when `--version`/`-Version` is given) + `SHA256SUMS.txt` (or `--archive` + `--checksums` for local testing) | Same revocation, sequence, size, and dual SHA-256 checks | Fail closed; delete staging temp dir |

*Shared-publisher trust boundary:* Because one GitHub Actions workflow publishes both GitHub Releases and `sausage-engine.org`, dual digests guard against single-host tampering, partial uploads, CDN drift, and truncation, not compromise of the CI publisher itself; offline/Sigstore signing is a future hardening step.

#### Transport, hashing, pre-extraction validation & atomic filesystem transactions

1. **HTTPS transport via system `curl`:** Invoke `curl` (full path `%SystemRoot%\System32\curl.exe` on Windows) with `-q` as the **first** argument (ignore `~/.curlrc`), `--proto =https --proto-redir =https --tlsv1.2 -L --max-redirs 5 --connect-timeout 15 --max-time 600 --retry 3 --retry-delay 2 -sS -w '\n%{http_code}'`. Check HTTP status explicitly (`200` ok; `304` accepted **only** when a valid cached representation matching the ETag exists locally; all other codes fail). Note `curl --proto-redir =https` restricts redirects to HTTPS (covering GitHub's asset CDN redirects and any future domain 301), while the dual-verified SHA-256 digest authenticates the payload. Enforce bounded transfer sizes independently of `--max-filesize` (Debian 11/12 curl < 8.4 cannot enforce `--max-filesize` on chunked transfers): cap metadata files at 1 MiB, verify downloaded archive byte length `== manifest.size` before hashing, and abort/unlink oversized files. Test-only local transport uses an injected transport layer in test builds (never enabled in release binaries). Only `User-Agent: sausage/<ver> (<target>)` and `If-None-Match` are sent.
2. **Digest verification via system tools:** `packages/cli` computes archive SHA-256 via `sha256sum` (Linux), `shasum -a 256` (macOS), or `%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe` `Get-FileHash -Algorithm SHA256` (Windows) via `std.sys.Process` — avoiding Blood's unaudited `std.crypto` at the security boundary.
3. **Pre-extraction & post-extraction archive validation (identical in `packages/cli`, `install.sh`, and `install.ps1`):** Release archives use restricted USTAR/PAX `.tar.gz` (POSIX) and standard `.zip` (Windows) whose members obey a strict portable filename grammar (printable ASCII, `/` separators, no leading `/`, no `..`, no Windows drive letters or reserved device names `CON`/`PRN`/`AUX`/`NUL`/`COM1-9`/`LPT1-9`, no trailing dots/spaces). Before extracting any bytes, inspect every member (`tar -tzvf` / `tar -tvf` with defensive parsing on POSIX; `[System.IO.Compression.ZipFile]::OpenRead` on Windows, extracting via `%SystemRoot%\System32\tar.exe` by full path or `ZipFile` so Git for Windows' GNU `tar` is never picked): permit **regular files and directories only**, reject symlinks, hardlinks, device nodes, FIFOs, setuid/setgid modes, case-insensitive duplicate destinations, > 20,000 entries, or > 512 MiB total uncompressed bytes. Extract into private `toolchains/.staging-<ver>-<pid>/` (`0700`), then run a post-extraction tree walk verifying `.sausage-version == <ver>`, `sausage[.exe]` presence, and zero symlinks or out-of-tree paths, and write `.archive-sha256` + `.source-repo` (`0600`).
4. **Portable locks, ordering & crash-safe atomic transactions (shared by CLI and bootstrap installers):** Use atomic `mkdir` lock directories (`.default.lock.d` and `.install-<ver>.lock.d` with owner PID file + stale-PID recovery) so POSIX `sh`, PowerShell, and Blood `std.sys.Fs` coordinate on the exact same locks. Whenever both locks are needed, **always** acquire `.default.lock.d` **before** checking default membership or acquiring `.install-<ver>.lock.d`; never hold `.default.lock.d` during network downloads, and never clean up another version's staging/trash folders.
   - **First install:** Download & stage outside `.default.lock.d`; acquire `.install-<ver>.lock.d`, recover any `.trash-<ver>-*` if `v<ver>` is missing, commit via single atomic rename `.staging-<ver>-<pid>/` → `toolchains/v<ver>/`, then clean only `.staging-<ver>-*`.
   - **Forced reinstall (`--force`):** Acquire `.default.lock.d`, then `.install-<ver>.lock.d`. On Windows, refuse if `toolchains/v<ver>/sausage.exe` is running. Rename `toolchains/v<ver>/` → `toolchains/.trash-<ver>-<pid>/`, rename staging → `toolchains/v<ver>/`; on rename failure roll back `.trash` → `toolchains/v<ver>/`; delete `.trash` **only after** the second rename succeeds. If a crash happens between the two renames, any next `sausage` run (or `install.sh` / `install.ps1`) restores `.trash-<ver>-*` when `v<ver>` is missing before deleting anything.
   - **Default switch:** Acquire `.default.lock.d`; verify `toolchains/v<ver>/.sausage-version` exists. On POSIX: create temp symlink `.default.<pid> -> toolchains/v<ver>` and atomically rename over `default`. On Windows: (1) copy `toolchains\v<ver>\sausage.exe` to `bin\sausage.<pid>.next` **first** and flush (leaving existing `bin\sausage.exe` intact throughout the copy); (2) write `default.txt` via `AtomicFile`; (3) rename `bin\sausage.exe` → `bin\sausage.<pid>.old`, then rename `bin\sausage.<pid>.next` → `bin\sausage.exe` (rolling back `.old` → `bin\sausage.exe` on error; sweeping stale `bin\sausage.*.old` on startup).
   - **Uninstall:** Acquire `.default.lock.d` then `.install-<ver>.lock.d`; refuse if `<ver>` is the current default (or running on Windows); rename `toolchains/v<ver>/` → `.trash-<ver>-<pid>/`, then delete `.trash`.

### 7. Bootstrap Installers, Packaging & Pre-Release Gate

- **Bootstrap installer flags (Blood-aligned):** Both `tools/install/install.sh` and `tools/install/install.ps1` accept `--version` / `-Version`, `--root` / `-Root` (alias `--dir` / `-Dir`), `--no-default` / `-NoDefault` (installing an explicit older version preserves an existing default unless none exists), `--archive` / `-Archive`, `--checksums` / `-Checksums` (for local offline testing), and `--modify-path` / `-NoPathUpdate` (per Open Question 6). Both share the exact lock directories, dual-digest checks, and atomic transactions above.
- **POSIX (`tools/install/install.sh`, fail-closed):**
  ```sh
  tmp=$(mktemp -d) &&
    curl -q --proto '=https' --tlsv1.2 -fsSL https://sausage-engine.org/install.sh -o "$tmp/install.sh" &&
    sh "$tmp/install.sh" &&
    rm -rf "$tmp" &&
    export PATH="$HOME/.sausage/bin:$PATH"
  ```
- **Windows (`tools/install/install.ps1`, PowerShell 5.1+ / 7+, fail-closed):**
  ```powershell
  $ErrorActionPreference = 'Stop'
  $p = Join-Path $env:TEMP "sausage-install-$PID.ps1"
  try {
    Invoke-WebRequest -UseBasicParsing https://sausage-engine.org/install.ps1 -OutFile $p
    & "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" -ExecutionPolicy Bypass -File $p
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
  } finally { Remove-Item -Force -ErrorAction SilentlyContinue $p }
  ```
- **Release packager (`tools/release.ts`, Bun TypeScript):**
  - `bump <X.Y.Z>` / `check`: keeps `VERSION`, `packages/cli/src/version.blood`, `packages/*/package.blood`, `workspace.blood`, `package.lock`, and `packages/core/licenses/blood.txt` aligned, and verifies tag `v<VERSION>` does not exist on another commit.
  - `package [--target T] [--out DIR]`: requires native deps built (`bun tools/build_deps.ts --with voice` when bundling Opus), builds `packages/cli` (`--release`), builds deduplicated `vendor/files/` + `vendor/packages.json`, copies `packages/` (excluding engine `*_tests.blood`) + complete `packages/cli/templates/game/**` (preserving all starter tests) + `shaders/` + `LICENSE-MIT`, `LICENSE-APACHE`, `THIRD_PARTY_NOTICES.md` + `share/migrations/UPGRADE.md` + `share/skill/`, and writes deterministic archives (`mtime=0` for `.tar.gz`, `1980-01-01T00:00:00Z` for `.zip`).
  - `verify <archive>`: creates an isolated `SAUSAGE_DIR` with the real production layout (`toolchains/v<ver>/`, `default`/`default.txt`, `bin/sausage[.exe]`), clears `SAUSAGE_HOME`/`SAUSAGE_TOOLCHAIN`, runs every command through `<isolated>/bin/sausage`:
    1. Asserts `--version --json`, `sync --json` (`engine_root`), and staged `vendor/` targets all point inside the isolated archive.
    2. Runs `sausage new smoke`, compares its file list against a source checkout's `sausage new` (verifying all starter tests survived), enters `smoke/`, pre-warms Blood's package cache (`blood pkg fetch`) before enabling `SAUSAGE_OFFLINE=1` + `SAUSAGE_TOOLCHAIN_AUTO=0`, and runs `sausage check`, `sausage test`, `sausage pack plan`, and `sausage build --release`.
    3. Verifies a fixture game exercising Jolt, `net`, `voice_native`, `packages/runner/font/` (with OFL notice), `sausage loop run` ([replay.blood](../../packages/cli/src/replay.blood)), and a headless `sausage dev` reload cycle.
    4. On Linux, checks shipped `.a` undefined symbols against the target `glibc` floor (rejecting `__isoc23_*` / `_dl_find_object` when targeting `glibc 2.31`) and links + launches the built smoke binary inside a clean container at the documented `glibc` floor.
- **Linux build environment:** Pinned Debian 11 (`glibc 2.31`, Open Question 4) container with Clang 16+ and explicit SDL3 build headers (`libx11-dev`, `libxext-dev`, `libxrandr-dev`, `libxcursor-dev`, `libxi-dev`, `libxfixes-dev`, `libxkbcommon-dev`, `libwayland-dev`, `wayland-protocols`, `libegl-dev`, `libdrm-dev`, `libgbm-dev`, `libasound2-dev`, `libpulse-dev`, `libdbus-1-dev`, `libudev-dev`, `pkg-config`).
- **GitHub Actions (`.github/workflows/release.yml`) & Pre-Release Gates:**
  - ~~Triggers on `v*` tags (asserting `tag == "v" + VERSION`) and `workflow_dispatch` dry-runs.~~ *(Amended by [ADR 0111](0111-build-once-tag-last.md): `release.yml` builds candidates via `workflow_dispatch`; `publish.yml` verifies candidate artifacts and creates tag `vX.Y.Z` last after draft verification.)*
  - Serializes `stable.json` publication with `concurrency: { group: release-stable, cancel-in-progress: false }`; under the publish step, re-reads current `stable.json`, allocates `sequence = current.sequence + 1`, and advances `stable.json`'s `version` only when the new SemVer is strictly greater than `current.version` (always publishing immutable `versions/v<ver>.json`).
  - **Pre-release verification:** Runs the `AGENTS.md` full verification suite before publishing (non-GPU checks + Mesa `lavapipe` software Vulkan on Linux runners, or verifying recorded `bun tools/compat.ts` receipts for the tagged commit on hardware platforms before flipping the GitHub Release from draft to published).
  - Uploads immutable release assets and `SHA256SUMS.txt` first, performs an anonymous unauthenticated download check verifying their SHA-256 matches, and publishes `versions/v<ver>.json` then `stable.json` last.
  - **Pre-publication legal gate ([ADR 0074](0074-core-and-optional-modules.md)):** Dry-run packaging and internal testing may run immediately, but **first public publication** (and flipping `precogg/sausage` public) is gated on the user's already-decided lawyer review covering the full license/notice set — explicitly including standalone redistribution of static native archives (Linux `libstdc++.a`/`libgcc_eh.a` under the GCC Runtime Library Exception, SDL3, Jolt, ENet, libsodium, stb_vorbis, libopus, the runner font OFL notice, and the CLI's own Blood notices).

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | Version source of truth (`VERSION`, `packages/cli/src/version.blood`, align `packages/*/package.blood` to `0.0.1`), `sausage --version` / `-V` (`--json`), `VERBS`/`help`/`guide` updates, and `bun tools/release.ts bump\|check` | User accepts ADR 0104 | `blood test packages/cli -k version:`; `bun tools/release.ts check` passes (including `package.lock`, `blood.txt`, and tag-collision checks); `sausage --version --json` reports `0.0.1` and pinned Blood version | built |
| 2a | `[engine] version` in [project.blood](../../packages/cli/src/project.blood), `sausage new` writing it ([scaffold.blood](../../packages/cli/src/scaffold.blood)), `sync.unpinned_engine`, verb classes, precedence table, raw-argv forwarding, all-roots identity guard, `BLOOD_TOOLCHAIN` passthrough with leak marker and `SAUSAGE_OFFLINE` ([toolchain.blood](../../packages/cli/src/toolchain.blood), [main.blood](../../packages/cli/src/main.blood)) | Slice 1 | `blood test packages/cli -k toolchain:`; `bun test ./tools/dispatch.test.ts` (compat check `toolchain-dispatch`) covers unknown future keys, verbs and `VERBS` clashes, `x --`, `sync DIR`, a subfolder, spaces and non-ASCII paths, best-effort `guide`, a missing release, and SIGTERM, SIGINT and SIGHUP | built |
| 2b | `vendor/packages.json` full validation & exact reconciliation in [sync.blood](../../packages/cli/src/sync.blood), source-aware diagnostics & `SAUSAGE_DXC` ([build.blood](../../packages/cli/src/build.blood), [licenses.blood](../../packages/cli/src/licenses.blood), [modules.blood](../../packages/cli/src/modules.blood), [assets.blood](../../packages/cli/src/assets.blood), [shader_targets.blood](../../packages/cook/src/shader_targets.blood), [guide_voice.blood](../../packages/cli/src/guide_voice.blood)) | Slice 2a | `blood test packages/cli -k toolchain:` covers `vendor/packages.json` missing file, collision, stale cleanup and ship licenses | built |
| 2c | `.sausage/sync.lock` + `.sausage/staged-engine.json` + `.sausage/dev/sessions/<pid>.lock` + `hot.other_engine` / `dev.other_engine` / `sync.dev_running` ([glue.blood](../../packages/cli/src/glue.blood), [dev.blood](../../packages/cli/src/dev.blood), `packages/host`) | Slice 2a | `examples/dev_proof` proves `hot.other_engine`, two concurrent `dev` sessions, and `dev --stop` across two Sausage versions sharing one Blood pin | built |
| 2d | Commands from a subfolder of a project: `project_dir` for each project-scoped verb, and the paths that somebody types kept relative to their own folder | Slice 2a | `blood test packages/cli -k toolchain:` covers a subfolder for each project-scoped verb and relative `-o` and picture paths | built |
| 3 | `sausage toolchain install\|list\|default\|use\|uninstall`, `sausage update [--check] [--offline]`, `sausage doctor` updates, missing-pin interactive prompt & `SAUSAGE_TOOLCHAIN_AUTO=1` wired to real installer; `curl -q -L` HTTPS transport with bounded size & 304 ETag handling, system SHA-256 verification, pre-extraction + post-extraction archive validation (`%SystemRoot%\System32\tar.exe` / `curl.exe` / `powershell.exe` on Windows), live `stable.json` revocation & monotonic `sequence`, portable `.lock.d` lock ordering & crash-safe atomic install/`--force`/default/uninstall transactions | Slices 2a and 2b | `blood test packages/cli -k update:` and `bun test ./tools/install.test.ts` (compat check `toolchain-install`) against test-only fixture transport covering valid install, `0.0.1` → `0.0.2` upgrade, no-downgrade rule, live CDN-style HTTPS redirect, dual-digest mismatch, historical & auto-install revocation via `stable.json`, regressed `sequence` rejection, malformed checksum, symlink/hardlink/`..`/Windows-reserved-name/duplicate/size-cap archive rejection (leaving surrounding files untouched), concurrent install lock, `--force` crash recovery from `.trash`, default-uninstall refusal, `toolchain use` comment-preserving edit + Blood upgrade/downgrade/new-dep-same-Blood migration advice, Windows copy-then-rename launcher swap + `bin\sausage.exe --version` + PATH recovery test, TTY prompt via `Stdio.Capture`, CI/agent env refusal with TTY, `--check` exits (`0`/`1`/`2`), and `--offline` | built |
| 4a | Release packager & clean-room verifier (`tools/release.ts package\|verify\|site`), `share/skill/` & `share/migrations/UPGRADE.md` generation, bootstrap installers (`tools/install/install.sh`, `tools/install/install.ps1` with `--root`/`--no-default`/`--archive`/`--checksums`), pinned Debian 11 build container, and `.github/workflows/release.yml` | Slice 3 | `bun tools/release.ts package --container` packs and verifies in Debian 11 (`glibc 2.31`) from an empty Blood cache, and `verify --any-glibc` plays the same archive on a GPU and on Mesa's software driver (starter file-list parity, starter tests, Jolt/net/voice/font/pack-plan/`loop run`/headless-`dev` fixtures); `install.sh` and `install.ps1` pass end-to-end via `--archive`/`--checksums` and local HTTPS fixture (`bun test ./tools/install_script.test.ts ./tools/install_ps1.test.ts`); `compat/checks.toml` entries `release-package`, `release-files` and `install-script` | built |
| 4b | First public release: `release.yml` run on GitHub, the Windows archive and `install.ps1` on Windows, `sausage-engine.org` on GitHub Pages, `precogg/sausage` public | Slice 4a, and the ADR 0074 lawyer license review | A dry run of `release.yml` is green on both systems; anonymous unauthenticated download verified against published release URLs; `curl https://sausage-engine.org/install.sh` installs on a machine that has nothing of ours | planned |

## Alternatives considered

- **Installing into `~/.blood/sausage/` and `~/.blood/bin/sausage`:** Rejected. `~/.blood/` is owned by `anomalyco/blood`, which enforces directory checks (refusing group-writable cache dirs) and could add uninstall/cleanup passes that delete foreign files. Blood also uses `%LOCALAPPDATA%\Programs\Blood\` on Windows, so squatting gives no cross-platform uniformity. Owning `~/.sausage/` with identical internal layout preserves muscle memory without colliding with upstream.
- **Separate proxy binary (like `rustup`):** Rejected. Adds a second binary to build, version, and upgrade; Blood's self-dispatching model gives per-project switching with one executable.
- **Using Blood's `pkg/http/tls` or `std.crypto` for installer verification:** Rejected. Blood `0.0.24`'s `UPGRADE.md` explicitly warns both `std.crypto` and `pkg/tls` are unaudited and not for production. Invoking system `curl`, `sha256sum`/`shasum`/`Get-FileHash`, and `tar` via `std.sys.Process` uses OS-maintained crypto/TLS while keeping `packages/cli` Ring 1.
- **Compiling native deps on every user's machine from source tarballs:** Rejected. Forces game devs to install Bun, CMake, Ninja, and a C/C++ compiler and wait minutes per toolchain install. Shipping deduplicated prebuilt static archives (~26 MB unpacked, ~12–15 MB compressed) makes `sausage new && sausage run` work with only Blood + Clang.
- **Separate downloadable native packs per module (Godot export-template style):** Rejected. Causes missing-template failures in CI and version-skew bugs. Bundling host native static archives keeps one atomic artifact per platform per release.

## Limits & risks

- **Pre-mortem — `sausage-engine.org` and GitHub Release drift or regression:** Concurrent tags finishing out of order or updating `stable.json` before assets are downloadable breaks dual-digest checks or regresses `stable.json`. *Mitigation:* Serialize `stable.json` updates (`cancel-in-progress: false`), upload immutable assets first, verify published bytes via anonymous download, re-read current `stable.json` to allocate monotonic `sequence`, and advance `version` only when strictly greater.
- **Pre-mortem — Newer Blood blocks older Sausage game repos:** Installing Blood `0.0.25` as default causes Blood to refuse `workspace.blood` pinned to `0.0.24`. *Mitigation:* `blood_command` passes `BLOOD_TOOLCHAIN=<B>` (with leak-prevention marker) when the project pin matches the active Sausage release's Blood version (Open Question 5), and `toolchain use` documents explicit Blood downgrade steps.
- **Pre-mortem — `glibc` mismatch on older Linux distributions:** A `linux-x86_64` archive built on a newer glibc leaks `__isoc23_*` or `_dl_find_object` references inside static `.a` archives and fails when a user links a game. *Mitigation:* Build in a pinned Debian 11 (`glibc 2.31`) container with Clang 16+, check `.a` undefined symbols, and link+run a game inside a clean container at `glibc 2.31` during `verify`.
- **Pre-mortem — Windows `sausage.exe` locked or missing during self-update:** Overwriting a running `.exe` fails with `ACCESS_DENIED`, and renaming before copying leaves a missing executable if interrupted. *Mitigation:* Copy new binary to `.next` and flush first, atomically write `default.txt`, then rename old → `.old` and `.next` → `sausage.exe` with rollback; `--force` refuses replacing the running version.
- **Pre-mortem — Partial/corrupted toolchain install on crash or malicious archive:** A killed install or hostile archive could corrupt toolchains or escape staging. *Mitigation:* Pre-extraction + post-extraction member validation (files/dirs only, portable filename grammar, containment, count/size caps), private `0700` staging dir, portable `.lock.d` locking in strict `.default.lock.d` → `.install-<ver>.lock.d` order, per-version scoped cleanup, and `.trash` recovery.
- **Known boundaries:** Cross-compilation of games for another OS is out of scope for this ADR (each release archive targets host builds; cross-target `vendor/` bundles can be added later without changing this layout). macOS signing/notarization is deferred until `macos-arm64` is proven in [compat/checks.toml](../../compat/checks.toml). Public release is gated on flipping `precogg/sausage` public and completing the [ADR 0074](0074-core-and-optional-modules.md) lawyer license review.

## As built

### Slice 1

- **`toolchain` and `update` are not in `VERBS` yet.** They join it in slice 3, with the commands themselves, so that neither the help nor the list of verbs names one that does nothing.
- **`version` in the JSON is the bare number,** also in a checkout, where `dev` is `true`; only the line for people has `-dev`. `project_pin` holds `file` and `version` or `path`, or is `null`.
- **`peek_engine_pin` came with this slice,** as `--version` tells the project's pin. Slice 2 dispatches by it.
- **Not every package of Blood's in `package.lock` has a `ref`.** One that only another of them needs (`color`) has none, so `release.ts check` compares its commit with that of the others.
- **`target` goes by the processor of the machine,** as Blood tells no other. It is wrong for a program that runs under emulation, such as Rosetta.

### Slice 2a

- **Slice 2 was split** into 2a to 2d, each of which stands alone.
- **The prompt for a missing release, `SAUSAGE_TOOLCHAIN_AUTO` and the hook for an installer go to slice 3,** with the installer. Until then a missing release is always refused (exit code 3), and the advice names no command that is not there yet.
- **`BLOOD_TOOLCHAIN` is only passed on by an installed release.** A program built in a checkout leaves Blood's own check alone.
- **A bad version in `sausage.toml` is refused before it becomes a path,** so `version = "../../x"` starts nothing.
- **A project without `[engine]` now syncs** from the checkout or release that the program is of, with a warning. It was `sync.no_engine_source` before.
- **Tried by hand on Linux:** a copy of the engine laid out as a release made a game with `sausage new`, and `sausage check` passed in it.

### Slice 2b

- **The list is read in [vendor.blood](../../packages/cli/src/vendor.blood),** which `sync.blood` calls. All of it is checked before a game changes, the packages that the game does not use too. A release without the list, or with a linked package that is not in it, is damaged as well.
- **The advice for a damaged release is to unpack it again.** `sausage toolchain install --force` comes with slice 3, and takes its place then.
- **`packages/cook` does not know what kind of engine it is in,** so its advice about DXC names both ways: `SAUSAGE_DXC`, and `bun tools/get_dxc.ts` in a checkout.
- **Nothing writes `vendor/packages.json` yet.** `tools/release.ts package` does in slice 4. Until then only tests have one.

### Slice 2c

- **It is in [staging.blood](../../packages/cli/src/staging.blood).** A full sync of another engine takes `staged-engine.json` away before it changes anything, so a sync that stops halfway leaves no engine named, and `sausage dev` does not start on it.
- **`only_new` with another engine becomes a full sync.** To add packages of one engine to those of another would be a mixture. `sausage dev` never gets that far, as it checks first.
- **The check goes by version, kind and folder.** Two states of one checkout are the same engine to it.
- **A `sausage dev` compares the pin with the one that it began with,** also when `--engine` or `SAUSAGE_HOME` chose its engine. To put the old line back is enough to go on.
- **`hot.other_engine` is proven in [other_blood_tests.blood](../../packages/runner_core/src/other_blood_tests.blood),** as `dev.other_engine` stops such a build before `sausage dev` could load it. `dev_proof -- --engines` has two sessions at once, `sync.dev_running`, `dev.other_engine` and `dev --stop`.
- **`dev --stop` reads nothing of `sausage.toml`.** The proof ends sessions after the file has become one of another version. There is only one released version so far, so no two programs were tried against each other.
- **Two sessions that build at the same moment:** Blood 0.0.24 stops the older build (`source was superseded by a newer owner`), and that session takes the edit only with the next one. It was so before.

### Slice 2d

- **`sausage` starts itself once more in the project's folder** ([subfolder.blood](../../packages/cli/src/subfolder.blood)), as a program in Ring 1 cannot change its own folder. Terminal, signals and exit code pass through as for a release. So all paths in messages are as from the project's folder.
- **A path to write goes where it was typed. One to read is the file there, if there is one,** and else what the project has under that name, as messages tell it: `loop play .sausage/dev/takes/1` works from any folder.
- **A relative `SAUSAGE_HOME`, `SAUSAGE_DIR` or `SAUSAGE_DXC` counts from the user's own folder too.**
- **What follows `--` or the name of a tool is passed on as it is.** A game and its tools run in the project's folder, as before.

### Slice 3

- **An archive has no folder around it.** What `toolchains/v<ver>/` holds is at its root, with names such as `sausage` and `packages/core/package.blood`, and no `./` before them. `tools/release.ts package` has to write it so.
- **`tar` lists the `.zip` on Windows too,** and not `ZipFile`: `%SystemRoot%\System32\tar.exe` reads it, so one check ([archive.blood](../../packages/cli/src/archive.blood)) serves all systems. It reads the lines of GNU's and of BSD's `tar`.
- **The transport is a function that starts `curl`, with a service in front that only tests answer** ([fetch.blood](../../packages/cli/src/fetch.blood)). Blood lets no package of Ring 1 provide a layer that starts programs. `main` provides `Internet`, which never answers, and nothing outside the code can choose another. [install.test.ts](../../tools/install.test.ts) runs the real `curl` against HTTPS on this machine.
- **What is known of each `stable.json` is in `releases.json`** in the cache folder: its text, ETag and `sequence`. A damaged one is an error and not a fresh start, as it would forget what was taken back.
- **Nothing is asked of the network for a release that is there already,** so `toolchain install` with `--offline` succeeds for it. Exit codes: `2` for offline and wrong use, `3` for a release that is not installed, `1` for a download or an archive that is refused. `update --check` has `2` for all of those.
- **An uninstalled release waits as `.removed-<ver>-<pid>`, and not as `.trash-`,** which would be brought back by the next command.
- **Locks whose owner is gone are cleared one at a time,** under a file lock on `.stale.lock` beside them. A shell installer cannot take that one, so two of them that find the same old lock at the same moment could both go on. A lock without a process in it counts as left after 10 seconds.
- **`.staging-<ver>-<pid>` holds the archive and the unpacked `tree`,** which is what gets renamed. That of a process which still runs is left alone.
- **A power cut is not covered.** The renames survive a killed command. Nothing flushes the unpacked files to the disk, so after a power cut `--force` may be needed.
- **When `--force` on the default release is killed between its renames, `bin/sausage` leads nowhere** until a program of another release, or an installer, brings it back.
- **`toolchain use` needs the release to be installed,** as its files say which Blood it needs. Where `sausage.toml` is written in a way that one line does not cover, such as `engine.version = `, it changes nothing and says what to write.
- **The prompt is not shown with `--json`.** The question goes to the error stream.
- **Not tried on Windows or a Mac.** The launcher on Windows is tested in memory, the lines of BSD's `tar` from text, and `curl.exe`, `tar.exe`, `Get-FileHash` and a running `sausage.exe` not at all.

### Slice 4a

- **Slice 4 was split.** What only the first public release can show is 4b.
- **A first command in a new game failed on a machine with an empty Blood cache.** Blood does not fetch the packages in `package.lock` by itself, and said to run `blood pkg fetch`. `sausage` does that now after each sync, which takes 20 ms where they are there. No machine of ours had shown it; the container did.
- **`verify` compares a new game with one of a checkout file by file, and not only by names.** The native libraries are compared by name, as those of the container come from another compiler. `packages/*/tests/` stays behind with the `*_tests.blood` files, as only the engine runs them.
- **Debian 11 lost its support in August 2026.** The image takes its packages from Debian's snapshot of 2026-09-01, the last day on which all of them are there. Later days list files that are gone.
- **`clang++` builds the C++ code in the container.** The g++ 10 of Debian 11 is too old for Jolt 5.7 (`__builtin_bit_cast`). `tools/build_deps.ts` goes by `CC` and `CXX` now, except on Windows. The C++ library is that of g++ 10.
- **SDL of the container lacks pinch gestures of X11 and OpenGL ES,** as its headers are older. The engine uses neither.
- **Nothing is played in the container.** Mesa 20.3 has no `VK_EXT_headless_surface`. The built game is started there and gets as far as asking for a graphics card. The same archive then plays outside, also with the software driver of a later Mesa.
- **The installers write no `releases.json`.** They compare `sequence` with what `sausage` has seen, and do not raise it, as a shell cannot take the lock on that file.
- **The installers have no `--force`.** They bring back what a cut-off `--force` left, and name the command for a damaged release.
- **They start the program before they put it in place,** so that a system it does not run on, such as Alpine, keeps nothing.
- **A lock whose owner is gone is taken by a rename, and given back if somebody else took it meanwhile.** Between two renames a third could take it too. Two installers and an old lock at the same moment are needed for that.
- **The site is a branch, `release-site`,** which GitHub Pages shows. So the list of releases has a history, and what is out cannot be written again. An older release than the latest raises `sequence` and stays out of `version`.
- **`release.yml` leaves `dev_proof` out,** as it runs elsewhere. Whoever lets the environment `release` go on looks at its last result.
- **Not tried:** the workflow on GitHub, and all of this on Windows or a Mac. `install.ps1` passed its tests in PowerShell 7 on Linux, with `curl` and bsdtar in the place of those of Windows. Writing the PATH into the registry, PowerShell 5.1 and replacing a `sausage.exe` that runs are untested.
