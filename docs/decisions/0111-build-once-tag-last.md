# ADR 0111: Fast CI, Prebuilt Containers, and Build-Once Releases

- **Date:** 2026-12-27
- **Status:** Accepted
- **Accepted:** 2026-12-27, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0053](0053-scripts-in-bun.md), [ADR 0054](0054-compatibility-matrix.md), [ADR 0056](0056-testing-what-changed.md), [ADR 0104](0104-releases-versioning-and-installation.md)
- **Amends:** [ADR 0104](0104-releases-versioning-and-installation.md), section 7 (what starts `release.yml`, how Linux release containers are fetched, and what has to hold before publishing)

## Open questions (all answered on 2026-12-27 as recommended)

1. **Publish with a command of its own, or at the end of the run that builds?** A command of its own (`publish.yml`) lets a maintainer inspect a green candidate run first and avoids rebuilding when a trial passes. An input `publish: true` on `release.yml` is one step less, but must be chosen before anybody knows whether the build is green. *(Recommended: a command of its own.)*
2. **Keep the GitHub `release` environment manual approval gate?** [ADR 0104](0104-releases-versioning-and-installation.md) puts an environment `release` on `publish` so an approver checks `bun tools/compat.ts` and the latest `dev_proof` of the commit before publishing ([release.yml](../../.github/workflows/release.yml)). Removing the `release` environment removes GitHub's enforced mid-workflow approval pause; instead, publication itself requires manual `publish.yml` dispatch naming both a green run ID and explicit version, and both `bun tools/release.ts ship` and `publish.yml`'s job summary print the candidate commit's `compat.ts` status and `dev_proof` reminder (and the `release` environment had no protection rules configured when `0.0.1` shipped). *(Recommended: remove it.)*
3. **Scope of Windows and macOS checks on pull requests:** Answered on 2026-12-27 by the user — run Linux-only fast CI by default on PRs, trigger targeted Windows/macOS checks on PRs that touch Ring 2 native packages or installer/build tooling, and run cross-platform verification on releases and the scheduled run. Amended on 2026-12-28 by the user: macOS is optional on PRs, as GitHub cancelled three Mac jobs in one day for lack of runners. It still runs there, but `ci-ok` does not wait for it; on `main`, the scheduled run and releases it has to pass.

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
   - Release-cutting steps (`release.ts check`, checking `docs/UPGRADE.md`, triggering a candidate, verifying `compat.ts`, invoking publish, and bumping `VERSION`) are unassisted, and `release-site` revocations pushed manually do not trigger a Pages workflow deploy.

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

Build and publish three public container images under `ghcr.io/precogg/` via `.github/workflows/images.yml` (reusable `workflow_call` + `workflow_dispatch`; standalone `push` trigger exists in Slice 2a and is retired in Slice 3 once `ci.yml` calls `images.yml` on `main`, preventing duplicate builds):

| Image | Base | Contents | Recipe-hash inputs |
| --- | --- | --- | --- |
| `ghcr.io/precogg/sausage-ci` | `ubuntu:24.04@sha256:...` (`tools/ci/Dockerfile`) | Non-root user `runner` (UID/GID `1001`); `clang`, `lld`, `gcc`, `g++`, `cmake`, `ninja-build`, `pkg-config`, `git`, `curl`, `ca-certificates`, `openssl`, `unzip`, `libarchive-tools` (`bsdtar`), pinned `pwsh` (SHA-256 verified), `mesa-vulkan-drivers`, `libvulkan1`, `ffmpeg`, X11/Wayland/EGL/DRM/GBM/ALSA/Pulse/DBus/udev dev headers, pinned `bun`, pinned `blood`; pre-fetched Blood `pkgs` in `/opt/sausage-pkgs` (`0755`); prebuilt static libs **including `jolt_shim`** in `/opt/sausage-vendor/install` (`0755`) | `tools/ci/Dockerfile`, `tools/build_deps.ts`, `tools/lib/{sources,licenses,run}.ts`, `tools/licenses/gcc-runtime.txt`, `packages/jolt/csrc/**`, Blood `toolchain` pin from `workspace.blood`, `package.lock` |
| `ghcr.io/precogg/sausage-release-player` | `debian:11@sha256:...` (`player` stage of [tools/release/Dockerfile](../../tools/release/Dockerfile)) | Non-root user `runner` (UID/GID `1001`); Debian 11 (`glibc 2.31`), LLVM 19, pinned `blood`, pinned `bun` (no prewarmed Blood `pkgs` or `vendor`, preserving cold first-time user verification) | `tools/release/Dockerfile` |
| `ghcr.io/precogg/sausage-release-maker` | `maker` stage of [tools/release/Dockerfile](../../tools/release/Dockerfile) | `player` + `gcc`, `g++`, `ninja-build`, `pkg-config`, Linux dev headers, pinned `cmake`, plus prebuilt static libs **including `jolt_shim`** in `/opt/sausage-vendor/install` (`0755`) | `tools/release/Dockerfile`, `tools/build_deps.ts`, `tools/lib/{sources,licenses,run}.ts`, `tools/licenses/gcc-runtime.txt`, `packages/jolt/csrc/**` |

- **Build context, `.dockerignore`, and stub workspace for `blood pkg fetch`:** `sausage-ci` and `sausage-release-maker` build with the repository root as Docker context and a strict `.dockerignore` admitting only `tools/ci/Dockerfile`, `tools/release/Dockerfile`, `tools/build_deps.ts`, `tools/lib/{sources,licenses,run}.ts`, `tools/licenses/gcc-runtime.txt`, `packages/jolt/csrc/**`, and `package.lock`.
  - Both images run `bun tools/build_deps.ts --with voice` during build (which stages `tools/licenses/gcc-runtime.txt` via `stageJolt()`) and copy `vendor/install` to `/opt/sausage-vendor/install`.
  - To prefetch Blood packages without copying all 71 workspace packages into the Docker context, `tools/ci/Dockerfile` writes a minimal stub `workspace.blood` containing `members: []` and the pinned `toolchain` line alongside the real `package.lock`, runs `blood pkg fetch`, and copies the resulting `pkgs` directory to `/opt/sausage-pkgs`. Hashing only the `toolchain` line (not all of `workspace.blood`) ensures adding a workspace member never invalidates the image.
