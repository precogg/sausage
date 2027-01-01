#!/usr/bin/env bun
/**
 * Build and run streams.c. From any directory, after tools/build_deps.ts:
 *
 *     bun packages/audio/tests/streams.ts [--sanitize address|thread]       (thread: not on Windows)
 */
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { delimiter, join, parse, resolve } from "node:path";
import { parseArgs } from "node:util";
import { WINDOWS, capture, fail, program, run } from "../../../tools/lib/run";

const PACKAGE = resolve(import.meta.dir, "..");
const CC = process.env.CC ?? "clang";
const SOURCES = ["tests/streams.c", "csrc/mixer.c", "csrc/decode.c"];
// As in ../package.blood.
const WINDOWS_LIBS = ["SDL3", "user32", "gdi32", "winmm", "imm32", "ole32", "oleaut32", "version", "uuid", "advapi32", "setupapi", "shell32"];

const { sanitize } = parseArgs({ options: { sanitize: { type: "string" } } }).values;
if (sanitize && !["address", "thread"].includes(sanitize)) fail("--sanitize takes address or thread", 2);
if (WINDOWS && sanitize === "thread") fail("Clang has no thread sanitizer for Windows: run this one on Linux", 2);

const tmp = mkdtempSync(join(tmpdir(), "streams-"));
process.on("exit", () => rmSync(tmp, { recursive: true, force: true, maxRetries: 5 }));
const exe = join(tmp, program("streams"));
const sanitizer = sanitize ? [`-fsanitize=${sanitize}`] : [];
const compile = [
  CC, "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
  ...(sanitize ? ["-fno-omit-frame-pointer"] : []), ...sanitizer, "-Ivendor/include", "-Icsrc",
];
const env: Record<string, string> = { SDL_AUDIO_DRIVER: "dummy" };

if (WINDOWS) {
  // Linked as clang-cl does: only that way does ASan go with the C runtime of SDL3.lib, which is /MD.
  const objects = SOURCES.map((source) => join(tmp, `${parse(source).name}.obj`));
  SOURCES.forEach((source, i) =>
    run([...compile, "-fms-runtime-lib=dll", "-D_CRT_SECURE_NO_WARNINGS", "-c", source, "-o", objects[i]], { cwd: PACKAGE }));
  run([
    CC, "--driver-mode=cl", "/nologo", "/MD", ...sanitizer, ...objects, `/Fe${exe}`,
    "/link", "/libpath:vendor/lib", ...WINDOWS_LIBS.map((lib) => `${lib}.lib`),
  ], { cwd: PACKAGE });
  // ASan's runtime is a DLL next to clang's own libraries.
  if (sanitize) env.PATH = join(capture([CC, "-print-resource-dir"])!, "lib/windows") + delimiter + process.env.PATH;
} else {
  run([...compile, ...SOURCES, "-Lvendor/lib", "-lSDL3", "-lm", "-ldl", "-lpthread", "-o", exe], { cwd: PACKAGE });
}

const tone = readFileSync(join(PACKAGE, "src/tone_tests.blood"), "utf8").split('"""')[1];
run([exe], { env, input: Buffer.from(tone, "base64") });
