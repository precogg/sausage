# Upgrading Sausage

What a game has to change for a newer release, the newest first. `sausage update` gets a release and changes no game. A game moves when you
run `sausage toolchain use <version>` in its folder, which writes the version into sausage.toml and says whether Blood changes with it.
To go back, use the older version again: both stay installed.

Every release needs a section here. `bun tools/release.ts package` puts this file into the release, as share/migrations/UPGRADE.md.

## 0.0.2

Rebuild packs and mods for format version 2. The engine rejects older packs with `pack.unsupported_version`.
Record older takes again if replay fails. Saved sound bank snapshots from earlier versions also need to be recreated.

Cook vertex shaders for meshes again. One that reads `i.live_move` or `i.live_param` calls `live_move(i)` or `live_param(i)` instead,
and one that turns directions itself also applies `live_rot(i)`, or uses `place` and `turn_normal`.

## 0.0.1

The first release. A game that was made with a checkout of the engine has `path = "..."` under `[engine]` in sausage.toml.
`sausage toolchain use 0.0.1` replaces it. Then run `sausage check` and `sausage test`.
