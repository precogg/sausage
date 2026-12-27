#!/usr/bin/env bun
/**
 * The tests of packages/jolt with the address sanitizer in the shim (../csrc) too. After tools/build_deps.ts, on Linux:
 *
 *     bun packages/jolt/tests/asan.ts [-k TEXT ...]      the rest goes to `blood test`
 *
 * `blood test --asan` alone links the shim that ships, which is built without it. Here the tests run in a copy of the package and
 * what it depends on, in build/jolt_asan, and only that copy has the sanitized shim: a manifest cannot choose a library by
 * sanitizer, and in the package's own vendor/ every other test and game would link it.
 */
import { cpSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join, posix } from "node:path";
import { ROOT, fail, run } from "../../../tools/lib/run";

if (process.platform !== "linux") fail("this runs on Linux only", 2);
const COPY = join(ROOT, "build/jolt_asan");
const SHIM = "libjolt_shim.a";

run(["bun", join(ROOT, "tools/build_deps.ts"), "--shim-asan"]);
if (!existsSync(join(ROOT, "packages/jolt/vendor/lib", SHIM))) fail("packages/jolt has no libraries yet: run tools/build_deps.ts first");

const packages = new Set<string>();
(function add(folder: string): void {
  if (packages.has(folder)) return;
  packages.add(folder);
  for (const [, path] of readFileSync(join(ROOT, folder, "package.blood"), "utf8").matchAll(/path:\s*"([^"]+)"/g)) add(posix.join(folder, path));
})("packages/jolt");

rmSync(COPY, { recursive: true, force: true });
mkdirSync(COPY, { recursive: true });
for (const folder of packages) cpSync(join(ROOT, folder), join(COPY, folder), { recursive: true, preserveTimestamps: true });
cpSync(join(ROOT, "vendor/build/jolt_shim_asan", SHIM), join(COPY, "packages/jolt/vendor/lib", SHIM));
cpSync(join(ROOT, "package.lock"), join(COPY, "package.lock"));
const members = readFileSync(join(ROOT, "workspace.blood"), "utf8");
writeFileSync(join(COPY, "workspace.blood"), members.replace(/^\s*"([^"]+)",?[^\n]*\n/gm, (line, member) => (packages.has(member) ? line : "")));

// A verdict from before must not stand in for a run with another library.
run(["blood", "test", "packages/jolt", "--asan", ...process.argv.slice(2)], { cwd: COPY, env: { BLOOD_NO_VERDICT_CACHE: "1" } });
