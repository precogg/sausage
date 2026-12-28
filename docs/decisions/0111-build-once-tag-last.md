# ADR 0111: Fast CI, Prebuilt Containers, and Build-Once Releases

- **Date:** 2026-12-27
- **Status:** Proposed
- **Builds on:** [ADR 0053](0053-scripts-in-bun.md), [ADR 0054](0054-compatibility-matrix.md), [ADR 0056](0056-testing-what-changed.md), [ADR 0104](0104-releases-versioning-and-installation.md)
- **Amends:** [ADR 0104](0104-releases-versioning-and-installation.md), section 7 (what starts `release.yml`, how Linux release containers are fetched, and what has to hold before publishing); reciprocal `- **Amended by:**` recorded on ADR 0104 in the acceptance commit

## Open questions

1. **Publish with a command of its own, or at the end of the run that builds?** A command of its own (`publish.yml`) lets a maintainer inspect a green candidate run first and avoids rebuilding when a trial passes. An input `publish: true` on `release.yml` is one step less, but must be chosen before anybody knows whether the build is green. *(Recommended: a command of its own.)*
2. **Keep the GitHub `release` environment manual approval gate?** [ADR 0104](0104-releases-versioning-and-installation.md) puts an environment `release` on `publish` so an approver checks `bun tools/compat.ts` and the latest `dev_proof` of the commit before publishing ([release.yml](../../.github/workflows/release.yml)). With a separate `publish.yml` dispatched manually by naming both a run ID and a version — and `bun tools/release.ts ship` printing the `compat.ts` summary and `dev_proof` reminder before dispatching — a second click in GitHub asks the same question twice (and the environment had not been configured when `0.0.1` shipped). *(Recommended: remove it.)*
3. **Scope of Windows and macOS checks on pull requests:** Answered on 2026-12-27 by the user — run Linux-only fast CI by default on PRs, trigger targeted Windows/macOS checks on PRs that touch Ring 2 native packages or installer/build tooling, and run cross-platform verification on releases and the scheduled run.

## Context

### Measured state of GitHub Actions on `precogg/sausage`

Auditing the 50 runs leading through `v0.0.1` (`1ff70eef`, 2026-12-27/28), the live cache inventory, and the repository's workflow definitions exposes five compounding problems:

1. **No everyday CI — [release.yml](../../.github/workflows/release.yml) is overloaded as branch CI, release builder, and publisher.**
   Only `.github/workflows/adrs.yml` and `.github/workflows/caches.yml` run on pushes/PRs to `main`. Every time a branch needed cross-platform or full-suite verification, someone dispatched `release.yml` (**18 runs in 24h**: 17 manual dispatches and 1 tag push; 7 succeeded, 8 failed, 3 cancelled; 216 wall-minutes) or pushed to `mac/**` triggering [macos.yml](../../.github/workflows/macos.yml) (**10 runs**: 1 succeeded, 6 failed, 3 cancelled; 90 wall-minutes).

