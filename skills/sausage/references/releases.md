# Releases of the Engine

The default `sausage new` (`--preset blood`) desktop game links no C or C++ archives. Installed releases also include the native archives for `--preset sdl-jolt`, `net`, `steam`, `voice_native` and `openxr`. For `--web` install wasm-ld separately as described in `sausage guide ship`.

A game names the release that it was made with, and every command in its folder runs with that one, whichever `sausage` is on PATH:

  [engine]
  version = "0.0.2"        # or path = "../sausage" for a checkout of the engine

  sausage toolchain install 0.0.2    Get a release. The first one becomes the default
  sausage toolchain list             What is installed: * runs here, and (default) runs where nothing names one
  sausage toolchain use 0.0.2        Move this game to an installed release, and tell what to do for its Blood
  sausage toolchain default 0.0.2    Choose the one for `sausage new`, and for folders without a game
  sausage toolchain uninstall 0.0.2  Take one away. The default stays
  sausage update                     Get the latest release and make it the default. Games stay with theirs
  sausage update --check             Only look: 0 is the latest, 1 there is a later one, 2 it cannot tell

A release that a game names and that is not here:
- With somebody at the terminal, `sausage` asks whether to get it.
- In CI, or for a coding agent, it stops with exit code 3 and toolchain.not_installed. Run the install yourself, or set SAUSAGE_TOOLCHAIN_AUTO=1 to have it done. SAUSAGE_TOOLCHAIN_AUTO=0 never asks.
- `guide`, `font` and the other commands that only tell something go on with the release at hand, and say so.

What is checked: an archive has to have the SHA-256 that both the release's own file and SHA256SUMS.txt say, from two places. One that its makers took back is not installed; one that is here already warns, and runs. Before anything is unpacked, every name in the archive is looked at.

Offline: SAUSAGE_OFFLINE=1, or --offline for install and update. What is installed works without a network, but the first command in a game gets a few packages that Blood needs, once per machine.

Damaged files: `sausage toolchain install 0.0.2 --force` puts the release there anew.

Variables: SAUSAGE_TOOLCHAIN=0.0.2 runs with that release for once, and SAUSAGE_TOOLCHAIN=local with the `sausage` at hand. SAUSAGE_DIR is where releases are, ~/.sausage if not set (%LOCALAPPDATA%\Programs\Sausage on Windows). SAUSAGE_RELEASE_URL is the https address of another stable.json, for a mirror, and SAUSAGE_TOOLCHAIN_REPO another owner/repo on GitHub for the archives.
