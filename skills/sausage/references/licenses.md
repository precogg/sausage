# Licences: What Has to Come With Your Game

A game has the work of others in it, and most of them ask that their notice comes along. `sausage build` puts the texts into `licenses/` beside the program: those of what this game links, and no others. Hand that folder out with the program and its packs, on every platform and in every store. `sausage pack plan` lists it without building.

This says what the files are and what they ask for, in short. It is not legal advice, and the texts themselves decide.

Check each target separately. A game made with --preset sdl-jolt --web ships different notices in build/licenses/ and build/web/licenses/. Keep both sets beside their respective programs.

## What the engine brings

  blood.txt         Blood's standard library and packages, with code of others in them. MIT, and others like it: the notices come along
  pcg.txt           core.Rng. MIT: the notice comes along
  fsr.txt           The renderer: a larger and a sharper picture, after AMD's. MIT: the notice comes along
  fxaa.txt          The renderer: smooth edges, after NVIDIA's. BSD: the notice comes along, and their name is not used to advertise
  tonemap.txt       The renderer: curves of Godot and Baking Lab. MIT: the notice comes along
  SDL3.txt          Window, input, GPU and sound. zlib: asks for nothing in a program. Parts of it are under MIT, BSD and the like: their notices come along
  Jolt.txt          Physics. MIT: the notice comes along
  bbox3d-LICENSE, bbox3d-THIRD-PARTY-NOTICES.md   Physics with packages/box3d. Ship both files.
  bgpu-LICENSE, bgpu-THIRD-PARTY-NOTICES.md       Graphics with packages/gpu_bgpu, including bnaga. Ship both files.
  baudio-LICENSE, baudio-THIRD-PARTY-NOTICES.md   Audio with packages/audio_baudio and its native output. Ship both files.
  baudio-mp3-notice.md   Ship this alongside both baudio files above when using audio_mp3.
  stdc++.txt, gcc_eh.txt   Linux only: the C++ runtime of GCC. An exception to the GPL lets any program have it; notices of parts come along
  stb_vorbis.txt    Reads .ogg. Public domain or MIT, as you choose
  enet.txt          Only with packages/net. MIT: the notice comes along
  sodium.txt        Only with packages/net: libsodium, for sealed play. ISC, and BSD for its SHA-512 and scrypt: the notices come along
  opus.txt          Only with packages/voice_native. BSD: the notice comes along, and no name of theirs is used to advertise. Its patent licences are named in it
  openxr_loader.txt  Only with packages/openxr. Apache-2.0, with JsonCpp in it, which is public domain or MIT: the text and the notices come along

The fonts and tools of `sausage dev` do not ship, and so are not in it.

## What you bring

Put a file into `licenses/` in your game's folder for each font, sound, model or piece of code of others that asks for it, such as licenses/Lato-OFL.txt. All files there ship, but no folders in it. A font under the SIL Open Font License wants its text and its copyright with it, also as an atlas of `sausage font`.

A package from elsewhere (`source: .Git`) ships its own LICENSE, NOTICE or COPYING as PACKAGE-LICENSE. When the licence sits above the fetched directory, a local package that depends directly on it can supply licenses/PACKAGE-LICENSE.

## When the build refuses: build.missing_license

A library ships and its text is not there. For one of the engine's, run what the message says in the engine's folder: builds from before 2026-12-25 had no texts. For a package of yours that links vendor/lib/libfoo.a, put foo.txt into its vendor/licenses/, or into licenses/ of the game. An archive whose name ends in _shim counts as the package's own code.

## Steam

packages/steam is the engine's own code and has nothing of Valve's in it. The library beside your program (libsteam_api.so, steam_api64.dll, libsteam_api.dylib) is Valve's. You get it from the Steamworks SDK, under the agreement that you accepted there, and that agreement says how you may hand it out. So the engine has no text for it and `sausage build` puts none: read the agreement and the notices in the SDK, and put into licenses/ what they ask for.

## Credits

A folder beside the program is where such texts are usually looked for. On a system where a player cannot open it, such as a console or a phone, show them in the game: copy them into assets/ and read them by name.