2. **Tag-first releases build and gamble on runners twice.**
   Pushing `v0.0.1` triggered all 13 build/verification jobs plus `publish` and `site` (15 jobs total) in [release.yml](../../.github/workflows/release.yml), while a manual dry run did the same build work and threw its artifacts away:
   - Trial run [`52218215843`](https://github.com/precogg/sausage/actions/runs/52218215843) on `1ff70eef` completed on attempt 3 after **43m55s** wall time (GitHub had no macOS runner free, dropped/requeued `macos` for ~32 min; the Mac job itself took 12m03s). It passed and uploaded all three archives, which nothing could publish.
   - Tag run [`52223685120`](https://github.com/precogg/sausage/actions/runs/52223685120) on the **same commit** re-ran all 13 build/verification jobs plus `publish` and `site` (**8m09s** wall time, **49.1 runner-minutes**) and rolled the macOS runner dice a second time.
   - If a tag-first build fails due to code, `vX.Y.Z` is already public on a broken commit and must be moved or skipped.

3. **Fat Blood caches fought GitHub's 10 GB default cache allowance and evicted tiny native-dep caches.**
   GitHub enforces a default **10 GB** repo cache limit with LRU eviction and 7-day idle expiration:
   - All four native C/C++ dependency caches (`SDL3`, `JoltPhysics`, `ENet`, `libsodium`, `opus`) total only **21.7 MB** (`5.1 MB` Debian 11, `5.7 MB` Ubuntu, `6.3 MB` Windows, `4.7 MB` macOS).
   - Meanwhile, the 6 `Suite` shards cached `build/test-db` at **260–354 MB each = 1.89 GB per commit**, `setup-bun` added **223 MB** across three OSes, and `macos.yml` cached `mac-blood-*` at **~2.7 GB per run**. Three to four runs exceeded 10 GB and LRU-evicted the 22 MB native caches.
   - In trial run `52218215843`, a cold Ubuntu native cache caused **6 Ubuntu jobs simultaneously** (`checks` and 5 of the 6 `Suite` shards; shard 1 was cancelled on attempt 1 and got an 8s warm hit on retry) to compile C++ dependencies in parallel (**189–246s** each), while cold `macos` spent **430s (7m10s)**.
   - Comparing 100%-cold `Suite` (`52218215843`, cache miss) against 100%-exact-hit `Suite` (`52223685120`, 1.89 GB restored): shards ran in `122s–215s` cold vs. `91s–148s` warm (saving 10–57s on 5 of 6 shards, 105s on shard 1). Because `macos` (415s warm) and `windows` (371s warm) dominate the release critical path, caching 1.89 GB of `build/test-db` saved **0 seconds** of release wall time while motivating a separate cache janitor (`.github/workflows/caches.yml`, `tools/ci_caches.ts`).

4. **Every Linux job hits `apt-get`, `snapshot.debian.org`, `apt.llvm.org`, and curls Blood/Bun/CMake from scratch.**
   - **9 Ubuntu jobs** (`checks`, `Suite 0..5`, `play`, `installers`) each run `sudo apt-get update && sudo apt-get install` and download Blood, totalling **308s** of setup across successful trial jobs and **273s** in the tag run, exposed to Ubuntu mirror flakiness.
   - Both `linux` (~50s) and `oldest` (~75s) rebuild [tools/release/Dockerfile](../../tools/release/Dockerfile) from scratch on every run with no layer cache.
   - [container.ts](../../tools/lib/container.ts) builds the full `maker` stage and runs [build_deps.ts](../../tools/build_deps.ts) inside `oldest` even when `only === "try"`, purely to populate `packages/*/vendor/` for `same()` in [verify.ts](../../tools/lib/verify.ts) — while `play` skipped that check (`SKIPPED whether the native libraries are those of this checkout`).

5. **Small recurring paper cuts:**
   - `buildJoltShim()` in [build_deps.ts](../../tools/build_deps.ts) has no content-hash stamp, so warm cache hits still invoke CMake + Ninja on every job (6–20s per job).
   - `bun tools/sync_guides.ts --check` ([AGENTS.md](../../AGENTS.md)) is never run in CI.
   - Release-cutting steps (`release.ts check`, checking `docs/UPGRADE.md`, triggering a candidate, verifying `compat.ts`, invoking publish, and bumping `VERSION`) are unassisted.

### External precedent

- **Godot Engine ([godotengine/build-containers](https://github.com/godotengine/build-containers)):** Maintains pinned, prebuilt Linux container images for reproducible builds and old-glibc release baselines rather than installing toolchains via `apt` on every CI job. *Sausage adopts:* pinned prebuilt container images for both CI and Debian 11 releases.
- **Bevy Engine ([bevyengine/bevy/.github/workflows](https://github.com/bevyengine/bevy/tree/main/.github/workflows)):** Separates fast PR checks from heavier scheduled/platform jobs instead of routing everyday branch validation through release workflows. *Sausage adopts:* dedicated fast PR CI decoupled from release packaging.
- **GitHub Container Registry ([GHCR docs](https://docs.github.com/en/packages/working-with-a-github-packages-registry/working-with-the-container-registry)) & Actions Caching ([cache docs](https://docs.github.com/en/actions/writing-workflows/choosing-what-your-workflow-does/caching-dependencies-to-speed-up-workflows)):** Public GHCR images are free with no 10 GB repo cache cap and no 7-day idle eviction; Actions caches are ref-scoped (`main` caches are readable from branches/PRs, not vice versa) and evict under LRU/7-day TTL. *Sausage adopts:* public GHCR images for Linux toolchains/deps and tiny (< 250 MB total), `main`-written caches for Windows/macOS.
- **Blood ([releasing.md](https://github.com/anomalyco/blood/blob/dev/docs/releasing.md), [compiler-publish.sh](https://github.com/anomalyco/blood/blob/dev/.github/release/compiler-publish.sh)) & Bloodshot ([release.yml](https://github.com/anomalyco/bloodshot/blob/dev/.github/workflows/release.yml)):** Blood's publisher uploads a draft, checks what was uploaded, creates the tag, and then makes the draft public without overwriting an existing version. Bloodshot dispatches releases by hand with a `check` mode and makes stable tagging depend on successful publication. Both still rebuild after a trial. *Sausage adopts* Blood's draft → verify → tag → publish order and publishes the verified candidate artifacts directly without a second build.

## Decision

### Classification & Hard Invariants (`AGENTS.md`)

- **Ring / Module tier / Reload tier:** Repository tooling and CI workflows only. In no ring, module tier ([ADR 0074](0074-core-and-optional-modules.md)), or reload tier ([ARCHITECTURE.md](../ARCHITECTURE.md)). Zero engine packages change; production game `app/` builds are completely unaffected.
- **Hard Invariants:** All new/updated scripts remain Bun TypeScript ([ADR 0053](0053-scripts-in-bun.md)) with unit tests under `tools/`. Ship vs. dev isolation and [ADR 0104](0104-releases-versioning-and-installation.md) archive formats, checksums, installers, and manifest schemas remain unchanged.

### 1. Prebuilt Container Images on GHCR (`images.yml`)

Build and publish three public container images under `ghcr.io/precogg/` via `.github/workflows/images.yml` (callable via `workflow_call`, `push` to `main`, and `workflow_dispatch`):

| Image | Base | Contents | Recipe-hash inputs |
| --- | --- | --- | --- |
| `ghcr.io/precogg/sausage-ci` | `ubuntu:24.04@sha256:...` (`tools/ci/Dockerfile`) | Non-root user `runner` (UID/GID `1001`); `clang`, `lld`, `gcc`, `g++`, `cmake`, `ninja-build`, `pkg-config`, `git`, `curl`, `ca-certificates`, `openssl`, `unzip`, `libarchive-tools` (`bsdtar`), pinned `pwsh` (SHA-256 verified), `mesa-vulkan-drivers`, `libvulkan1`, `ffmpeg`, X11/Wayland/EGL/DRM/GBM/ALSA/Pulse/DBus/udev dev headers, pinned `bun`, pinned `blood`; pre-fetched Blood `pkgs` in `/opt/sausage-pkgs` (`0755`); prebuilt static libs **including `jolt_shim`** in `/opt/sausage-vendor/install` (`0755`) | `tools/ci/Dockerfile`, `tools/build_deps.ts`, `tools/lib/{sources,licenses,run}.ts`, `packages/jolt/csrc/**`, `workspace.blood`, `package.lock` |
| `ghcr.io/precogg/sausage-release-player` | `debian:11@sha256:...` (`player` stage of [tools/release/Dockerfile](../../tools/release/Dockerfile)) | Non-root user `runner` (UID/GID `1001`); Debian 11 (`glibc 2.31`), LLVM 19, pinned `blood`, pinned `bun` (no prewarmed Blood `pkgs` or `vendor`, preserving cold first-time user verification) | `tools/release/Dockerfile` |
| `ghcr.io/precogg/sausage-release-maker` | `maker` stage of [tools/release/Dockerfile](../../tools/release/Dockerfile) | `player` + `gcc`, `g++`, `ninja-build`, `pkg-config`, Linux dev headers, pinned `cmake`, plus prebuilt static libs **including `jolt_shim`** in `/opt/sausage-vendor/install` (`0755`) | `tools/release/Dockerfile`, `tools/build_deps.ts`, `tools/lib/{sources,licenses,run}.ts`, `packages/jolt/csrc/**` |

- **Build context & `.dockerignore`:** `sausage-ci` and `sausage-release-maker` build with the repository root as Docker context and a strict `.dockerignore` admitting only `tools/ci/Dockerfile`, `tools/release/Dockerfile`, `tools/build_deps.ts`, `tools/lib/{sources,licenses,run}.ts`, `packages/jolt/csrc/**`, `workspace.blood`, and `package.lock`. Both run `bun tools/build_deps.ts --with voice` during image build and copy `vendor/install` into `/opt/sausage-vendor/install`.
- **Immutable OCI `@sha256:` resolution per run:** Recipe-hash tags (`<hash16>`) are lookup keys, not content digests. At the start of every `ci.yml` and `release.yml` run, the setup/image job resolves each needed tag to its exact immutable OCI manifest digest **`ghcr.io/precogg/<image>@sha256:<digest>`** and passes that `@sha256:` reference to every downstream job so all shards and steps run the exact same bytes. `release.yml` records the resolved `sausage-release-maker@sha256:...` and `sausage-release-player@sha256:...` digests in its job summary and `linux` artifact metadata.
- **No race on `main` & working pre-merge path for Dockerfile / Blood-bump PRs:**
  - `images.yml` exposes `workflow_call`: `ci.yml` (on `push` to `main` and `schedule`) and `release.yml` call it first with `packages: write` (only on `refs/heads/main`). If the exact recipe-hash tag already exists in GHCR, it resolves and returns its `@sha256:` digest in ~5s; if absent (e.g., right after merging a Blood bump or Dockerfile edit), it builds and pushes the image before downstream jobs start, eliminating any race between `images.yml` and `ci.yml`/`release.yml`.
  - On `pull_request` (which never gets `packages: write`): if the PR changes `tools/ci/Dockerfile`, `tools/release/Dockerfile`, or `BLOOD` in `workspace.blood` so the exact tag is missing in GHCR, `ci.yml` runs a self-contained `pr-image-check` job on `ubuntu-24.04` that builds the new Dockerfile(s) locally (`docker build`) and runs `checks` and `test_changed` inside the freshly built container (`docker run --user 1001:1001 ...`), proving the PR inside the exact new image before merge. If a PR changes only `packages/jolt/csrc` or a single upstream pin in [sources.ts](../../tools/lib/sources.ts) without changing `Dockerfile` or `BLOOD`, `ci.yml` resolves the current `blood-<BLOOD>` tag to its `@sha256:` digest and lets `build_deps.ts` incrementally rebuild only the changed target(s).
- **Non-root container execution & reusable init (`.github/actions/ci-setup`):**
  - Every Linux job container runs as UID/GID `1001:1001` (`options: --user 1001:1001`), matching GitHub's `ubuntu-24.04` runner checkout owner. This preserves clean `git` ownership (`git status`, `git ls-files`, `test_changed.ts` work with no dubious-ownership errors) and guarantees permission-sensitive tests (`packages/sdl3/src/storage_tests.blood`, `packages/cook/src/hostile_tests.blood`) actually execute instead of returning early as root.
  - Every `sausage-ci` job (`checks`, `test`, `suite`, `play`, `installers`) invokes one shared composite action `.github/actions/ci-setup` that: (1) creates private `0700` `HOME=/tmp/sausage-home` and `XDG_CACHE_HOME=/tmp/sausage-cache` owned by UID `1001`, (2) asserts required executables (`clang`, `lld`, `g++`, `cmake`, `ninja`, `git`, `curl`, `openssl`, `pwsh`, `bsdtar`, `bun`, `blood`), (3) copies `/opt/sausage-pkgs` into `$XDG_CACHE_HOME/blood/v1/pkgs` (`0700`) and runs `blood pkg fetch`, and (4) runs `bun tools/build_deps.ts --with voice` with `SAUSAGE_VENDOR_SEED=/opt/sausage-vendor/install`.
  - Update [install_ps1.test.ts](../../tools/install_ps1.test.ts) to **fail** (instead of silently skipping) when `CI=true` on Linux and either `pwsh` or `bsdtar` is missing.
- **`SAUSAGE_VENDOR_SEED` & complete `jolt_shim` stamp in [build_deps.ts](../../tools/build_deps.ts):**
  - Extend `startFromMainCheckout()` to seed `vendor/install` from `SAUSAGE_VENDOR_SEED` when `vendor/install` does not exist yet (preserving timestamps, validating every dependency stamp).
  - Add a stamp to `buildJoltShim()` hashing: effective compiler path and version output, target architecture, `MACOSX_DEPLOYMENT_TARGET` (on macOS), CMake/STL flags, `Jolt` stamp and installed Jolt CMake config, and every file under `packages/jolt/csrc/**`. Require the output archive to exist, remove the stamp before compiling, and write it only after successful install. Keep `--shim-asan` completely separate from `vendor/install` and its stamps.
  - Result: warm `build_deps.ts --with voice` takes **< 1s** on Linux, Windows, and macOS when `packages/jolt/csrc` is unchanged, and **~3s** when only `jolt_shim` changes.
- **Single execution path in CI vs. local [container.ts](../../tools/lib/container.ts):**
  - In `release.yml`, `linux` runs directly in `container: ${{ needs.images.outputs.maker_digest }}` (`options: --user 1001:1001`, failing loudly if the digest is unavailable — never silently falling back to a local Docker build in CI), and `oldest` runs directly in `container: ${{ needs.images.outputs.player_digest }}` (`options: --user 1001:1001`, cold `HOME` with no prewarmed Blood `pkgs` or `vendor`).
  - [container.ts](../../tools/lib/container.ts) stays for local developer invocations (`bun tools/release.ts package --container [--pull]` and `verify --container [--pull]`, adding `--pull` to [release.ts](../../tools/release.ts)'s CLI contract): when `--pull` or `SAUSAGE_RELEASE_{MAKER,PLAYER}_IMAGE` is given, it pulls the GHCR image; otherwise it runs local `docker build` (which works offline only when the local image/layers are already cached). When `only === "try"`, `inContainer` runs `player` only and never builds `maker` or runs `build_deps.ts`.
  - **Preserving Linux vendor/license parity:** Because `oldest` runs bare in `player`, `play` runs `.github/actions/ci-setup` (including `bun tools/build_deps.ts --with voice`, < 1s from seed) before `bun tools/release.ts verify build/dist/sausage-*.tar.gz --any-glibc`. With `packages/*/vendor/` populated, `same()` in [verify.ts](../../tools/lib/verify.ts) is no longer `bare` and verifies the archive's Linux headers, package mappings, and `stdc++`/`gcc_eh` license files against the checkout while keeping `--any-glibc`.
- **Version check integration:** Add `tools/ci/Dockerfile` to `FETCHED` in [release.ts](../../tools/release.ts) so `bun tools/release.ts check` keeps `BLOOD` synchronized across `workspace.blood`, `tools/ci/Dockerfile`, `tools/release/Dockerfile`, [mac.ts](../../tools/mac.ts), and workflows.

### 2. Cache Policy — Stay Under 250 MB (< 3% of GitHub's Default 10 GB Cap)

- **Delete multi-GB Blood incremental caches on GitHub-hosted runners:**
  - Remove `build/test-db` caching (`release-tests-*`, 1.89 GB/commit) and the `caches` cleanup job from [release.yml](../../.github/workflows/release.yml).
  - Remove `mac-blood-*` caching (2.7 GB/run) and the `caches` cleanup job from [macos.yml](../../.github/workflows/macos.yml).
- **Keep only tiny, high-leverage caches (written on `main` so every branch/PR can read them):**
  - Windows native deps (`vendor/install`): ~6 MB — key `native-Windows-X64-<toolchain>-<hash(build_deps,sources,licenses,run)>` with `restore-keys: native-Windows-X64-<toolchain>-` (omitting `packages/jolt/csrc/**` from the primary key so a shim edit restores SDL3/Jolt/Opus and rebuilds only `jolt_shim` in ~3s!).
  - macOS native deps (`vendor/install`): ~5 MB — unified key `native-macos15-ARM64-<hash(build_deps,sources,licenses,run)>` with `restore-keys: native-macos15-ARM64-` shared by `release.yml`, `ci.yml`, and [macos.yml](../../.github/workflows/macos.yml) (noting GitHub Actions ref-scoping: `main` writes the shared baseline; `mac/**` branches read `main`'s cache and only save branch-local updates if changed).
  - Blood external packages (`~/.cache/blood/v1/pkgs` on macOS, `%LOCALAPPDATA%\blood\cache\v1\pkgs` on Windows, keyed on `package.lock`): ~5 MB each.
  - `setup-bun` cache on Windows and macOS only (~145 MB; Linux jobs use `bun` baked into `sausage-ci` and never invoke `setup-bun`).
  - Total steady-state repo cache: **~170–220 MB** (best-effort acceleration; cold fallback remains safe and bounded to a single job).
- **3-day keepalive schedule:** Run `ci.yml` on `schedule: cron: "0 6 */3 * *"` (every 3 days, giving 2× margin against GitHub's 7-day idle eviction and delayed/dropped scheduled triggers). On scheduled runs, execute the full sharded Linux suite, `games/ragball`, `sync_guides.ts --check`, and the Windows + macOS native checks (reading/refreshing their 5–6 MB native caches).
- **Retire the cache janitor:** After Slice 1 removes the large caches (and clears existing legacy `release-tests-*` / `mac-blood-*` caches once), Slice 4 deletes `.github/workflows/caches.yml`, `tools/ci_caches.ts`, and `tools/ci_caches.test.ts`.

### 3. Fast Everyday CI (`ci.yml`, Replacing `.github/workflows/adrs.yml`)

Create `.github/workflows/ci.yml` on `pull_request`, `push` to `main`, `schedule` (every 3 days), and `workflow_dispatch`:

- **Concurrency without dropping `main` or scheduled coverage:**
  - `pull_request`: `group: ci-pr-${{ github.event.pull_request.number }}`, `cancel-in-progress: true`.
  - `push` on `main`: `group: ci-main-${{ github.sha }}`, `cancel-in-progress: false` (or serialize `ci-main` and diff against the **last successful `ci.yml` commit on `main`**, so rapid pushes never leave an intermediate commit untested).
  - `schedule`: dedicated `group: ci-schedule`, `cancel-in-progress: false` so pushes never cancel scheduled runs.
- **Step 1 — `plan` job (`fetch-depth: 0`):**
  - Computes one canonical changed-file list (handling deletions and both sides of renames) and writes a JSON plan used by every downstream job:
    - On `pull_request`: `merge-base(base.sha, HEAD)..HEAD`.
    - On `push` to `main`: `<last-green-main-sha>..HEAD`, falling back to full suite when `<before>` is all-zero, unreachable, or non-ancestor (force push), or on `schedule` / base-less `workflow_dispatch`.
  - Runs `bun tools/check_adrs.ts` (`--main` on push to `main`), replacing `.github/workflows/adrs.yml`.
  - **Strict `docs_only` allowlist:** `docs_only = true` **only** when every changed file matches `^docs/` or `^[^/]+\.md$`. Any change to `games/`, `site/`, `compat/`, `skills/`, `tools/`, `.github/`, `packages/`, `examples/`, `shaders/`, `VERSION`, `workspace.blood`, `package.lock`, or an unknown path is **not** `docs_only`. Docs-only PRs stop after `plan` (~15s total, matching [AGENTS.md](../../AGENTS.md)).
  - **Reachability & dynamic sharding:** Update [test_changed.ts](../../tools/test_changed.ts) (`REACHES_NOTHING` adds `site/`, `skills/`, `.github/` since each gets its own dedicated check below; add `--json` output listing reached packages) and [test_shard.ts](../../tools/test_shard.ts) (accept `--packages <list>` to shard **only** the reached packages, keeping `examples/render_proof` isolated in its own shard). Because 50 of 52 engine packages reach `render_proof`, sharding only the reached set lets `plan` pick `shards = clamp(ceil(reached_cost / 180), 1, 6)` — typically 1–2 runners for small changes and 6 runners for full-workspace changes.
  - **Explicit path-to-check routing:**
    - `skills/sausage/**` or `packages/cli/src/guide*.blood` (or weekly/3-day schedule) → `run_guides_check = true` (`bun tools/sync_guides.ts --check`).
    - `site/**`, `games/ragball/assets/**`, or `VERSION` → `run_site = true` (`bun site/build.ts`).
    - `games/**` or any engine package reached → `run_ragball = true` (`cd games/ragball && ../../build/sausage test`).
    - Any tool/lib/workflow file (`tools/**`, `.github/**`) → `run_tools_tests = true` (`bun test ./tools/`).
    - **Cross-platform native/tooling matrix (`platform_native`):** Trigger `windows-native` and `macos-native` whenever changed files touch **any of the 11 Ring 2 packages** (`packages/{jolt,sdl3,audio,net,steam,voice_native,host,guest,runner,net_dev,voice_dev}/**`), `workspace.blood`, `package.lock`, `tools/{build_deps,mac,release}.ts`, `tools/install/**`, or `tools/lib/**` (and on the 3-day schedule).
      - Testable native packages (`sdl3`, `audio`, `jolt`, `net`, `net_dev`, `runner`, `steam`): `blood test` on the affected subset (or all 7 on shared tooling/`workspace.blood` changes).
      - `voice_native` / `voice_dev` (which intentionally have no direct Blood unit tests): run `bun packages/voice_native/tests/native.ts` and `blood run --release examples/sandbox_voice` (matching [compat/checks.toml](../../compat/checks.toml)).
      - `host` / `guest`: build `packages/cli` and run `blood test packages/cli` (plus compile-check `examples/dev_proof`).
      - `tools/install/**`: run `bun test ./tools/install_ps1.test.ts` on Windows and `bun test ./tools/install_script.test.ts` on macOS.
      - Shared build tooling (`build_deps.ts`, `tools/lib/**`, `tools/release.ts`, `tools/mac.ts`): run `bun tools/build_deps.ts --with voice`, `bun test ./tools/`, and the testable native packages above.
- **Step 2 — `checks` & `test` jobs (in resolved `sausage-ci@sha256:...` via `.github/actions/ci-setup`, or `pr-image-check` on Dockerfile/Blood-bump PRs):**
  - `checks`: `blood check`, `blood lint`, `bun tools/release.ts check` (note: on `main` right after a release tag before the bump commit, `HEAD == tagged`, which `release.ts check` already accepts), plus any triggered `tools` tests, `site/build.ts`, `build/sausage` + `sync_guides.ts --check`, and `games/ragball` tests (~2–3 min).
  - `test`: matrix of `0..(shards - 1)` running `bun tools/test_shard.ts` on the reached package list (~1–3.5 min).

### 4. Build-Once Release Candidate (`release.yml`)

Refactor [release.yml](../../.github/workflows/release.yml) to build and verify a release candidate and **nothing else**:

- **Triggers:** `workflow_dispatch` only. Remove `push: tags: ["v*"]`, the `publish`, `site`, and `caches` jobs, the tag-name check, and `SAUSAGE_PUBLIC`.
- **Every run is a candidate.** If green, its uploaded artifacts (`linux`, `windows`, `macos`, `retention-days: 14`) can be published. If red, nothing public exists to clean up.
- **No skipped jobs:** No job in `release.yml` may use a conditional `if:` that can skip it, as GitHub treats skipped jobs as succeeded. "Green" means the entire run succeeded.
- **Jobs in `release.yml`:**
  - `images` (reusable `images.yml` call): resolves (or builds on `main` if missing) immutable `@sha256:` digests for `sausage-ci`, `sausage-release-maker`, and `sausage-release-player`.
  - `linux` (`needs: images`, `container: sausage-release-maker@sha256:...`, `options: --user 1001:1001`): runs `build_deps.ts --with voice` (< 1s from seed), `blood pkg fetch`, `bun tools/release.ts package --out dist`, uploads `linux` (~1.5 min).
  - `oldest` (`needs: [images, linux]`, `container: sausage-release-player@sha256:...`, `options: --user 1001:1001`, cold `HOME`): downloads `linux` artifact, runs `bun tools/release.ts verify build/dist/sausage-*.tar.gz --no-gpu` (verifying `glibc 2.31` and clean cold install/build; ~1.2 min).
  - `play` (`needs: [images, linux]`, `container: sausage-ci@sha256:...`, `options: --user 1001:1001`): runs `.github/actions/ci-setup` (populating `packages/*/vendor/` in < 1s so `same()` checks Linux headers/licenses), downloads `linux` artifact, runs `bun tools/release.ts verify build/dist/sausage-*.tar.gz --any-glibc` (verifying live reload + Mesa Vulkan `--smoke`; ~2.5 min).
  - `installers` (`needs: [images, linux]`, `container: sausage-ci@sha256:...`, `options: --user 1001:1001`): runs `.github/actions/ci-setup`, downloads `linux` artifact, runs `install_script.test.ts` and `install_ps1.test.ts` (with `pwsh` + `bsdtar` required; ~2 min).
  - `windows` (`windows-2025`, warm 6 MB native cache + `jolt_shim` stamp): `package --out dist --verify --no-gpu` + `install_ps1.test.ts`, uploads `windows` (~5.5 min).
  - `macos` (`macos-15`, warm 5 MB native cache + `jolt_shim` stamp): `package --out dist --verify` + `install_script.test.ts`, uploads `macos` (~6 min).
  - `checks` (`needs: images`, `container: sausage-ci@sha256:...`, `options: --user 1001:1001`): `.github/actions/ci-setup`, `release.ts check`, `blood check`, `blood lint`, `check_adrs --main`, `blood build packages/cli -o build/sausage`, `bun tools/sync_guides.ts --check`, `bun test ./tools/`, `bun site/build.ts`, `cd games/ragball && ../../build/sausage test` (~3.5 min).
  - `suite` (`needs: images`, 6 shards in `sausage-ci@sha256:...`, `options: --user 1001:1001`, `.github/actions/ci-setup`, no `build/test-db` cache; ~3.5 min).
- **Partial retries:** When a transient runner failure occurs (e.g., macOS queue drop), **Re-run failed jobs** retries only that job while preserving passing platform artifacts.

### 5. Tag-Last Idempotent Publish (`publish.yml`) & Release Ergonomics

Create `.github/workflows/publish.yml` (`workflow_dispatch` with required inputs `run` and `version`):

```sh
gh workflow run release.yml --ref main
gh workflow run publish.yml --ref main -f run=<RUN_ID> -f version=0.0.2
```

Split `publish.yml` into two least-privilege jobs (matching the existing Pages isolation in [release.yml](../../.github/workflows/release.yml)):
- **`publish` job:** `permissions: { contents: write, actions: read }` (explicit `actions: read` for cross-run artifact API downloads), `concurrency: { group: release-stable, cancel-in-progress: false }`.
- **`site` job (`needs: publish`):** `permissions: { pages: write, id-token: write }`, `environment: { name: github-pages, url: ${{ steps.deploy.outputs.page_url }} }`, runs `actions/deploy-pages`.

#### Pre-flight checks & authoritative checkout (`tools/release.ts publish`)

`publish` executes trusted publisher tooling from `main`, checks out a detached worktree at the candidate's `head_sha` to read **all release-derived inputs** (`VERSION`, `workspace.blood`, `released_at` commit timestamp, `docs/UPGRADE.md`, `tools/install/install.{sh,ps1}`, and `site/` + `games/ragball/assets` for [site/build.ts](../../site/build.ts)), and fails closed before mutating anything unless **all** hold:

1. **Publisher ref:** `publish.yml` itself is running on `refs/heads/main`.
2. **Candidate run validity:** `run` belongs to `release.yml` in this repository, was triggered by `workflow_dispatch` on `main`, has `status == "completed"` and `conclusion == "success"`, and every expected job succeeded with none skipped. Record the completed `run_attempt` and re-check run state immediately before mutation.
3. **Commit & version match:** `head_sha` is an ancestor of `main` (`git merge-base --is-ancestor`), `VERSION` at `head_sha` equals the typed `version`, and `release.ts check` passes on `head_sha` (exempting only the tag-already-exists rule when resuming an already-tagged `head_sha`).
4. **Revocation check before mutation:** Fetch `release-site` and confirm `version` is not in `stable.json`'s `revoked_versions`.
5. **Per-target artifact binding:** Query `actions/runs/<id>/artifacts` and pick the **latest non-expired artifact** for each of `linux`, `windows`, and `macos` (supporting inherited passing artifacts from partial retries). Download each into its own separate directory (`dist/linux/`, `dist/windows/`, `dist/macos/` — never `merge-multiple: true`), verify GitHub's artifact digest, confirm each directory contains **exactly one** canonical archive `sausage-<ver>-<target>.<ext>` matching its job's `SHA256SUMS.txt` (rejecting extra/unexpected archives), copy the three archives to `dist/`, and regenerate the aggregate `SHA256SUMS.txt` and `v<ver>.json` via `describe(candidateWorktree, "dist", { required: ["linux-x86_64", "windows-x86_64", "macos-arm64"] })` in [package.ts](../../tools/lib/package.ts).
6. **Workflow match & tag state:** If tag `v<ver>` already exists, it must point to `head_sha`. While tag `v<ver>` does **not** yet exist, `.github/workflows/**` at `head_sha` must match `main` (preventing stale-workflow promotion and `GITHUB_TOKEN` workflow-permission errors; if `publish.yml` had to be fixed on `main` after a green candidate, a maintainer pushing `v<ver>` to `head_sha` by hand satisfies the tag check and explicitly authorizes resuming).
7. **Three explicit release pre-flight states:**
   - **Absent:** proceed from step 1 (create draft).
   - **Existing draft:** allowed; resume from step 1 (`--target <head_sha>`, upload `--clobber` on draft only).
   - **Existing public release:** allowed **only** if its `target_commitish`/tag points to `head_sha`, its release notes match `docs/UPGRADE.md` at `head_sha`, and its exact asset set (names, sizes, and SHA-256 digests) matches the candidate's `dist/` — in which case resume at step 5 (unauthenticated download verification) and step 6 (site + Pages). Any mismatch in commit, asset set, or bytes fails closed immediately; public assets are **never** clobbered.

#### Publish order (idempotent across failure at any step 1–6)

1. Create (with `--draft --target <head_sha>`) or reuse the draft release for `vX.Y.Z`, uploading the three archives and aggregate `SHA256SUMS.txt` (`--clobber` only while draft).
2. Verify that GitHub's stored asset sizes and digests match the candidate's `dist/` files.
3. Create tag `vX.Y.Z` on `head_sha` (no-op if already on `head_sha`; fail if elsewhere).
4. Make the draft release public (`gh release edit vX.Y.Z --draft=false`).
5. Download every archive and `SHA256SUMS.txt` **without authentication** (`env -u GH_TOKEN curl`) and verify `cmp` + `sha256sum -c`.
6. Check out `release-site`, run `bun site/build.ts` from the `head_sha` worktree, and run `addToSite(candidateWorktree, "dist", siteDir)`:
   - In [site.ts](../../tools/lib/site.ts), check whether `release/versions/v<ver>.json` already exists **before** incrementing `sequence`.
   - If it exists, reconstruct the expected manifest using the existing file's `sequence` and `revoked_versions` and compare all candidate-derived fields (`schema_version`, `version`, `blood_toolchain`, `tag`, `released_at`, `notes_url`, `targets`). On match, leave `versions/v<ver>.json` and `stable.json` unchanged (safe even after an intervening newer release or revocation!); on mismatch, fail closed.
   - Commit and push `release-site` **only if** `git status --porcelain` has changes (no empty commit on retry), then upload the `release-site` tree as the Pages artifact so the `site` job deploys `sausage-engine.org`.

#### Local 2-command ergonomics (`tools/release.ts`)

- `bun tools/release.ts candidate`: verifies locally that `main` is clean and pushed, `release.ts check` passes, and `docs/UPGRADE.md` has `## <VERSION>`, then runs `gh workflow run release.yml --ref main` and prints the run URL.
- `bun tools/release.ts ship <run-id> <version>`: requires typing **both** `<run-id>` and `<version>` (never auto-deriving `<version>`), prints `bun tools/compat.ts` status and a `dev_proof` reminder, dispatches `publish.yml --ref main -f run=<run-id> -f version=<version>`, watches it finish, and prints the exact `bun tools/release.ts bump <next>` command to run next on `main`.

#### What stays unchanged from [ADR 0104](0104-releases-versioning-and-installation.md)

`stable.json` still publishes last with its monotonic `sequence`, only one release publishes at a time, archive layouts/digests/installers/`sausage toolchain` are unchanged, build jobs stay `contents: read`, and `main` bumps `VERSION` to the next unreleased version right after publishing.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `tools/release.ts publish` (section 5 preflight, worktree at `head_sha`, 3-state recovery, per-target artifact binding); `addToSite` retry semantics in `tools/lib/site.ts`; `describe` `required` targets in `tools/lib/package.ts`; full-input `jolt_shim` stamp in `tools/build_deps.ts`; `.github/workflows/publish.yml` (`publish` + `site` jobs); strip tag trigger/`publish`/`site`/`caches`/`build/test-db` cache from `.github/workflows/release.yml`; drop `mac-blood-*` cache and `caches` job and unify native cache key in `.github/workflows/macos.yml`; update [ARCHITECTURE.md](../ARCHITECTURE.md) | User accepts ADR 0111 (with reciprocal `Amended by` on ADR 0104) | `bun test ./tools/` tests every preflight rejection, interruption/retry after each of steps 1–6 (including post-step-4 public resume and post-intervening-release/revocation `addToSite` retry), differing-bytes refusal, and `jolt_shim` stamp invalidation cases; scratch-repository run proves cross-run artifact download (`actions: read`), draft → tag → publish, and Pages deploy; after one-time deletion of legacy `release-tests-*` caches, repo GHA cache stays < 300 MB | planned |
| 2a | `tools/ci/Dockerfile` (complete tool list + UID 1001 + `pwsh` + prebuilt vendor & Blood `pkgs`); `.dockerignore`; `SAUSAGE_VENDOR_SEED` in `tools/build_deps.ts`; `pwsh`/`bsdtar` fail-fast in `tools/install_ps1.test.ts`; `.github/actions/ci-setup`; `.github/workflows/images.yml` (`workflow_call` + `push` to `main` + `workflow_dispatch`); add `tools/ci/Dockerfile` to `FETCHED` in `tools/release.ts` | Slice 1 | Merged to `main`, `images.yml` pushes `sausage-ci`, `sausage-release-maker`, and `sausage-release-player` to `ghcr.io/precogg/` with public visibility verified by anonymous `docker pull`; CI smoke run inside `sausage-ci` proves Mesa `llvmpipe` (`render_proof`), non-root permission tests (`storage_tests`, `hostile_tests` do not take root early-exit), `install_ps1.test.ts` runs (not skipped), warm `build_deps.ts` < 2s, and forced single-dep rebuild works | planned |
| 2b | Update `tools/lib/container.ts` (`player`-only `oldest`, `--pull` / `SAUSAGE_RELEASE_*_IMAGE` support) and `tools/release.ts` (`--pull` flag); switch `release.yml` jobs to resolved GHCR `@sha256:` digests (`linux` in `maker`, `oldest` in `player`, `play`/`installers`/`checks`/`suite` in `ci`, with `.github/actions/ci-setup` in `play` for Linux vendor/license parity and `sync_guides.ts --check` in `checks`) | Slice 2a | Full `release.yml` run executes zero `apt-get` calls and zero Docker builds, passes `oldest` (glibc 2.31, cold install), `play` (non-bare Linux vendor parity + `--smoke`), `installers`, `checks` (`sync_guides.ts --check`), and `suite`; local `bun tools/release.ts package --container --pull` and clean fallback pass; PR-local container build proof passes for a simulated Blood/Dockerfile change | planned |
| 3 | Update `tools/test_changed.ts` (`--json`, `REACHES_NOTHING` for `site/`, `skills/`, `.github/`) and `tools/test_shard.ts` (`--packages` dynamic sharding); add `.github/workflows/ci.yml` (`plan`, `checks`, dynamic `test`, `pr-image-check`, Ring-2/tooling `windows-native` + `macos-native`, every-3-day schedule); delete `.github/workflows/adrs.yml` | Slice 2b | Docs-only PR skips builds/tests (< 30s); `games/ragball/assets` PR runs `site/build.ts` + Ragball tests; typical code PR dynamically shards only reached packages (< 3m); Ring-2 PR passes both `windows-native` and `macos-native` (including `voice_native` native/sandbox proof); 3-day scheduled run passes full suite + Ragball + `sync_guides.ts --check` + Win/Mac | planned |
| 4 | Add `tools/release.ts candidate` and `ship <run-id> <version>`; delete `.github/workflows/caches.yml`, `tools/ci_caches.ts`, `tools/ci_caches.test.ts`; bump `VERSION` to `0.0.2` with `docs/UPGRADE.md` entry and ship `0.0.2` via this pipeline | Slice 3 | `bun test ./tools/` and `bun tools/check_adrs.ts --main` pass; `0.0.2` ships from one `release.yml` run followed by `publish.yml`; `install.sh` installs `0.0.2` from `sausage-engine.org`; total GHA cache stays < 250 MB | planned |

## Alternatives considered

- **Keep caching `build/test-db` in GHA with pruning (`.github/workflows/caches.yml`):** Uploads 1.89 GB per `main` commit, saves 0s on the release critical path (bounded by Windows/macOS), and adds janitor complexity. If incremental Blood compilation is ever needed in CI later, a persistent self-hosted runner or remote build cache is the right layer — not GitHub's 10 GB zip cache.
- **Keep tag-first releases and skip dry runs:** Avoids building twice, but any code failure leaves a public tag on an unreleased commit.
- **Let a pushed tag fetch artifacts from an earlier green run:** Builds once, but makes pushing a tag unpredictable (1 minute vs. 10+ minutes depending on history).
- **Use `docker/build-push-action` with `cache-from: type=gha` instead of GHCR:** Shares the same 10 GB repo cache cap and 7-day TTL as `actions/cache`, reintroducing eviction.
- **Self-hosted runners from day one:** Would remove macOS runner queuing and allow persistent Blood caches, but adds machine upkeep, public-PR security hardening, and single-host availability risk. GHCR + build-once/tag-last solves most of the pain with zero infrastructure; [tools/mac.ts](../../tools/mac.ts) (`remote USER@HOST`) or a self-hosted Mac runner remains a clean drop-in later if macOS queues stay painful.
- **Run Windows and macOS on every PR:** Adds 6–10 minutes and macOS queue pressure to docs and pure-Blood PRs that cannot break platform FFI. Path-gating Windows/macOS to Ring 2/tooling changes plus 3-day schedule and releases keeps everyday PRs fast.

## Limits & risks

- **Pre-mortem: wrong candidate run is published.** Someone copies an older run ID. *Mitigation:* both `publish.yml` and `release.ts ship <run-id> <version>` require typing `version` explicitly, verify `VERSION` at `head_sha`, print the commit SHA, and never auto-pick the latest run.
- **Pre-mortem: `GITHUB_TOKEN` cannot create a tag or push to GHCR.** *Mitigation:* Slice 1 tests cross-run artifact download (`actions: read`), tag creation, and Pages deploy in a scratch repo; Slice 2a configures and verifies `ghcr.io/precogg/` public package visibility and `packages: write`. If `publish.yml` itself had to be fixed on `main` after a green run, a maintainer pushing `vX.Y.Z` to `head_sha` by hand satisfies the tag check and unlocks publishing without rebuilding.
- **Pre-mortem: Mesa software Vulkan (`llvmpipe`) or non-root UID breaks inside `sausage-ci` Docker on GitHub Actions.** *Mitigation:* Slice 2a's acceptance proof runs `render_proof`, `storage_tests`, `hostile_tests`, and `install_ps1.test.ts` inside `sausage-ci` on GitHub Actions before Slice 2b touches `release.yml`.
- **Pre-mortem: GitHub pauses scheduled workflows after 60 days without repo activity, or delays a cron run.** *Mitigation:* 3-day cadence gives 2× margin against 7-day cache TTL; if Windows/macOS caches ever expire cold, rebuilding once costs ~3.5–7 min on that single runner (never a parallel storm).
- **GitHub's macOS runner queue remains outside our control.** Building once instead of twice and supporting single-job re-runs halves exposure and avoids wasted Linux/Windows rebuilds.
- **Candidate artifacts expire after 14 days.** A candidate unpublished for > 14 days must be rebuilt from `main`.
- **Thin evidence:** `llvmpipe` Vulkan execution inside a GitHub Actions `container:` job, GHCR org package visibility/write permissions for `precogg`, and `GITHUB_TOKEN` tag creation across workflow commits have not yet been executed on this repository; all three are explicit acceptance proofs in Slices 1 and 2a.

## As built
