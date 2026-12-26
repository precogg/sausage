#!/usr/bin/env bun
/**
 * Build and run patty.c, the test of the reader of packs in csrc/patty.c. It needs nothing built before, and from any directory:
 *
 *     bun packages/sdl3/tests/patty.ts [--sanitize address|undefined|thread]       (undefined and thread: not on Windows)
 */
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { delimiter, join, resolve } from "node:path";
import { parseArgs } from "node:util";
import { WINDOWS, capture, fail, program, run } from "../../../tools/lib/run";

const PACKAGE = resolve(import.meta.dir, "..");
const CC = process.env.CC ?? "clang";

const { sanitize } = parseArgs({ options: { sanitize: { type: "string" } } }).values;
if (sanitize && !["address", "undefined", "thread"].includes(sanitize)) fail("--sanitize takes address, undefined or thread", 2);
if (WINDOWS && sanitize && sanitize !== "address") fail(`--sanitize ${sanitize} is for Linux and macOS`, 2);

const tmp = mkdtempSync(join(tmpdir(), "patty-"));
process.on("exit", () => rmSync(tmp, { recursive: true, force: true, maxRetries: 5 }));
const exe = join(tmp, program("patty"));
const flags = ["-O2", "-g", "-Wall", "-Wextra", "-Werror"];
const sanitizer = sanitize ? [`-fsanitize=${sanitize}`, "-fno-omit-frame-pointer", ...(sanitize === "undefined" ? ["-fno-sanitize-recover=all"] : [])] : [];
const env: Record<string, string> = {};

if (WINDOWS) {
  // Linked as clang-cl does: only that way does ASan go with the C runtime.
  const object = join(tmp, "patty.obj");
  run([CC, "-std=gnu11", ...flags, ...sanitizer, "-fms-runtime-lib=dll", "-D_CRT_SECURE_NO_WARNINGS", "-c", "tests/patty.c", "-o", object], { cwd: PACKAGE });
  run([CC, "--driver-mode=cl", "/nologo", "/MD", ...sanitizer.slice(0, 1), object, `/Fe${exe}`], { cwd: PACKAGE });
  // ASan's runtime is a DLL next to clang's own libraries.
  if (sanitize) env.PATH = join(capture([CC, "-print-resource-dir"])!, "lib/windows") + delimiter + process.env.PATH;
} else {
  run([CC, "-std=gnu11", ...flags, ...sanitizer, "tests/patty.c", "-lpthread", "-o", exe], { cwd: PACKAGE });
}
run([exe, resolve(PACKAGE, "../assets/vectors/patty_v1.txt"), tmp], { env });
