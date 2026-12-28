# ADR 0111: Fast CI, Prebuilt Containers, and Build-Once Releases

- **Date:** 2026-12-27
- **Status:** Proposed
- **Builds on:** [ADR 0053](0053-scripts-in-bun.md), [ADR 0054](0054-compatibility-matrix.md), [ADR 0056](0056-testing-what-changed.md), [ADR 0104](0104-releases-versioning-and-installation.md)
- **Amends:** [ADR 0104](0104-releases-versioning-and-installation.md), section 7 (what starts `release.yml`, how Linux release containers are fetched, and what has to hold before publishing)

## Open questions

1. **Publish with a command of its own, or at the end of the run that builds?** A command of its own (`publish.yml`) can wait until somebody has looked at the green candidate run and avoids rebuilding if a trial passes. An input `publish: true` on `release.yml` is one step less, but has to be chosen before anybody knows whether the build is good. *(Recommended: a command of its own.)*
2. **Keep the GitHub `release` environment manual approval gate?** [ADR 0104](0104-releases-versioning-and-installation.md) puts an environment `release` on `publish`. Because `publish.yml` is dispatched manually with both a specific green run ID and explicit version string, a second approval click in GitHub asks the same question twice (and the environment had not been configured when `0.0.1` shipped). *(Recommended: remove it.)*
3. **Scope of Windows and macOS checks on pull requests:** Answered on 2026-12-27 by the user — run Linux-only fast CI by default on PRs, trigger targeted Windows/macOS checks on PRs that touch Ring 2 native packages or installer/build tooling, and run full cross-platform verification on releases and the weekly scheduled run.

## Context

### Measured state of GitHub Actions on `precogg/sausage`

Auditing the 50 runs leading through `v0.0.1` (`1ff70eef`, 2026-12-27/28) and the repository's workflow definitions exposes five compounding problems:

1. **No everyday CI — [release.yml](../../.github/workflows/release.yml) is overloaded as branch CI, release builder, and publisher.**
   Only [adrs.yml](../../.github/workflows/adrs.yml) and [caches.yml](../../.github/workflows/caches.yml) run on pushes/PRs to `main`. Every time a branch needed cross-platform or full-suite verification, someone manually dispatched the 13-job `release.yml` (**18 runs in 24h**: 7 succeeded, 8 failed, 3 cancelled; 216 wall-minutes) or pushed to `mac/**` triggering [macos.yml](../../.github/workflows/macos.yml) (**10 runs**: 1 succeeded, 6 failed, 3 cancelled; 90 wall-minutes).

