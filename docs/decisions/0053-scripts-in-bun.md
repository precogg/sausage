# ADR 0053: Repository Scripts Are TypeScript on Bun

- **Date:** 2026-12-24
- **Status:** Accepted
- **Amended by:** [ADR 0104](0104-releases-versioning-and-installation.md) (narrow exception for pre-Bun/pre-Blood bootstrap installers `tools/install/install.sh` and `tools/install/install.ps1`)

## Context
The scripts beside the engine were Python and `sh`: about 700 lines that run compilers, copy files, check hashes and write a few pictures and sounds. None needed a Python library. `sh` does not run on Windows without Git's, and Python there reads and writes text as the system's code page and turns line endings into CRLF unless each call says otherwise. The people who maintain them prefer TypeScript.

## Decision
1. **Repository scripts are `.ts` files that run with `bun`,** on every platform. There is no `package.json` and nothing to install: they use Bun and its `node:` modules only.
2. **What they share is in `tools/lib`:** running programs, PNG and WAV files, and random numbers.
3. **The engine and the `sausage` command stay in Blood.** Bun is needed to build the native dependencies once per clone, and to work on the engine. A game does not need it once they are built.
4. **Python is still right for a tool that lives in Python,** such as a script inside Blender.
5. **End-user bootstrap installers (`tools/install/install.sh` and `tools/install/install.ps1`) are POSIX `sh` and PowerShell** ([ADR 0104](0104-releases-versioning-and-installation.md)), because users run them before Bun or Blood is installed.

## Proof
All were ported at once. Compared with what Python had made: the sounds and the mesh are the same bytes, and the pictures of the stands have the same pixels (Bun's zlib packs them differently, so the committed files were left alone). For this, `tools/lib/random.ts` gives the numbers of Python's `random.Random`. `tools/build_deps.ts` keeps the stamps of the old script, so existing clones do not build again, and a build from nothing works on Windows.

## Not solved here
- **Linux and macOS have not run the ports yet.** [ADR 0054](0054-compatibility-matrix.md) keeps track of that.
- **Nothing checks the types.** Bun removes them without a look; a check would need `typescript` and Bun's types.
- **Bun's version is not enforced.** They were tried with 1.4.5 and 1.5.0.
