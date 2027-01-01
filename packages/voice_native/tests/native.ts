#!/usr/bin/env bun
/**
 * Build and run native.c, after `bun tools/build_deps.ts --with voice`:
 *
 *     bun packages/voice_native/tests/native.ts [--sanitize]       (the address sanitizer over the shims, not over libopus:
 *                                                                   fuzz.ts has that too)
 */
import { delimiter, join } from "node:path";
import { parseArgs } from "node:util";
import { WINDOWS, capture, program, run } from "../../../tools/lib/run";
import { CC, compile, scratch } from "./build";

const { sanitize } = parseArgs({ options: { sanitize: { type: "boolean" } } }).values;
const dir = scratch("voice-native");
const exe = join(dir, program("native"));
const flags = sanitize ? ["-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"] : [];
// Only this linker can put something in front of malloc.
if (process.platform === "linux" && !sanitize) flags.push("-DWRAPPED", "-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc");
compile(exe, ["tests/native.c", "csrc/opus_shim.c", "csrc/mic_sdl3.c"], flags);
// ASan's runtime is a DLL next to clang's own libraries.
const env = WINDOWS && sanitize ? { PATH: join(capture([CC, "-print-resource-dir"])!, "lib/windows") + delimiter + process.env.PATH } : {};
run([exe, join(dir, "speech.raw")], { env });