- **Immutable OCI `@sha256:` resolution & `blood-<BLOOD>` alias:** Recipe-hash tags (`<hash16>`) are lookup keys, not content digests.
  - Whenever `images.yml` pushes a new `sausage-ci:<hash16>` from `refs/heads/main`, it also updates the convenience tag `ghcr.io/precogg/sausage-ci:blood-<BLOOD>` to that same manifest.
  - At the start of every `ci.yml` and `release.yml` run, the image/plan step resolves each required tag to its immutable **`ghcr.io/precogg/<image>@sha256:<digest>`** reference and passes that digest to all downstream jobs. `release.yml` records the resolved `maker` and `player` digests in its job summary and candidate manifest.
- **Reusable `images.yml` permissions, concurrency, and exhaustive PR routing:**
  - `images.yml` defines **one always-running job** (`resolve`) with step-level `if:` guards (never job-level `if:`, avoiding skipped jobs in `release.yml`), guarded by per-recipe concurrency (`images-<recipe-hash>`) and a second registry-existence check before building so concurrent triggers never double-build.
  - Trusted `main` callers (`release.yml` on `refs/heads/main`, `ci.yml` on `push`/`schedule` on `main`, and `workflow_dispatch` on `main`) call `images.yml` with explicit caller permissions `contents: read` and `packages: write`; the push step itself checks `github.ref == 'refs/heads/main'`. Non-`main` dispatches and PRs never get `packages: write`.
  - On `pull_request`, `ci.yml` does **not** call `images.yml`; instead, `plan` (read-only: `contents: read`, `packages: read`, `actions: read`) routes every PR exhaustively:
    1. **Exact `sausage-ci:<hash16>` exists in GHCR:** resolve to `@sha256:` and run normal `checks` + `test`.
    2. **Same `tools/ci/Dockerfile` and same `BLOOD` pin, but changed `tools/build_deps.ts`, `tools/lib/{sources,licenses,run}.ts`, `tools/licenses/gcc-runtime.txt`, `packages/jolt/csrc/**`, or `package.lock`:** resolve `sausage-ci:blood-<BLOOD>` to `@sha256:` and run normal `checks` + `test` (seeding unchanged libraries and incrementally rebuilding only changed deps / fetching updated `package.lock` entries).
    3. **`tools/ci/Dockerfile` or `BLOOD` pin changed:** run self-contained `pr-image-check` on `ubuntu-24.04` that builds `tools/ci/Dockerfile` locally (`docker build`) and runs a **fixed image smoke suite** inside that fresh container (`render_proof`, `packages/sdl3` `storage_tests`, `packages/cook` `hostile_tests`, `tools/install_ps1.test.ts`, `bun test ./tools/`, plus any reached packages). On `push` to `main` touching `tools/ci/Dockerfile` or `BLOOD`, `ci.yml` runs the same fixed image smoke suite against the newly pushed image so a broken Mesa/container change can never silently land.
    4. **`tools/release/Dockerfile` changed (PR or `push` to `main`):** run dedicated `release-container-check` on `ubuntu-24.04` executing `bun tools/release.ts package --container` to prove `maker`, `player`, and `glibc 2.31` verification directly.
- **Non-root container execution, `--init`, and reusable `.github/actions/ci-setup`:**
  - Every Linux job container sets `options: --init --user 1001:1001`: `--init` ensures PID 1 reaps zombies (avoiding `stop.blood` treating zombies as live processes), and UID/GID `1001:1001` matches GitHub's `ubuntu-24.04` checkout owner so `git` works with zero dubious-ownership errors and permission-sensitive tests (`packages/sdl3/src/storage_tests.blood`, `packages/cook/src/hostile_tests.blood`) actually execute instead of taking their root early-exit. (Slice 2a verifies checkout, `GITHUB_OUTPUT`/`GITHUB_PATH` command-file writes, artifact upload/download, and persisted `HOME`/`XDG_CACHE_HOME` across steps on all 3 images; if GitHub ever changes the runner UID, a documented fallback probes `stat -c %u:%g` on `$GITHUB_WORKSPACE`.)
  - Every `sausage-ci` job (`checks`, `test`, `suite`, `play`, `installers`) invokes one shared composite action `.github/actions/ci-setup` that: (1) creates private `0700` `HOME=/tmp/sausage-home` and `XDG_CACHE_HOME=/tmp/sausage-cache` owned by UID `1001` and exports them via `$GITHUB_ENV` so they persist across steps, (2) asserts required executables (`clang`, `lld`, `g++`, `cmake`, `ninja`, `git`, `curl`, `openssl`, `pwsh`, `bsdtar`, `bun`, `blood`), (3) copies `/opt/sausage-pkgs` into `$XDG_CACHE_HOME/blood/v1/pkgs` (`0700`) and runs `blood pkg fetch`, and (4) runs `bun tools/build_deps.ts --with voice` with `SAUSAGE_VENDOR_SEED=/opt/sausage-vendor/install`.
  - Update [install_ps1.test.ts](../../tools/install_ps1.test.ts) to **fail** (instead of silently skipping) when `CI=true` on Linux and either `pwsh` or `bsdtar` is missing.
- **`SAUSAGE_VENDOR_SEED` & sound dependency stamps in [build_deps.ts](../../tools/build_deps.ts):**
  - Extend `startFromMainCheckout()` to seed `vendor/install` from `SAUSAGE_VENDOR_SEED` when `vendor/install` does not exist yet (preserving timestamps, validating every stamp).
  - Include effective compiler identity + version output, target architecture, `MACOSX_DEPLOYMENT_TARGET` (on macOS), and a hash of the build recipe (`tools/build_deps.ts`, `tools/lib/sources.ts`, `tools/lib/licenses.ts`, `tools/lib/run.ts`) in **every** `step()` upstream stamp — preventing restored caches from silently reusing stale archives when helper logic (such as `sodiumFileFlags`) changes.
  - Add a full-input stamp to `buildJoltShim()` hashing those same toolchain/recipe inputs plus CMake/STL flags, `Jolt` stamp + installed Jolt CMake config, and all files under `packages/jolt/csrc/**`; require output archive existence, delete the stamp before building, write it after install, and keep `--shim-asan` completely separate.
  - Result: warm `build_deps.ts --with voice` takes **< 1s** when unchanged, and **~3s** when only `packages/jolt/csrc` changes.
