# ADR 0004: Consumer Dependencies, Static Linking & `sausage sync`

- **Date:** 2026-12-23
- **Status:** Accepted *(Blood-source staging is explicitly transitional; native static-lib caching is permanent)*
- **Amended by:** [ADR 0104](0104-releases-versioning-and-installation.md) (`[engine] version = "X.Y.Z"` release pinning replaces Git-URL/commit pinning in `sausage.lock`)

## Context
Console targets (Switch, PS5, Xbox) and iOS/tvOS require **100% static linking** for shipping builds—no runtime `dlopen` of engine or game code. At the same time, consumer game repositories (`my-game` and future games) need to depend on Sausage's Ring 0, Ring 1, and Ring 2 packages without breaking Three-Ring `allow_ffi` isolation or slowing down local co-development.

Empirical testing against **Blood `0.0.19`** (`#5e13f0cd`) established three hard constraints today:
1. **External `.Path` dependencies outside the workspace root are refused** (`does not resolve to a workspace member; declare both packages in a workspace at their common ancestor`).
2. **Symlinked workspace directories are refused** (`is a symbolic link, and a package path is a real directory inside the checkout`).
3. **Multi-package `.Git` dependencies are refused** when internal packages reference each other by path (`external package dependencies must use locked names, not paths: core in ui`). In addition, `.Git` package fetches cannot carry per-target prebuilt static native libraries (`libSDL3.a`, `libJolt.a`, `libenet.a`, or console SDK archives).

## Decision
1. **100% Static Ship Builds (`app/`):** Production builds (`sausage build --release`) compile and statically link all Sausage Blood packages, game Blood packages, and target native static archives (`.a` / `.lib`) into one self-contained executable. Dynamic `cdylib` hot-reload is strictly a desktop `sausage dev` concern.
2. **Declare engine source in `sausage.toml` + `sausage.lock`:**
   - Local co-development: `path = "../sausage"` (or `$SAUSAGE_HOME` override / auto-discovery next to the `sausage` binary).
   - ~~Pinned team/CI builds: `git` URL + 40-hex commit rev in `sausage.lock`.~~ *(Replaced by pinned release toolchains `[engine] version = "X.Y.Z"` in `sausage.toml`; see [ADR 0104](0104-releases-versioning-and-installation.md).)*
3. **Implement `sausage sync` to stage gitignored `.sausage/`:**
   - Incrementally copies Sausage's Blood packages (since [ADR 0074](0074-core-and-optional-modules.md) only those that the game's manifests reach) into `.sausage/packages/` as real workspace directories, skipping byte-identical files so Blood's incremental compiler cache stays warm (<10 ms when unchanged).
   - Populates `.sausage/vendor/<target>/` from a **machine-wide static-library cache** (`~/.cache/sausage/native/<dep-hash>/<target>/`) so SDL3, JoltPhysics, ENet, and console-target archives build once per machine/target rather than per game or agent worktree.
   - *As built, [ADR 0008](0008-build-run-dev.md) replaces that cache with a link to the engine's own `vendor/`.*
   - `sausage check`, `sausage build`, `sausage test`, and `sausage dev` run `sync` automatically whenever `sausage.toml` is present.
4. **Preserve strict Three-Ring FFI boundaries:**
   - `sim/package.blood` depends only on `.sausage/packages/{core,world}` (`caps: []`, zero FFI).
   - `game/package.blood` depends only on `sim` + Ring 1 `.sausage/packages/{core,world,platform,ui,anim,observe,...}` (zero `allow_ffi`).
   - Only `app/` (and `dev/`) depends on Ring 2 native packages (`.sausage/packages/{jolt,sdl3,audio,net}`) with `allow_ffi: true`.

## Transitional Nature (Moving Target)
Staging `.blood` sources into `.sausage/packages/` exists **solely to bridge Blood `0.0.19`'s current package-resolution rules**. As Blood's package manager evolves (e.g., multi-package Git/path workspaces or external workspace dependencies), `sausage.toml` stays unchanged while `sausage sync` shrinks to native static-library target caching (and eventually becomes optional for pure-Blood games). We ride with `sync` cleanly while we need it and keep consumer manifests decoupled from the underlying staging mechanism.

## Alternatives Considered
- **Flattening Sausage into one monolithic package for `.Git`:** Rejected—destroys Ring 0/1/2 `allow_ffi` isolation and still fails to provide per-target static `.a` native libraries or fast local co-dev.
- **Git submodules (`vendor/sausage/`):** Rejected—friction with T3 sparse-checkout worktrees and parallel agent swarms, dirty submodule state during co-dev, and still requires a sync step for per-target native static archives.

## Consequences
- Fresh clones of consumer games run `sausage sync` once before running raw `blood` commands directly (or simply use `sausage check` / `sausage test` / `sausage build`).
- Consumer games get console-ready static binaries, strict Three-Ring isolation, and millisecond co-dev iteration today.
