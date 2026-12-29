#!/usr/bin/env bun
/**
 * Build and run library.c against the libsodium that ships, after `bun tools/build_deps.ts`:
 *
 *     bun packages/net/tests/library.ts
 */
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { WINDOWS, program, run } from "../../../tools/lib/run";

const PACKAGE = resolve(import.meta.dir, "..");
const CC = process.env.CC ?? (WINDOWS ? "clang-cl" : "clang");

const dir = mkdtempSync(join(tmpdir(), "net-library-"));
process.on("exit", () => rmSync(dir, { recursive: true, force: true, maxRetries: 5 }));
const exe = join(dir, program("library"));
const cmd = WINDOWS
  ? [CC, "/nologo", "/O2", "/MD", "/W4", "/WX", "/DSODIUM_STATIC", "/Ivendor/include", "tests/library.c", `/Fo${join(dir, "library.obj")}`, `/Fe${exe}`, "/link", "/libpath:vendor/lib", "sodium.lib", "advapi32.lib"]
  : [CC, "-std=c11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-Ivendor/include", "tests/library.c", "-Lvendor/lib", "-lsodium", "-lpthread", "-o", exe];
run(cmd, { cwd: PACKAGE });
run([exe]);