- **Single CI execution path vs. local [container.ts](../../tools/lib/container.ts):**
  - In `release.yml`, `linux` runs directly in `container: ${{ needs.images.outputs.maker_digest }}` (`options: --init --user 1001:1001`, failing loudly if unavailable — never silently falling back to a local Docker build in CI), and `oldest` runs directly in `container: ${{ needs.images.outputs.player_digest }}` (`options: --init --user 1001:1001`, cold `HOME` with no prewarmed Blood `pkgs` or `vendor`).
  - [container.ts](../../tools/lib/container.ts) remains for local developer invocations (`bun tools/release.ts package --container [--pull]` and `verify --container [--pull]`, adding `--pull` to [release.ts](../../tools/release.ts)), updated to use the repository root as Docker build context (`ROOT`) with `-f tools/release/Dockerfile`. When `--pull` or `SAUSAGE_RELEASE_{MAKER,PLAYER}_IMAGE` is given, it pulls the GHCR image; otherwise it runs local `docker build` (which works offline only if the local image/layers are already cached). When `only === "try"`, `inContainer` runs `player` only and never builds `maker` or runs `build_deps.ts`.
  - **Preserving Linux vendor/license parity:** `play` runs `.github/actions/ci-setup` (populating `packages/*/vendor/` in < 1s from seed) before `bun tools/release.ts verify build/dist/sausage-*.tar.gz --any-glibc`, so `same()` in [verify.ts](../../tools/lib/verify.ts) is non-bare and verifies Linux headers, package mappings, and `stdc++`/`gcc_eh` licenses while keeping `--any-glibc`.
- **Version check integration:** Add `tools/ci/Dockerfile` and `.github/workflows/ci.yml` to `FETCHED` in [release.ts](../../tools/release.ts) (and update [ARCHITECTURE.md](../ARCHITECTURE.md) §3.1) so `bun tools/release.ts check` keeps `BLOOD` synchronized everywhere.

### 2. Cache Policy — Stay Under 250 MB (< 3% of GitHub's Default 10 GB Cap)

- **Delete multi-GB Blood incremental caches on GitHub-hosted runners:**
  - Remove `build/test-db` caching (`release-tests-*`, 1.89 GB/commit) and the `caches` cleanup job from [release.yml](../../.github/workflows/release.yml).
  - Remove `mac-blood-*` caching (2.7 GB/run) and the `caches` cleanup job from [macos.yml](../../.github/workflows/macos.yml).
