# Sausage Engine Guide

Sausage (precogg/sausage) is a Blood-native game engine built for the agentic era.

Verbs (each takes --json; dev takes --jsonl):
  sausage new <path> [--preset blood|sdl-jolt] [--web] [--android] [--engine PATH]       Start a small whole game: title, round, pause, options, save
  sausage run [--release] [-- ARGS]        Build and play; the exit code is the game's
  sausage dev [--headless] [--timeline]    Play, and reload the code on every edit; F1 collapses the bar below
  sausage dev --size 1920x1080            The same in a window that opens this large; --fixed-window keeps it from being dragged
  sausage dev --mods FOLDER                The same with the mods of that folder over the game's files
  sausage dev --simulate-missing PACK      The same without an optional pack of the game, or with PACK:20 until 20 seconds have passed
  sausage dev --stop [--force]             End the one that runs in this project, and no other
  sausage ask "WHAT"                       Ask whoever plays to show something; you get the recording, repeating
  sausage say "WORDS" [--at TICK] [--wait]  Tell whoever plays something, with arrows and boxes over the picture; they can reply
  sausage loop record|play|stop|wait       Repeat a few seconds of what `sausage dev` plays; F5 does it too
  sausage loop wait [--find WORDS]         Tell how the pass under your newest edit ended, in short or only what is found
  sausage look [--fights] [FILE.png]       A picture of the running game; --fights marks surfaces that flicker, --window has the tools of dev over it
  sausage request [--hold] [--step N] JSON Hand the running game a request in its own words; hold, step, look
  sausage pad plug|unplug|hold|tap N [...] Pads without hardware for the running game; alone, who sits where
  sausage touch down|move|up N [X Y]       Fingers without a touch screen, and play FILE, show, off; alone, whose each is
  sausage host PRESET|off                  Have the running game told it is on a Steam Deck, a console ...; alone, what it is told
  sausage dvr export [--last SECONDS]      Save what was just played as a take; F8 in the game does it too
  sausage dvr state|diff [PATH|TICKS]      Its state by path, now or at a kept tick, and what two ticks differ in; F10 in the game
  sausage dvr timeline --actor 7 --at N    What an actor had chosen at a kept tick, and why
  sausage dvr world|look|branch            What is in the world of a held game, a picture of it from any side, and play on from the shown tick
  sausage loop run TAKE                    Play a take without a window or GPU and compare it with the recording
  sausage tape timeline|perf|video DIR     Inspect a take, its costs, or render it to MP4/WebM/GIF
  sausage tape diff A B                    The first tick and field in which two takes differ
  sausage x [NAME] [ARGS]                  This game's own tools, from dev/; without a name, which there are
  sausage audio BUS ACTION [STAGE]         Audition a bus in the running game
  sausage perf enable|disable CHANNELS     Choose what the running game measures; so do the switches of `This frame`
  sausage build [--release] [-o PATH]      Build the program that ships, build/<name>, and its assets beside it, build/<name>.packs/
  sausage build --target NAME [-o PATH]    Build the package in [targets.NAME] for this machine
  sausage build --single-file              The same, with the assets in the program
  sausage crash [LOG] [--symbols FOLDER]   Name the places of a crash in Android's log; without LOG it asks the device
  sausage cook                             Cook what changed in assets/ and list it; run, dev, test and build do it themselves
  sausage cook --fix | --show NAME         Write new names (assets/redirects.toml) into scenes; tell what is in one
  sausage edit query|pick [SCENE] ...      What is in a scene by words, tag, kind or near a place, and what is under a pixel
  sausage edit discover|inspect ...        What a scene can be built with, and all about one thing in it; no game has to run
  sausage edit look [--frame PATH] ...     The scene that `sausage dev` plays from any place, with names, boxes or colliders over it
  sausage edit place|move|set|delete ...   Changes a scene and writes its file; batch makes many changes at once, undo takes one back
  sausage editor                           Play with the editor open: the scene in the window, to change by mouse; F4 opens and shuts it
  sausage pack plan                        Which asset goes into which pack, and by which rule; builds nothing
  sausage pack MOD_FOLDER [--sdk FILE]     Make a mod, a .patty, of a folder with a pack.toml; -o FILE
  sausage pack inspect|diff FILE [NEW]     What is in a .patty and whether it is whole, or what a new one makes a player get
  sausage font FONT.ttf NAME               Make assets/NAME.png and NAME.face.json, for text.FontMetrics; --chars, --px
  sausage check                            Check types and ownership, and that nothing for development ships
  sausage test [-k PAT] [--max-allocs N]   Run tests, and then hold each tick to N heap allocations
  sausage sync [PATH] [--engine PATH]      Copy the engine's packages into .sausage/; the verbs above do it themselves
  sausage doctor                           Look for blood, clang, wasm-ld, cmake, ninja, bun, ffmpeg, git, curl, tar and a Vulkan driver
  sausage toolchain install <ver>          Get a release of the engine; also list, default, use and uninstall
  sausage update [--check]                 Get the latest release of the engine; no game changes
  sausage guide [topic]                    Explain a topic
  sausage --version | -V                   Which release this is, its Blood, and what the game around you asks for

Topics: overview, project, spine, play, api, traps, test, options, ship, releases, licenses, rings, world, hotreload, ask, say, request, observe, dvr, commands, json, input, audio, assets, packs, delivery, mods, scenes, edit, inspect, figures, looks, geo, jobs, ui, net, online, voice, headset, steam

Begin with spine, then play, api and traps.
