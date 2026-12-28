# Upgrading Sausage

What a game has to change for a newer release, the newest first. `sausage update` gets a release and changes no game. A game moves when you
run `sausage toolchain use <version>` in its folder, which writes the version into sausage.toml and says whether Blood changes with it.
To go back, use the older version again: both stay installed.

Every release needs a section here. `bun tools/release.ts package` puts this file into the release, as share/migrations/UPGRADE.md.

## 0.0.2

Nothing that a game has to change so far.

## 0.0.1

The first release. A game that was made with a checkout of the engine has `path = "..."` under `[engine]` in sausage.toml.
`sausage toolchain use 0.0.1` replaces it. Then run `sausage check` and `sausage test`.