- **Keep only tiny, high-leverage caches (prefer `main`-only writes so every branch/PR can read them):**
  - Windows native deps (`vendor/install`): ~6 MB — key `native-Windows-X64-<toolchain>-<hash(build_deps,sources,licenses,run)>` with `restore-keys: native-Windows-X64-<toolchain>-` (omitting `packages/jolt/csrc/**` from the key so shim edits restore SDL3/Jolt/Opus; per-dependency recipe+compiler stamps prevent silent reuse of stale archives on recipe changes).
  - macOS native deps (`vendor/install`): ~5 MB — unified key `native-macos15-ARM64-<hash(build_deps,sources,licenses,run)>` with `restore-keys: native-macos15-ARM64-` shared by `release.yml`, `ci.yml`, and [macos.yml](../../.github/workflows/macos.yml) (noting GitHub Actions ref-scoping: `main` writes the shared baseline; branches read `main`'s cache).
  - Blood external packages (`~/.cache/blood/v1/pkgs` on macOS, `%LOCALAPPDATA%\blood\cache\v1\pkgs` on Windows, keyed on `package.lock`): ~5 MB each.
  - `setup-bun` cache on Windows and macOS only (~145 MB); Linux container jobs use baked-in `bun`, and Linux host-only jobs (`plan`, `publish`) pass `no-cache: true` to `oven-sh/setup-bun`.
  - Total steady-state repo cache: **~170–220 MB** (best-effort acceleration; cold fallback stays bounded to a single job).
- **3-day keepalive schedule:** Run `ci.yml` on `schedule: cron: "0 6 */3 * *"` (every 3 days, giving 2× margin against GitHub's 7-day idle eviction and delayed/dropped cron runs). Scheduled runs execute the full sharded Linux suite, `games/ragball`, `sync_guides.ts --check`, and the Windows + macOS native checks (refreshing their 5–6 MB caches).
- **Retire the cache janitor:** After Slice 1 deletes the large caches (and performs a one-time clear of legacy `release-tests-*` / `mac-blood-*` entries), Slice 4 deletes `.github/workflows/caches.yml`, `tools/ci_caches.ts`, and `tools/ci_caches.test.ts`.

### 3. Fast Everyday CI (`ci.yml`, Replacing `.github/workflows/adrs.yml`)

Create `.github/workflows/ci.yml` on `pull_request`, `push` to `main`, `schedule` (every 3 days), and `workflow_dispatch`:

- **Concurrency & diff-base consistency:**
  - `pull_request`: `group: ci-pr-${{ github.event.pull_request.number }}`, `cancel-in-progress: true`; diff base is `merge-base(base.sha, HEAD)..HEAD`.
  - `push` on `main`: `group: ci-main`, `cancel-in-progress: false`; `plan` (with `actions: read`) looks up the **last successful `ci.yml` commit on `main`** as diff base, validating it is an ancestor of `HEAD` and falling back to full suite if no prior green run exists or on non-ancestor force push (so queued/rapid merges never skip intermediate commits).
  - `schedule`: dedicated `group: ci-schedule`, `cancel-in-progress: false` (always runs full suite + Ragball + guides + Win/Mac).
- **Step 1 — `plan` job (host `ubuntu-24.04`, `fetch-depth: 0`, `setup-bun` with `no-cache: true`, `permissions: { contents: read, packages: read, actions: read }`):**
  - Produces one canonical JSON plan (handling deletions and both sides of renames) reused by every downstream job.
  - Runs `bun tools/check_adrs.ts` (`--main` on push to `main`), replacing `.github/workflows/adrs.yml`.
  - **Strict `docs_only` allowlist:** `docs_only = true` **only** when every changed file matches `^docs/` or `^[^/]+\.md$`. Any change to `games/`, `site/`, `compat/`, `skills/`, `tools/`, `.github/`, `packages/`, `examples/`, `shaders/`, `VERSION`, `workspace.blood`, `package.lock`, or an unknown path is **not** `docs_only`. Docs-only PRs stop after `plan` (~15s total, matching [AGENTS.md](../../AGENTS.md)).
  - **Reachability & non-empty dynamic sharding:** Update [test_changed.ts](../../tools/test_changed.ts) (`REACHES_NOTHING` adds `site/`, `skills/`, `.github/` since each has dedicated routing; add `--json` output listing reached packages and which ones actually contain tests) and [test_shard.ts](../../tools/test_shard.ts) (accept `--packages <list>` and calibrate cost weights from hosted-runner measurements):
    - Count **only test-bearing packages** (packages matching `^test "` in source). If `test_bearing == 0`, skip the `test` matrix cleanly (0 shards — never spawning a failing empty shard).
    - When `examples/render_proof` is reached, reserve it in its own dedicated shard (1 shard) and assign the remaining test-bearing packages to `min(5, ceil(remaining_cost / 180), remaining_test_bearing_count)` shards (total `1..6` shards, strictly `<= test_bearing` so empty shards are impossible).
  - **Explicit path-to-check routing:**
    - `site/**`, `games/ragball/assets/**`, or `VERSION` → `run_site = true` (`bun site/build.ts`).
    - `games/**` or any engine package reached → `run_ragball = true` (`cd games/ragball && ../../build/sausage test`).
    - `skills/sausage/**`, `packages/cli/**`, or **whenever `build/sausage` is built** (because `guide.blood` interpolates engine constants like `platform.MAX_UNORDERED`) → `run_guides_check = true` (`bun tools/sync_guides.ts --check`).
    - Any tool/lib/workflow file (`tools/**`, `.github/**`) → `run_tools_tests = true` (`bun test ./tools/`).
    - **Cross-platform native/tooling matrix (`platform_native`):** Trigger `windows-native` and `macos-native` whenever changed files touch **any of the 11 Ring 2 packages** (`packages/{jolt,sdl3,audio,net,steam,voice_native,host,guest,runner,net_dev,voice_dev}/**`), `workspace.blood`, `package.lock`, `tools/{build_deps,mac,release}.ts`, `tools/install/**`, `tools/lib/**`, or `tools/licenses/gcc-runtime.txt` (and on the 3-day schedule):
      - **macOS (`macos-15`, has Metal GPU):** `blood test` on affected testable native packages (`sdl3`, `audio`, `jolt`, `net`, `net_dev`, `runner`, `steam`, or all 7 on shared tooling changes).
      - **Windows (`windows-2025`, headless — no Vulkan GPU driver, shaders lack DXIL):** `blood test` on the defined headless Ring 2 subset (`jolt`, `audio`, `net`, `net_dev`, `steam`, plus non-GPU tests in `packages/runner` and `packages/sdl3` excluding GPU-session tests such as `session_tests.blood` and `tape_part_tests.blood` via a `--skip-tag gpu` tag or explicit filter) PLUS `blood check` / compile-check of full `packages/sdl3` and `packages/runner`.
      - **`voice_native` / `voice_dev`** (no direct Blood unit tests): run `bun packages/voice_native/tests/native.ts` and `blood run --release examples/sandbox_voice` (matching [compat/checks.toml](../../compat/checks.toml)) on both platforms.
      - **`host` / `guest`** (actual consumer is `packages/runner`): compile `packages/runner` and run its bridge tests (`packages/runner/src/modules_tests.blood`) on both platforms.
      - **`tools/install/**`:** on macOS run `bun test ./tools/install_script.test.ts`; on Windows package an archive (`bun tools/release.ts package --dirty --out dist`) and run `SAUSAGE_ARCHIVE=<zip> bun test ./tools/install_ps1.test.ts` so real Windows installation executes instead of skipping.
      - **Shared build tooling (`build_deps.ts`, `tools/lib/**`, `tools/release.ts`, `tools/mac.ts`, `workspace.blood`, `package.lock`):** run `bun tools/build_deps.ts --with voice`, `bun test ./tools/`, and the platform native subset above on both Windows and macOS.
- **Step 2 — `checks`, `test`, `pr-image-check`, `release-container-check`, `windows-native`, `macos-native`, and final `ci-ok` aggregator:**
  - `checks` (`fetch-depth: 0`, including tags so `release.ts check` is never masked by shallow clones): runs `.github/actions/ci-setup`, `bun tools/release.ts check`, `blood check`, `blood lint`, and triggered `tools` tests, `site/build.ts`, `build/sausage` + `sync_guides.ts --check`, and `games/ragball` tests.
  - `ci-ok` (`if: always()`, `needs: [...]`): fails if any required job failed or was unexpectedly skipped, providing one clean branch-protection status check. It leaves out `macos-native` (question 3).

### 4. Build-Once Release Candidate (`release.yml`)

Refactor [release.yml](../../.github/workflows/release.yml) to build and verify a release candidate and **nothing else**:

- **Triggers:** `workflow_dispatch` only. Remove `push: tags: ["v*"]`, `publish`, `site`, `caches`, the tag-name check, and `SAUSAGE_PUBLIC`.
- **No skipped jobs:** No job in `release.yml` may have a conditional `if:` that can skip it. "Green" means the entire run succeeded.
- **Jobs in `release.yml`:**
  - `images` (reusable `images.yml` call with `contents: read`, `packages: write`): resolves (or builds on `main` if missing) immutable `@sha256:` digests for `sausage-ci`, `sausage-release-maker`, and `sausage-release-player`.
  - `linux` (`needs: images`, `container: sausage-release-maker@sha256:...`, `options: --init --user 1001:1001`, `fetch-depth: 0`): seeds `vendor/install` (< 1s), runs `blood pkg fetch`, `bun tools/release.ts package --out dist`, uploads `linux` artifact (`retention-days: 14`), and outputs its artifact ID and SHA-256 digest.
  - `oldest` (`needs: [images, linux]`, `container: sausage-release-player@sha256:...`, `options: --init --user 1001:1001`, cold `HOME`): downloads `linux` artifact, runs `bun tools/release.ts verify build/dist/sausage-*.tar.gz --no-gpu` (`glibc 2.31`, clean cold install/build; ~1.2 min).
  - `play` (`needs: [images, linux]`, `container: sausage-ci@sha256:...`, `options: --init --user 1001:1001`): runs `.github/actions/ci-setup` (populating `packages/*/vendor/` in < 1s so `same()` verifies Linux headers and `stdc++`/`gcc_eh` licenses), downloads `linux` artifact, runs `bun tools/release.ts verify build/dist/sausage-*.tar.gz --any-glibc` (live reload + Mesa Vulkan `--smoke`; ~2.5 min).
  - `installers` (`needs: [images, linux]`, `container: sausage-ci@sha256:...`, `options: --init --user 1001:1001`): runs `.github/actions/ci-setup`, downloads `linux` artifact, runs `install_script.test.ts` and `install_ps1.test.ts` (`pwsh` + `bsdtar` enforced; ~2 min).
  - `windows` (`windows-2025`, warm 6 MB native cache + sound stamps, `fetch-depth: 0`): `package --out dist --verify --no-gpu` + `install_ps1.test.ts`, uploads `windows` artifact and outputs its artifact ID and digest (~5.5 min).
  - `macos` (`macos-15`, warm 5 MB native cache + sound stamps, `fetch-depth: 0`): `package --out dist --verify` + `install_script.test.ts`, uploads `macos` artifact and outputs its artifact ID and digest (~6 min).
  - `checks` (`needs: images`, `container: sausage-ci@sha256:...`, `options: --init --user 1001:1001`, `fetch-depth: 0`): `.github/actions/ci-setup`, `release.ts check`, `blood check`, `blood lint`, `check_adrs --main`, `blood build packages/cli -o build/sausage`, `bun tools/sync_guides.ts --check`, `bun test ./tools/`, `bun site/build.ts`, `cd games/ragball && ../../build/sausage test` (~3.5 min).
  - `suite` (`needs: images`, 6 shards in `sausage-ci@sha256:...`, `options: --init --user 1001:1001`, `.github/actions/ci-setup`, no `build/test-db` cache; ~3.5 min).
  - `manifest` (`needs: [images, linux, oldest, play, installers, windows, macos, checks, suite]`): writes and uploads `candidate-manifest` (`retention-days: 14`) binding `head_sha`, `version`, `maker`/`player` OCI digests, and the exact verified producer artifact IDs and digests from `linux`, `windows`, and `macos` (preserving inherited outputs across partial re-runs).
- **Partial retries:** When a transient runner failure occurs (e.g., macOS queue drop), **Re-run failed jobs** retries only the failed job and `manifest`, keeping passing platform archives intact.

### 5. Tag-Last Idempotent Publish (`publish.yml`), Site Redeploy, & Release Ergonomics

Create `.github/workflows/publish.yml` (`workflow_dispatch` with inputs `run`, `version`, and optional `mode: publish | deploy-site`, defaulting to `publish`) under **workflow-level concurrency**:

```yaml
concurrency:
  group: release-stable
  cancel-in-progress: false
```

```sh
gh workflow run release.yml --ref main
gh workflow run publish.yml --ref main -f run=<RUN_ID> -f version=0.0.2
# After manually pushing a revocation commit to release-site:
gh workflow run publish.yml --ref main -f mode=deploy-site
```

Split `publish.yml` into two least-privilege jobs sharing that workflow-level concurrency lock:
- **`publish` job** (`if: inputs.mode == 'publish'`, `fetch-depth: 0` with tags, `setup-bun` `no-cache: true`, `permissions: { contents: write, actions: read }`): executes publication and updates `release-site`, emitting the exact `release-site` commit SHA (`site_sha`).
- **`site` job** (`needs: publish`, `if: always() && (inputs.mode == 'deploy-site' || needs.publish.result == 'success')`, `permissions: { contents: read, pages: write, id-token: write }`, `environment: { name: github-pages, url: ${{ steps.deploy.outputs.page_url }} }`): checks out the **current tip of `release-site`** directly (verifying it equals `site_sha` when called after `publish` and failing if `release-site` has advanced ahead of an old retried job!), uploads that tip as the Pages artifact, and runs `actions/deploy-pages`. An older run's retried `site` job can therefore **never** deploy an obsolete `stable.json` or undo a newer release or revocation, and `mode=deploy-site` enables deploying manual revocations pushed to `release-site`.

#### Pre-flight checks & authoritative checkout (`tools/release.ts publish`)

`publish` runs trusted publisher code from `main`, checks out a detached worktree at the candidate's `head_sha` to read **all release-derived inputs** (`VERSION`, `workspace.blood`, `released_at` commit timestamp, `docs/UPGRADE.md`, `tools/install/install.{sh,ps1}`, and `site/` + `games/ragball/assets` for [site/build.ts](../../site/build.ts)), prints `bun tools/compat.ts` status for `head_sha` + a `dev_proof` note in the job summary, and fails closed before mutating anything unless **all** hold:

1. **Publisher ref:** `publish.yml` is running on `refs/heads/main`.
2. **Candidate run validity:** `run` belongs to `release.yml` in this repository, was triggered by `workflow_dispatch` on `main`, has `status == "completed"` and `conclusion == "success"`, and every expected job (including `manifest`) succeeded with none skipped. Re-check run state immediately before mutation.
3. **Commit & version match:** `head_sha` is an ancestor of `main` (`git merge-base --is-ancestor`), `VERSION` at `head_sha` equals the typed `version`, and `release.ts check` passes on `head_sha`.
4. **Revocation & existing-manifest check before public mutation:** Fetch `release-site`. Confirm `version` is not in `stable.json`'s `revoked_versions`. If `release/versions/v<ver>.json` already exists, verify its candidate-derived fields agree with the candidate before mutating anything public; fail closed on any disagreement.
5. **Verified producer artifact binding:** Download `candidate-manifest` from `run`, fetch the exact artifact IDs named for `linux`, `windows`, and `macos` into separate directories (`dist/linux/`, `dist/windows/`, `dist/macos/` — never `merge-multiple: true`), reject missing/expired artifacts, verify GitHub's artifact digests, confirm each directory contains **exactly one** canonical archive `sausage-<ver>-<target>.<ext>` matching its job's `SHA256SUMS.txt` (rejecting extra/unexpected archives), copy the three archives into `dist/`, and regenerate the aggregate `SHA256SUMS.txt` and `v<ver>.json` via `describe(candidateWorktree, "dist", { required: ["linux-x86_64", "windows-x86_64", "macos-arm64"] })` in [package.ts](../../tools/lib/package.ts). *(Exception for post-14-day public resume below: when resuming steps 5–6 for an already-public release whose workflow artifacts expired, verify from the public GitHub Release assets directly as long as tag `v<ver>` points to `head_sha` and the public `SHA256SUMS.txt` and 3 archives self-verify.)*
6. **Workflow match & tag state:** If tag `v<ver>` already exists, it must point to `head_sha`. While tag `v<ver>` does **not** yet exist, `.github/workflows/**` at `head_sha` must match `main` (if `publish.yml` had to be fixed on `main` after a green candidate, a maintainer pushing `v<ver>` to `head_sha` by hand satisfies the tag check and authorizes resuming).
7. **Three explicit release pre-flight states:**
   - **Absent:** proceed from step 1 (create draft).
   - **Existing draft:** allowed **only** if `target_commitish` matches `head_sha` and no unexpected extra assets are present (missing expected assets are allowed during recovery); sync release notes from `docs/UPGRADE.md` at `head_sha`, upload expected assets (`--clobber` on draft only), and verify the exact 4-asset set (`3 archives + SHA256SUMS.txt`) before tagging.
   - **Existing public release:** allowed **only** if its tag/`target_commitish` points to `head_sha` and its exact asset set (names, sizes, and SHA-256 digests) matches the candidate's `dist/` — in which case resume at step 5 (warn, do not fail, if release notes prose was manually edited after publication). Any mismatch in commit, asset set, or bytes fails closed immediately; public assets are **never** clobbered.

#### Publish order (idempotent across failure at any step 1–6)

1. Create (with `--draft --target <head_sha>`) or reuse the verified draft release for `vX.Y.Z`, syncing release notes from `docs/UPGRADE.md` at `head_sha` and uploading the three archives + aggregate `SHA256SUMS.txt` (`--clobber` only while draft).
2. Verify that GitHub's stored draft contains the exact 4-asset set matching the candidate's `dist/` sizes and SHA-256 digests.
3. Create tag `vX.Y.Z` on `head_sha` (no-op if already on `head_sha`; fail if elsewhere).
4. Make the draft release public (`gh release edit vX.Y.Z --draft=false`).
5. Download every archive and `SHA256SUMS.txt` **without authentication** (`env -u GH_TOKEN curl`) and verify `cmp` + `sha256sum -c`.
6. Check out `release-site` into `siteDir`, and determine whether the candidate is the latest version named by `stable.json` after the merge:
   - In [site.ts](../../tools/lib/site.ts), check whether `release/versions/v<ver>.json` already exists **before** incrementing `sequence`.
   - If it exists, reconstruct the expected manifest using the existing file's `sequence` and `revoked_versions` and compare all candidate-derived fields (`schema_version`, `version`, `blood_toolchain`, `tag`, `released_at`, `notes_url`, `targets`). On match, leave `versions/v<ver>.json` and `stable.json` unchanged; on mismatch, fail closed.
   - **Protect homepage and installers from older-version rollbacks:** run `bun site/build.ts <siteDir>` (from the `head_sha` worktree) and copy `install.sh` / `install.ps1` **only** when `stable.json` after `addToSite` names `<ver>` (i.e., a new latest release, not a retry or backfill behind a newer `stable.json`). When retrying or backfilling an older version after a newer release, leave `index.html`, static site assets, `install.sh`, `install.ps1`, and `stable.json` untouched!
   - Commit and push `release-site` **only if** `git status --porcelain` has changes (no empty commit on retry), and pass the resulting `release-site` tip SHA to the `site` job for Pages deployment.

#### Local 2-command ergonomics (`tools/release.ts`)

- `bun tools/release.ts candidate`: verifies locally that `main` is clean and pushed, `release.ts check` passes, and `docs/UPGRADE.md` has `## <VERSION>`, then runs `gh workflow run release.yml --ref main` and prints the run URL.
- `bun tools/release.ts ship <run-id> <version>`: requires typing **both** `<run-id>` and `<version>` (never auto-deriving `<version>`), reminds the maintainer to review the candidate's `compat.ts` status and `dev_proof` (which `publish.yml` also prints at `head_sha`), dispatches `publish.yml --ref main -f run=<run-id> -f version=<version>`, watches it finish, and prints the exact `bun tools/release.ts bump <next>` command to run next on `main`.

#### What stays unchanged from [ADR 0104](0104-releases-versioning-and-installation.md)

`stable.json` still publishes last with its monotonic `sequence`, only one release/site deployment runs at a time, archive layouts/digests/installers/`sausage toolchain` are unchanged, build jobs stay `contents: read`, and `main` bumps `VERSION` to the next unreleased version right after publishing.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `tools/release.ts publish` (section 5 preflight, worktree at `head_sha`, 3-state draft/public recovery, `candidate-manifest` artifact binding); `addToSite` retry & older-version homepage/installer protection in `tools/lib/site.ts`; `describe` `required` targets in `tools/lib/package.ts`; full-input upstream + `jolt_shim` stamps in `tools/build_deps.ts`; `.github/workflows/publish.yml` (workflow concurrency, tip-based `site` job, `deploy-site` mode); strip tag trigger/`publish`/`site`/`caches`/`build/test-db` cache and add `manifest` job in `.github/workflows/release.yml`; drop `mac-blood-*` cache and `caches` job and unify native cache key in `.github/workflows/macos.yml`; update [ARCHITECTURE.md](../ARCHITECTURE.md) | User accepts ADR 0111 (with reciprocal `Amended by` on ADR 0104); bump `VERSION` to `0.0.2` + add `## 0.0.2` in `docs/UPGRADE.md` on `main` before live candidate proof | `bun test ./tools/` tests every preflight rejection, interruption/retry after each step 1–6 (including draft mismatch rejection, post-step-4 public resume, and older-version retry leaving `index.html`, `install.{sh,ps1}`, and `stable.json` unchanged after an intervening newer release or revocation), and upstream/shim stamp invalidation on recipe-only edits against a restored cache; scratch-repo run proves cross-run artifact download (`actions: read`), draft → tag → publish, tip-based Pages deploy (refusing stale rerun), and `mode=deploy-site`; after one-time deletion of legacy `release-tests-*` caches, repo GHA cache stays < 300 MB | planned |
| 2a | `tools/ci/Dockerfile` (complete tool list + UID 1001 + `pwsh` + stub-workspace Blood `pkgs` + prebuilt vendor); `tools/release/Dockerfile` (repo-root context + UID 1001 + prebuilt vendor); `.dockerignore` (including `tools/licenses/gcc-runtime.txt`); `tools/lib/container.ts` (repo-root build context, `player`-only `oldest`, `--pull` / `SAUSAGE_RELEASE_*_IMAGE`); `tools/release.ts` (`--pull` flag, add `tools/ci/Dockerfile` to `FETCHED`); `SAUSAGE_VENDOR_SEED` in `tools/build_deps.ts`; `pwsh`/`bsdtar` fail-fast in `tools/install_ps1.test.ts`; `.github/actions/ci-setup`; `.github/workflows/images.yml` | Slice 1 | Merged to `main`, `images.yml` pushes `sausage-ci` (plus `blood-<BLOOD>` alias), `sausage-release-maker`, and `sausage-release-player` to `ghcr.io/precogg/` with public visibility verified by anonymous `docker pull` and pull time < 20s on `ubuntu-24.04`; smoke run across all 3 images with `--init --user 1001:1001` proves checkout ownership, `GITHUB_OUTPUT`/`GITHUB_PATH` writes, artifact transfer, persisted `HOME`/`XDG_CACHE_HOME`, Mesa `llvmpipe` (`render_proof`), non-root permission tests (`storage_tests`, `hostile_tests`), `install_ps1.test.ts` execution, warm `build_deps.ts` < 2s, forced single-dep rebuild, and local `release.ts package --container --pull` | built |
| 2b | Switch `release.yml` jobs to resolved GHCR `@sha256:` digests via `images.yml` (`linux` in `maker`, `oldest` in `player`, `play`/`installers`/`checks`/`suite` in `ci`, with `.github/actions/ci-setup` in `play` for non-bare Linux vendor/license parity and `sync_guides.ts --check` in `checks`) | Slice 2a | Full `release.yml` run executes zero `apt-get` calls and zero Docker builds, passes `oldest` (`glibc 2.31`, cold install), `play` (non-bare Linux vendor parity + `--smoke`), `installers`, `checks` (`sync_guides.ts --check`), `suite`, and `manifest` recording `maker`/`player` digests | built |
| 3 | Update `tools/test_changed.ts` (`--json` with test-bearing counts, `REACHES_NOTHING` for `site/`, `skills/`, `.github/`) and `tools/test_shard.ts` (`--packages` non-empty dynamic sharding, calibrated costs); add `.github/workflows/ci.yml` (`plan`, `checks`, dynamic `test`, `pr-image-check`, `release-container-check`, Ring-2/tooling `windows-native` + `macos-native`, every-3-day schedule, `ci-ok`); add `.github/workflows/ci.yml` to `FETCHED` in `tools/release.ts`; retire `push` trigger from `images.yml`; delete `.github/workflows/adrs.yml` | Slice 2b | Unit tests verify zero empty shards and exact package coverage; docs-only PR skips builds/tests (< 30s); `games/ragball/assets` PR runs `site/build.ts` + Ragball tests; code PR dynamically shards only reached test-bearing packages (< 2m without `render_proof`, ~3–5m with `render_proof`); Dockerfile PR runs `pr-image-check` / `release-container-check`; Ring-2 & shared-tooling PR passes both `windows-native` (headless subset + `runner` bridge + `voice_native` + real `SAUSAGE_ARCHIVE` `install_ps1.test.ts`) and `macos-native`; 3-day scheduled run passes full suite + Ragball + `sync_guides.ts --check` + Win/Mac | built |
| 4 | Add `tools/release.ts candidate` and `ship <run-id> <version>`; delete `.github/workflows/caches.yml`, `tools/ci_caches.ts`, `tools/ci_caches.test.ts`; ship `0.0.2` via this pipeline | Slice 3 | `bun test ./tools/` and `bun tools/check_adrs.ts --main` pass; `0.0.2` ships from one `release.yml` run followed by `publish.yml`; `install.sh` installs `0.0.2` from `sausage-engine.org`; total GHA cache stays < 250 MB | planned |

## Alternatives considered

- **Keep caching `build/test-db` in GHA with pruning (`.github/workflows/caches.yml`):** Uploads 1.89 GB per `main` commit, saves 0s on the release critical path (bounded by Windows/macOS), and adds janitor complexity. If incremental Blood compilation is ever needed in CI later, a persistent self-hosted runner or remote build cache is the right layer — not GitHub's 10 GB zip cache.
- **Keep tag-first releases and skip dry runs:** Avoids building twice, but any code failure leaves a public tag on an unreleased commit.
- **Let a pushed tag fetch artifacts from an earlier green run:** Builds once, but makes pushing a tag unpredictable (1 minute vs. 10+ minutes depending on history).
- **Use `docker/build-push-action` with `cache-from: type=gha` instead of GHCR:** Shares the same 10 GB repo cache cap and 7-day TTL as `actions/cache`, reintroducing eviction.
- **Self-hosted runners from day one:** Would remove macOS runner queuing and allow persistent Blood caches, but adds machine upkeep, public-PR security hardening, and single-host availability risk. GHCR + build-once/tag-last solves most of the pain with zero infrastructure; [tools/mac.ts](../../tools/mac.ts) (`remote USER@HOST`) or a self-hosted Mac runner remains a clean drop-in later if macOS queues stay painful.
- **Run Windows and macOS on every PR:** Adds 6–10 minutes and macOS queue pressure to docs and pure-Blood PRs that cannot break platform FFI. Path-gating Windows/macOS to Ring 2/tooling changes plus 3-day schedule and releases keeps everyday PRs fast.

## Limits & risks

- **Pre-mortem: wrong candidate run is published.** Someone copies an older run ID. *Mitigation:* both `publish.yml` and `release.ts ship <run-id> <version>` require typing `version` explicitly, verify `VERSION` at `head_sha`, print the commit SHA, and never auto-pick the latest run.
- **Pre-mortem: `GITHUB_TOKEN` cannot create a tag or push to GHCR.** *Mitigation:* Slice 1 tests cross-run artifact download (`actions: read`), tag creation, and tip-based Pages deploy in a scratch repo; Slice 2a configures and verifies `ghcr.io/precogg/` public package visibility and `packages: write`. If `publish.yml` itself had to be fixed on `main` after a green run, a maintainer pushing `vX.Y.Z` to `head_sha` by hand satisfies the tag check and unlocks publishing without rebuilding.
- **Pre-mortem: Mesa software Vulkan (`llvmpipe`) or `--init --user 1001:1001` breaks inside `sausage-ci` Docker on GitHub Actions.** *Mitigation:* Slice 2a's acceptance proof runs `render_proof`, `storage_tests`, `hostile_tests`, `install_ps1.test.ts`, command-file writes, and artifact transfers across all three images on GitHub Actions before Slice 2b touches `release.yml`.
- **Pre-mortem: GitHub pauses scheduled workflows after 60 days without repo activity, or delays a cron run.** *Mitigation:* 3-day cadence gives 2× margin against 7-day cache TTL; if Windows/macOS caches ever expire cold, rebuilding once costs ~3.5–7 min on that single runner (never a parallel storm).
- **GitHub's macOS runner queue remains outside our control.** Building once instead of twice and supporting single-job re-runs halves exposure and avoids wasted Linux/Windows rebuilds.
- **Candidate artifacts expire after 14 days.** A new candidate unpublished for > 14 days must be rebuilt from `main` (resuming an already-public release after 14 days falls back to verifying the public GitHub Release assets directly).
- **Thin evidence:** `llvmpipe` Vulkan execution and UID `1001` command-file/env persistence inside GitHub Actions `container:` jobs, GHCR org package visibility/write permissions for `precogg`, and `GITHUB_TOKEN` tag creation across workflow commits have not yet been executed on this repository; all are explicit acceptance proofs in Slices 1 and 2a.

## As built

### Slice 1

- **The key of the native caches has `tools/lib/dep_stamps.ts` too:** when how a stamp is made changes, every restored library is built again, and only a new key saves the result.

### Slice 2a

- **`tools/images.ts` does the work of `images.yml`,** and names each image. `tools/images.test.ts` compares `.dockerignore` with what the names are made of.
- **No concurrency group for `images.yml`:** GitHub cancels a run that waits when a third one comes, and that could end a release. Two runs may build the same image, and the first one's push is what both use.
- **The jobs' own permission `packages: write` is there on every branch,** as GitHub takes no condition for it. The script pushes only on `main`.
- **`images_smoke.yml` is a workflow of its own,** as its jobs would be skipped in a release, which `publish.yml` refuses. It has the `push` trigger that slice 3 retires.
- **A new package on ghcr.io is private,** and only an owner of the organization can change that, on the website. A job needs `packages: read` for it, and then GitHub logs in by itself.
- **Blood keeps the packages that it fetches to its user,** so the image opens them for reading.
- **Local use:** the native libraries are built in the image, and no longer kept in `build/release-cache/native`.
- **Measured on GitHub (run 52234128352):** 24 to 31 s to pull and start `sausage-ci`, not the 20 s that were asked for, and at most 1 s for `ci-setup`. The same day `apt-get` took 12 minutes in the job `checks` of run 52231300151.

### Slice 2b

- **Measured on GitHub (run 52234688473):** the whole candidate took 9m24s, and the job `checks` 263 s. In run 52231300151, before the images, `checks` took 1,273 s.

### Slice 3

- **The rules are in `tools/lib/ci_plan.ts`,** and `bun tools/ci_plan.ts --base origin/main` shows what a branch would run.
- **`test` is split by folder,** and not by `test_shard.ts --packages`: `blood test` takes folders, and the same 3,168 tests run.
- **Less of `tools/` reaches the packages:** only `build_deps.ts` and the parts of `tools/lib` that it uses. All of `tools/` still has its own tests.
- **The setup of Windows and macOS is in `.github/actions/`,** shared with `release.yml`. The pin of Blood that `FETCHED` checks is there, and not in `ci.yml`.
- **`images_smoke.yml` is called by `ci.yml`,** and can still be started by hand.
- **Tests that need a GPU have `@tag("gpu")`,** 11 of them, and Windows skips them.
- **`sandbox_voice --shared` tells the times of the real-time microphone check and does not count them.** It failed on a Mac of GitHub, which others use too. No result from a Mac of our own is recorded, so a fault there is not ruled out.
- **`ci-ok` does not wait for `macos`** (question 3). A Mac that fails on `main` still fails the run, and `plan` then tests the same changes again with the next push.
- **Measured on GitHub (run 52247810602):** the first run on `main`, of everything, took 7m36s. All passed but one test on the Mac, which counted on packets of the loopback to be there at once.
- **Pull requests, until `ci-ok`:** 20 s for documents alone (#11), 4m38s for an asset of Ragball (#13), 3m52s for tests of `net` that reach 11 packages, `render_proof` among them (#10), and 7m19s for both Dockerfiles (#12).
- **Not under 2 minutes without `render_proof`,** as was asked for: the shards of `test` take that long or less, but `checks` beside them takes 3 to 4.5 minutes.
- **The first green run of everything on `main` (52251800338) took 12m10s,** 5 of them until GitHub had a Mac. A scheduled run does the same, and had not come yet when this was written.

### Slice 4