2. **Tag-first releases build and gamble on runners twice.**
   Pushing `v0.0.1` triggered the entire 13-job [release.yml](../../.github/workflows/release.yml), while a manual dry run did the exact same work and threw its artifacts away:
   - Trial run [`52218215843`](https://github.com/precogg/sausage/actions/runs/52218215843) on `1ff70eef` took **43m55s** wall time (GitHub had no macOS runner free, dropped/requeued `macos` for ~32 min; the Mac job itself took 12m03s). It passed and uploaded all three archives, which nothing could publish.
   - Tag run [`52223685120`](https://github.com/precogg/sausage/actions/runs/52223685120) on the **same commit** re-ran all 13 jobs (**8m09s** wall time, **49.1 runner-minutes**) and rolled the macOS runner dice a second time.
   - If a tag-first build fails due to code, `vX.Y.Z` is already public on a broken commit and must be moved or skipped.

3. **Fat Blood caches blew through GitHub's 10 GB repo limit and evicted the tiny native-dep caches.**
   GitHub enforces a **10 GB** cache cap across all branches/workflows (LRU eviction, plus 7-day idle expiration):
   - All four native C/C++ dependency caches (`SDL3`, `JoltPhysics`, `ENet`, `libsodium`, `opus`) total only **21.7 MB** (`5.1 MB` Debian 11, `5.7 MB` Ubuntu, `6.3 MB` Windows, `4.7 MB` macOS).
   - Meanwhile, the 6 `Suite` shards cached `build/test-db` at **260–354 MB each = 1.89 GB per commit**, and `macos.yml` cached `mac-blood-*` at **~2.7 GB per run**. Three to four runs blew past 10 GB and LRU-evicted the 22 MB native caches.
   - In trial run `52218215843`, a cold Ubuntu native cache caused **`checks` and all 6 `Suite` shards to run [build_deps.ts](../../tools/build_deps.ts) simultaneously** (~189–218s × 7 = **~24 wasted runner-minutes**), while cold `macos` spent **430s (7m10s)** building C++ dependencies.
   - Comparing 100%-cold `Suite` (`52218215843`, cache miss) against 100%-exact-hit `Suite` (`52223685120`, 1.89 GB restored): shards ran in `122s–215s` cold vs. `91s–148s` warm (saving only 10–57s on 5 of 6 shards, 105s on shard 1). Because `macos` (415s warm) and `windows` (371s warm) are the critical path of `release.yml`, **that 1.89 GB Blood cache saved 0 seconds of release wall time** while causing the eviction spiral that prompted adding a cache janitor ([caches.yml](../../.github/workflows/caches.yml), [ci_caches.ts](../../tools/ci_caches.ts)).

4. **Every Linux job hits `apt-get`, `snapshot.debian.org`, `apt.llvm.org`, and curls Blood/Bun/CMake from scratch.**
   - **9 Ubuntu jobs** (`checks`, `Suite 0..5`, `play`, `installers`) each run `sudo apt-get update && sudo apt-get install` and download Blood (~35–45s × 9 = **~6 runner-minutes** per run, exposed to Ubuntu mirror flakiness).
   - Both `linux` (~50s) and `oldest` (~75s) rebuild [tools/release/Dockerfile](../../tools/release/Dockerfile) from scratch on every run with no layer cache.
   - Worse, [container.ts](../../tools/lib/container.ts) builds the full `maker` stage and runs `build_deps.ts` inside `oldest` even when `only === "try"`, purely to populate `packages/*/vendor/` for `same()` in [verify.ts](../../tools/lib/verify.ts) — even though `same()` already skips `vendor/lib/*` hash comparison (`!built(f)`) and `play` already runs bare.

5. **Small recurring paper cuts:**
   - `buildJoltShim()` in [build_deps.ts](../../tools/build_deps.ts) has no content-hash stamp, so warm cache hits still invoke CMake + Ninja on every job (6–20s per job).
   - Release-cutting ceremony (`release.ts check`, checking `docs/UPGRADE.md`, triggering a candidate, copying the green run ID, invoking publish, bumping `VERSION` to the next unreleased version) is entirely manual.

### External precedent

- **GitHub Container Registry (GHCR, [docs.github.com/en/packages](https://docs.github.com/en/packages/working-with-a-github-packages-registry/working-with-the-container-registry)):** Public container images on GHCR are free with no 10 GB repo cache cap and no 7-day idle eviction, and pull over GitHub's internal network directly into Actions `container:` jobs. *Sausage adopts:* pinned, content-hashed public GHCR images for CI and Debian 11 release builds.
- **GitHub Actions caching ([docs.github.com/en/actions/writing-workflows/choosing-what-your-workflow-does/caching-dependencies-to-speed-up-workflows](https://docs.github.com/en/actions/writing-workflows/choosing-what-your-workflow-does/caching-dependencies-to-speed-up-workflows)):** Hard 10 GB repo limit with LRU eviction and 7-day TTL; practitioners routinely get burned by caching large compiler incremental DBs (Rust `target/`, C++ build dirs) that churn faster than they save and evict small dependency caches. *Sausage adopts:* cache only small, stable inputs (Windows/macOS native libs, fetched Blood `pkgs`) and drop multi-GB incremental Blood DB caches on GitHub-hosted runners.
- **Blood ([anomalyco/blood/docs/releasing.md](https://github.com/anomalyco/blood/blob/dev/docs/releasing.md), [compiler-publish.sh](https://github.com/anomalyco/blood/blob/dev/.github/release/compiler-publish.sh)) & Bloodshot ([anomalyco/bloodshot/release.yml](https://github.com/anomalyco/bloodshot/blob/dev/.github/workflows/release.yml)):** Both release via manual workflow dispatch, upload a draft, verify it, create the tag last, and never overwrite a published version. Both still rebuild for the real release after a dry run. *Sausage adopts* their draft → verify → tag → publish order and goes one step further by publishing the verified archives of the green candidate run directly.

## Decision

### Classification & Hard Invariants (`AGENTS.md`)

- **Ring / Module tier / Reload tier:** Repository tooling and CI workflows only. In no ring, module tier ([ADR 0074](0074-core-and-optional-modules.md)), or reload tier ([ARCHITECTURE.md](../ARCHITECTURE.md)). Zero engine packages change; production game `app/` builds are completely unaffected.
- **Hard Invariants:** All new/updated scripts remain Bun TypeScript ([ADR 0053](0053-scripts-in-bun.md)) with unit tests under `tools/`. `sausage` ship vs. dev isolation and [ADR 0104](0104-releases-versioning-and-installation.md) archive formats, checksums, installers, and manifest schemas are preserved unchanged.

### 1. Prebuilt Pinned Container Images on GHCR (`images.yml`)

Publish three public, digest-pinned container images under `ghcr.io/precogg/` via `.github/workflows/images.yml`:

| Image | Base | Contents | Tagging |
| --- | --- | --- | --- |
| `ghcr.io/precogg/sausage-ci` | `ubuntu:24.04@sha256:...` (`tools/ci/Dockerfile`) | `clang`, `lld`, `mesa-vulkan-drivers`, `libvulkan1`, `libarchive-tools`, `ninja-build`, `ffmpeg`, X11/Wayland/ALSA/Pulse/DBus/udev dev headers, pinned `bun`, pinned `blood`, pre-fetched Blood `pkgs` in `/opt/sausage-pkgs`, and prebuilt upstream static libs (`SDL3`, `JoltPhysics`, `ENet`, `libsodium`, `stb`, `opus`) in `/opt/sausage-vendor/install` | `blood-<BLOOD>-<hash16>` (computed from `tools/ci/Dockerfile`, `tools/build_deps.ts`, `tools/lib/{sources,licenses,run}.ts`, `package.lock`) plus `blood-<BLOOD>` convenience tag for PR fallback |
| `ghcr.io/precogg/sausage-release-player` | `debian:11@sha256:...` (`player` stage of [tools/release/Dockerfile](../../tools/release/Dockerfile)) | Debian 11 (`glibc 2.31`), LLVM 19, pinned `blood`, pinned `bun` | `<hash16>` of `tools/release/Dockerfile` |
| `ghcr.io/precogg/sausage-release-maker` | `maker` stage of [tools/release/Dockerfile](../../tools/release/Dockerfile) | `player` + `gcc`, `g++`, `ninja-build`, `pkg-config`, Linux dev headers, pinned `cmake`, plus prebuilt upstream static libs in `/opt/sausage-vendor/install` | `<hash16>` of `tools/release/Dockerfile`, `tools/build_deps.ts`, `tools/lib/{sources,licenses,run}.ts` |

- **When `images.yml` runs:** On `push` to `main` touching `tools/ci/Dockerfile`, `tools/release/Dockerfile`, `tools/build_deps.ts`, `tools/lib/{sources,licenses,run}.ts`, `workspace.blood`, or `package.lock`, and via `workflow_dispatch`. On `pull_request` touching those files, it builds the images without pushing to verify the Dockerfiles. Only `push` on `main` (and `workflow_dispatch` on `main`) gets `packages: write`; PRs never push to GHCR.
- **Zero-copy / incremental vendor seeding (`SAUSAGE_VENDOR_SEED`):** Extend `startFromMainCheckout()` in [build_deps.ts](../../tools/build_deps.ts) to seed `vendor/install` from `SAUSAGE_VENDOR_SEED` (set to `/opt/sausage-vendor/install` inside `sausage-ci` and `sausage-release-maker`) when `vendor/install` does not yet exist. Because every dependency validates its own SHA-256 stamp:
  - Normal commits rebuild **zero** C/C++ libraries (< 1s).
  - Commits editing `packages/jolt/csrc` rebuild **only** `jolt_shim` (~3s).
  - PRs bumping a single upstream pin in [sources.ts](../../tools/lib/sources.ts) before `images.yml` pushes rebuild **only** that one library without blocking the PR.
- **`jolt_shim` content-hash stamp:** Give `buildJoltShim()` in [build_deps.ts](../../tools/build_deps.ts) its own stamp hashing `packages/jolt/csrc/**` + `Jolt` stamp + compiler flags, so warm runs skip CMake/Ninja in < 1s across Linux, Windows, and macOS.
- **Blood cache permissions inside containers:** Blood refuses caches writable by group/others. Jobs running inside `sausage-ci` set `XDG_CACHE_HOME=/tmp/sausage-cache` (`chmod 700`), seed `/tmp/sausage-cache/blood/v1/pkgs` from `/opt/sausage-pkgs`, and run `blood pkg fetch` (0.2s no-op when `package.lock` matches).
- **Local & fallback compatibility in [container.ts](../../tools/lib/container.ts):**
  - `inContainer` accepts prebuilt image refs (via env `SAUSAGE_RELEASE_MAKER_IMAGE` / `SAUSAGE_RELEASE_PLAYER_IMAGE`, or auto-checking `ghcr.io/precogg/sausage-release-{maker,player}:<hash16>` when `--pull` is enabled) and falls back cleanly to local `docker build` if unavailable (preserving offline/local `bun tools/release.ts package --container`).
  - When `only === "try"` (`oldest`), `inContainer` uses **only** the `player` image and never builds `maker` or runs `build_deps.ts`. (Parity of `vendor/include` and `vendor/licenses` is already enforced by `package.test.ts`, `windows`, and `macos`.)
- **Version check integration:** Add `tools/ci/Dockerfile` to `FETCHED` in [release.ts](../../tools/release.ts) so `bun tools/release.ts check` guarantees `BLOOD` stays synchronized across `workspace.blood`, `tools/ci/Dockerfile`, `tools/release/Dockerfile`, `tools/mac.ts`, and workflows.

### 2. Cache Policy — Stay Under 250 MB (< 3% of GitHub's 10 GB Limit)

- **Remove multi-GB Blood incremental caches on GitHub-hosted runners:**
  - Delete `build/test-db` caching (`release-tests-*`, 1.89 GB/commit) from [release.yml](../../.github/workflows/release.yml).
  - Delete `mac-blood-*` caching (2.7 GB/run) from [macos.yml](../../.github/workflows/macos.yml).
  - Unify `macos.yml`'s native-dep cache key with `release.yml`'s `native-macos15-*` key so both share one 5 MB cache.
- **Keep only tiny, high-leverage caches in GitHub Actions:**
  - Windows native deps (`vendor/install`): ~6 MB (keyed on compiler/image + `build_deps.ts` / `sources.ts` / `licenses.ts` / `run.ts` / `packages/jolt/csrc/**`).
  - macOS native deps (`vendor/install`): ~5 MB (same recipe hash).
  - Blood external packages (`~/.cache/blood/v1/pkgs` on macOS, `%LOCALAPPDATA%\blood\cache\v1\pkgs` on Windows, keyed on `package.lock`): ~5 MB each.
  - `setup-bun` cache on Windows and macOS only (~145 MB; Linux gets `bun` from `sausage-ci`).
  - Total steady-state repo cache: **~170–220 MB** (< 3% of GitHub's 10 GB cap).
- **7-day idle TTL guard:** A weekly scheduled run (`ci.yml` `schedule: cron` on Sunday night) runs the full sharded Linux suite, `games/ragball`, and a lightweight Windows + macOS check that reads/touches their 5–6 MB native-dep caches so they never expire between releases.
- **Retire the cache janitor:** Once `build/test-db` and `mac-blood-*` caches are removed, delete [caches.yml](../../.github/workflows/caches.yml), [ci_caches.ts](../../tools/ci_caches.ts), and `tools/ci_caches.test.ts` (and the `caches` cleanup job in [macos.yml](../../.github/workflows/macos.yml)).

### 3. Fast Everyday CI (`ci.yml`, Replacing `adrs.yml`)

Create `.github/workflows/ci.yml` triggered on `pull_request`, `push` to `main`, weekly `schedule`, and `workflow_dispatch`, with `concurrency: { group: ci-${{ github.ref }}, cancel-in-progress: ${{ github.event_name == 'pull_request' }} }`:

1. **`plan` job (~10s, lightweight runner):**
   - Computes the changed-file list (`pull_request.base.sha..HEAD` on PRs; `github.event.before..HEAD` on push to `main`, falling back to full suite on `schedule` or initial/missing `before`).
   - Runs `bun tools/check_adrs.ts` (`--main` on push to `main`), subsuming [adrs.yml](../../.github/workflows/adrs.yml).
   - Runs `bun tools/test_changed.ts --base <base> --list` (fast static graph check, < 2s) and outputs:
     - `docs_only`: true when 0 packages and no tools/site/workflow files are reached (matches `AGENTS.md`: skips all builds and tests, finishing in ~15s!).
     - `test_mode`: `none` | `targeted` (1–12 packages, not reaching `examples/render_proof`) | `sharded` (> 12 packages, `examples/render_proof` reached, or weekly schedule).
     - `platform_native`: true when changed files touch Ring 2 / platform packages (`packages/{sdl3,audio,jolt,net,net_dev,steam,voice_native,runner,host,guest}/**`), `tools/install/**`, `tools/build_deps.ts`, or `tools/lib/sources.ts` (or on weekly schedule).
     - `ci_image`: exact `ghcr.io/precogg/sausage-ci:blood-<BLOOD>-<hash16>` if present in GHCR, else `ghcr.io/precogg/sausage-ci:blood-<BLOOD>`.
2. **`checks` job (`container: ${{ needs.plan.outputs.ci_image }}`, skipped if `docs_only`):**
   - Seeds `vendor/install` and Blood `pkgs` from container, runs `bun tools/build_deps.ts --with voice` (< 1s warm, ~3s if `jolt/csrc` changed), `bun tools/release.ts check`, `blood check`, `blood lint`, `bun test ./tools/`, and `bun site/build.ts` (~2 min).
3. **`test` job (`container: ${{ needs.plan.outputs.ci_image }}`):**
   - `targeted`: single job running `bun tools/test_changed.ts --base <base>` (~30–120s for typical PRs).
   - `sharded`: 6-shard matrix running `bun tools/test_shard.ts "$SHARD" 6` with `BLOOD_NO_VERDICT_CACHE=1` and `BLOOD_TEST_TIMEOUT_MS=300000` (~3 min wall time, zero Blood cache).
4. **Targeted `windows-native` and `macos-native` jobs (only when `platform_native == 'true'` or weekly schedule):**
   - Restores the 5–6 MB native-dep cache, runs `bun tools/build_deps.ts --with voice`, builds/tests the affected Ring 2 packages (plus `install_ps1.test.ts` / `install_script.test.ts` when `tools/install/**` changed). Keeps normal PRs Linux-only (~2–3 min) while catching cross-platform FFI/installer breaks before merge.

### 4. Build-Once Release Candidate (`release.yml`)

Refactor [release.yml](../../.github/workflows/release.yml) to build and verify a release candidate and **nothing else**:

- **Triggers:** `workflow_dispatch` only. Remove `push: tags: ["v*"]`, the `publish` and `site` jobs, the tag-name check, and `SAUSAGE_PUBLIC`.
- **Every run is a candidate.** If green, its uploaded artifacts (`linux`, `windows`, `macos`, `retention-days: 14`) can be published. If red, there is no tag or draft to clean up.
- **No skipped jobs:** No job in `release.yml` may have a conditional `if:` that can skip it, because GitHub marks a run with skipped jobs as `success`. "Green" means the entire workflow run succeeded (no brittle `publish.needs` list to maintain).
- **Jobs in `release.yml`:**
  - `linux`: runs in `ghcr.io/precogg/sausage-release-maker:<hash16>` (via [container.ts](../../tools/lib/container.ts) or directly inside the container), runs `build_deps.ts --with voice` (< 1s from seed) + `bun tools/release.ts package --out dist`, uploads `linux` (~1.5 min).
  - `oldest` (`needs: linux`): runs in `ghcr.io/precogg/sausage-release-player:<hash16>`, runs `bun tools/release.ts verify build/dist/sausage-*.tar.gz --no-gpu` (verifying `glibc 2.31`, clean install, `new`/`check`/`test`/`build`/`natives`; ~1.2 min, zero `maker` rebuild).
  - `play` (`needs: linux`): runs in `ghcr.io/precogg/sausage-ci`, verifies live reload + Mesa software Vulkan `--smoke` (~2.5 min, zero `apt-get`).
  - `installers` (`needs: linux`): runs in `ghcr.io/precogg/sausage-ci`, runs `install_script.test.ts` and `install_ps1.test.ts` (~2 min, zero `apt-get`).
  - `windows`: `windows-2025`, warm 6 MB native cache + `jolt_shim` stamp, `package --verify --no-gpu` + `install_ps1.test.ts`, uploads `windows` (~5.5 min).
  - `macos`: `macos-15`, warm 5 MB native cache + `jolt_shim` stamp, `package --verify` + `install_script.test.ts`, uploads `macos` (~6 min).
  - `checks`: runs in `ghcr.io/precogg/sausage-ci`: `release.ts check`, `blood check`, `blood lint`, `check_adrs --main`, `blood build packages/cli`, `bun test ./tools/`, `site/build.ts`, `games/ragball` tests (~3.5 min).
  - `suite`: 6 shards in `ghcr.io/precogg/sausage-ci`, no Blood cache (~3.5 min).
- **Partial retries:** When GitHub drops a transient job (e.g., `macos` queue failure), **Re-run failed jobs** repeats only that job while keeping the passing Linux and Windows artifacts.

### 5. Tag-Last Idempotent Publish (`publish.yml`) & Release Ergonomics

Create `.github/workflows/publish.yml` (`workflow_dispatch` with inputs `run` and `version`):

```sh
gh workflow run release.yml --ref main
gh workflow run publish.yml --ref main -f run=52218215843 -f version=0.0.2
```

`publish.yml` builds **no archive** (~45–60s total) and runs under `concurrency: { group: release-stable, cancel-in-progress: false }` with `contents: write`, `pages: write`, `id-token: write`.

#### Pre-flight checks (fail closed before mutating anything)

`bun tools/release.ts publish --run <id> --version <X.Y.Z>` refuses to proceed unless **all** hold:
- The run is a `release.yml` run in this repository, triggered by `workflow_dispatch` on `main`, with `status == "completed"` and `conclusion == "success"`.
- Its `head_sha` is in the history of `main`, and `VERSION` at that commit equals `<X.Y.Z>`.
- The run's artifacts contain **exactly** the three target archives (`linux-x86_64`, `windows-x86_64`, `macos-arm64`) for `<X.Y.Z>` (`describe` in [package.ts](../../tools/lib/package.ts) gains a `required` target list).
- No published GitHub Release exists for `v<X.Y.Z>` (an existing **draft** is allowed only if its commit/bytes match or are being resumed), and any existing tag `v<X.Y.Z>` points to the exact same `head_sha`.
- `.github/workflows/**` at `head_sha` matches `main` (preventing stale-workflow promotion and `GITHUB_TOKEN` workflow-permission surprises).

#### Publish order (idempotent across retries)

1. Create or reuse a **draft** release for `vX.Y.Z` (with `docs/UPGRADE.md` notes) and upload the three archives plus `SHA256SUMS.txt` (`--clobber` is permitted **only** on a draft).
2. Verify that every uploaded asset on GitHub matches the exact byte size and SHA-256 of what the candidate run produced.
3. Create tag `vX.Y.Z` on `head_sha` (skipping if the tag already exists on `head_sha`; failing if it points elsewhere).
4. Make the draft release public (`gh release edit vX.Y.Z --draft=false`).
5. Download every asset and `SHA256SUMS.txt` **without authentication** (`env -u GH_TOKEN curl`) and verify `cmp` + `sha256sum -c`.
6. Update branch `release-site` (`versions/vX.Y.Z.json`, `stable.json` with incremented `sequence`, `install.sh`, `install.ps1`) and deploy `sausage-engine.org` via `deploy-pages`.

Each step checks whether its end state already holds with the **exact same bytes** and continues if so; if bytes differ for a published version, it stops and never replaces a public file. `addToSite` in [site.ts](../../tools/lib/site.ts) accepts an already-present version only when its manifest is byte-identical.

#### Local 2-command ergonomics (`tools/release.ts`)

Add two thin convenience subcommands to [release.ts](../../tools/release.ts):
- `bun tools/release.ts candidate`: verifies locally that `main` is clean and pushed, `release.ts check` passes, and `docs/UPGRADE.md` has a `## <VERSION>` section, then dispatches `release.yml --ref main` and prints the run URL.
- `bun tools/release.ts ship <run-id>`: dispatches `publish.yml --ref main -f run=<run-id> -f version=<VERSION>`, watches it complete, and prints the exact `bun tools/release.ts bump <next>` command to move `main` to the next dev version.

#### What stays unchanged from [ADR 0104](0104-releases-versioning-and-installation.md)

`stable.json` still publishes last with its monotonic `sequence`, only one release publishes at a time, archive layout/digests/installers/`sausage toolchain` are unchanged, build jobs remain `contents: read`, and `main` bumps `VERSION` immediately after publishing.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `tools/release.ts publish` (section 5 checks + idempotent order); `addToSite` identical-release support in `tools/lib/site.ts`; `describe` required-targets check in `tools/lib/package.ts`; `jolt_shim` stamp in `tools/build_deps.ts`; `.github/workflows/publish.yml`; strip tag trigger/`publish`/`site`/`build/test-db` cache from `.github/workflows/release.yml`; drop `mac-blood-*` cache and unify native cache key in `.github/workflows/macos.yml` | User accepts ADR 0111 | `bun test ./tools/` passes (covering every publish pre-flight rejection, mid-publish retry idempotency, differing-bytes refusal, and `jolt_shim` warm stamp); scratch-repo or dry-run proof shows a green `release.yml` publishes from its artifacts with tag created after draft verification; repo GHA cache stays < 300 MB | planned |
| 2 | `tools/ci/Dockerfile`; `SAUSAGE_VENDOR_SEED` in `tools/build_deps.ts`; `.github/workflows/images.yml` pushing `sausage-ci`, `sausage-release-maker`, `sausage-release-player` to GHCR; update `tools/lib/container.ts` so `oldest` uses `player` only and supports GHCR images with local `docker build` fallback; wire `release.yml` jobs to GHCR images; add `tools/ci/Dockerfile` to `FETCHED` in `tools/release.ts` | Slice 1 | `images.yml` pushes all 3 images to `ghcr.io/precogg/`; a full `release.yml` run executes zero `apt-get` calls and zero Docker builds, passes `render_proof` + `play` (Mesa Vulkan) inside `sausage-ci`, and completes `oldest` in `sausage-release-player` without `maker` | planned |
| 3 | `.github/workflows/ci.yml` (`plan`, `checks`, targeted/sharded `test`, Ring-2 `windows-native`/`macos-native`, weekly schedule keepalive); remove `.github/workflows/adrs.yml` | Slice 2 | Docs-only PR skips builds/tests and passes in < 30s; typical code PR runs `test_changed.ts` in < 3m; Ring-2 PR triggers Windows/macOS checks; weekly scheduled run passes full suite and refreshes Windows/macOS caches | planned |
| 4 | `tools/release.ts candidate` and `ship`; retire `.github/workflows/caches.yml`, `tools/ci_caches.ts`, `tools/ci_caches.test.ts`; update [ARCHITECTURE.md](../ARCHITECTURE.md) and [ADR 0104](0104-releases-versioning-and-installation.md); ship `0.0.2` via this pipeline | Slice 3 | `bun test ./tools/` passes; `0.0.2` ships from a single `release.yml` run followed by `publish.yml`; `install.sh` installs `0.0.2` from `sausage-engine.org`; total GHA cache stays < 250 MB | planned |

## Alternatives considered

- **Keep caching `build/test-db` in GHA with aggressive pruning ([caches.yml](../../.github/workflows/caches.yml)):** Still uploads ~1.9 GB per `main` commit, saves 0 seconds on the release critical path (bounded by Windows/macOS), and adds ongoing janitor complexity. If incremental Blood compilation is ever needed in CI later, a persistent self-hosted runner or remote build cache is the right layer — not GitHub's 10 GB zip cache.
- **Keep tag-first releases and skip dry runs:** Avoids building twice, but any code failure leaves a public tag pointing at an unreleased commit.
- **Let a pushed tag fetch artifacts from a prior green run:** Builds once, but makes pushing a tag unpredictable (either 1 minute or 10+ minutes depending on history).
- **Use `docker/build-push-action` with `cache-from: type=gha` instead of GHCR:** Shares the same 10 GB repo cache budget and 7-day TTL as `actions/cache`, reintroducing the exact eviction problem GHCR avoids.
- **Self-hosted runners from day one:** Would eliminate macOS runner queuing and allow persistent Blood caches, but adds machine upkeep, security hardening for public PRs, and single-host availability risk. GHCR + build-once/tag-last solves 90% of the pain with zero infrastructure; [tools/mac.ts](../../tools/mac.ts) (`remote USER@HOST`) or a self-hosted Mac runner remains an easy future drop-in if macOS queue latency recurs.
- **Run Windows and macOS on every PR:** Adds 6–10 minutes and macOS queue pressure to docs and pure-Blood PRs that cannot break platform FFI. Path-gating Windows/macOS to Ring-2/installer changes plus weekly + release runs keeps everyday PRs fast.

## Limits & risks

- **Pre-mortem: wrong candidate run is published.** Someone copies an older run ID. *Mitigation:* `publish.yml` requires typing `version` explicitly, verifies `VERSION` at `head_sha` matches, and prints the commit SHA; it never auto-picks the "latest" run.
- **Pre-mortem: `GITHUB_TOKEN` cannot create a tag or push to GHCR.** *Mitigation:* Verify `packages: write` on `ghcr.io/precogg/` in Slice 2 (public org package permissions must allow workflow writes) and verify tag creation in Slice 1's scratch-repo test. If a workflow token ever cannot tag (e.g., because `publish.yml` itself was fixed on `main` after the green run), a maintainer can push `vX.Y.Z` to `head_sha` by hand: pushing a tag triggers nothing, and step 3 accepts an existing tag on the same commit.
- **Pre-mortem: Mesa software Vulkan (`llvmpipe`) behaves differently inside `sausage-ci` Docker vs. bare `ubuntu-24.04`.** *Mitigation:* Slice 2's acceptance proof explicitly runs both `Suite` (`render_proof`) and `play` (`--smoke`) inside `ghcr.io/precogg/sausage-ci` on GitHub Actions before replacing the bare-runner steps.
- **Pre-mortem: `sausage-ci` image goes stale when a PR bumps Blood in `workspace.blood`.** *Mitigation:* `images.yml` validates the Dockerfile on the PR; once the Blood-bump PR merges to `main`, `images.yml` pushes the new `blood-<NEW>` image immediately. During the Blood-bump PR itself, `ci.yml` detects the missing tag and can fall back or wait on manual `images.yml` dispatch from the bump branch if needed (documented as a known boundary for Blood upgrades, which are rare).
- **Pre-mortem: Windows or macOS 5–6 MB native caches expire after 7 idle days.** *Mitigation:* Weekly scheduled run in `ci.yml` touches both caches; even on a cold miss, rebuilding once costs ~3.5–7 min on that single runner (never a 7-way parallel storm).
- **GitHub's macOS runner queue is still outside our control.** This plan cannot guarantee GitHub always has an idle `macos-15` runner, but building once (not twice) and supporting single-job re-runs cuts exposure in half and prevents wasted Linux/Windows rebuilds.
- **Candidate artifacts expire after 14 days.** A green candidate that sits unpublished for more than 14 days must be rebuilt from `main`.
- **Thin evidence:** `llvmpipe` Vulkan execution inside a GitHub Actions `container:` job and GHCR `packages: write` org settings for `precogg` have not been tested on this repository yet; both are explicit Slice 2 acceptance proofs.

## As built
