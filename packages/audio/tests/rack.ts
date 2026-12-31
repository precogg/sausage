#!/usr/bin/env bun
/**
 * Build and run rack.c. Linux only, as it replaces malloc with the linker's --wrap. After tools/build_deps.ts:
 *
 *     bun packages/audio/tests/rack.ts       CFLAGS can add sanitizers
 */
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { fail, run } from "../../../tools/lib/run";

if (process.platform !== "linux") fail("rack.ts needs Linux: it replaces malloc with the linker's --wrap", 2);

const cwd = resolve(import.meta.dir, "..");
const tmp = mkdtempSync(join(tmpdir(), "rack-"));
process.on("exit", () => rmSync(tmp, { recursive: true, force: true }));
const exe = join(tmp, "rack");
const extra = (process.env.CFLAGS ?? "").split(/\s+/).filter(Boolean);
run([
  process.env.CC ?? "clang", "-O2", "-g", "-Wall", "-Wextra", "-Werror", ...extra, "-Ivendor/include", "tests/rack.c", "csrc/decode.c",
  "-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free",
  "-Lvendor/lib", "-lSDL3", "-lm", "-ldl", "-lpthread", "-o", exe,
], { cwd });
run([exe], { cwd });
