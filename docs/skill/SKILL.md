---
name: sausage
description: Make, play, test and ship a game with the Sausage engine, in Blood. Use when a task touches a folder with a `sausage.toml`, names the `sausage` command, or asks for a game made with Sausage.
---

# Sausage

A game engine for Blood, made to be used by agents: everything can be played, seen and measured without a window. The `sausage` command
does it all, and `sausage guide <topic>` explains it. The same guides are in references/, for reading and searching without running anything.

## Begin

1. `sausage --version` says which release this is, and which one the game around you asks for. The game's own is used by itself.
2. `sausage doctor` says what is missing on this machine.
3. `sausage new <folder>` starts a small whole game. In one that exists, read its sausage.toml and sim/ first.
4. Read references/spine.md, then references/play.md, references/api.md and references/traps.md.

## The loop

- `SDL_AUDIO_DRIVER=dummy sausage dev --headless &` plays the game. Every saved edit reloads into it, and its state stays.
- `sausage pad plug 1`, `sausage pad tap 1 south` and `sausage pad hold 1 move-right` play it.
- `sausage look` takes a picture of now. Look at it before you say that something looks right.
- `sausage dvr state <path>` tells one value of the state.
- `sausage dev --stop` ends it. Never use pkill, as other games may be running.
- At the end: `sausage check`, then `sausage test`.

## Rules that are easy to break

- sim/ has only rules: no clock, no files, no threads and no engine services, so the same input gives the same result everywhere.
- .sausage/ is a copy that `sausage sync` writes. Edits there are lost. Change the game, or the engine in its own repository.
- Look a function up with `blood show --sig --docs <package>.<Name>` before you use it. Do not guess.
- An error has a `code`, what was `expected` and a `fix`. Do what the fix says before anything else. `--json` gives it as data.
- Use services of the engine from game/ and app/, never FFI. Only app/ may use the native packages.
