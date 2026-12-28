#!/usr/bin/env bun
/**
 * Checks packages/steam's own declarations of Steamworks against the real SDK, for its owner (ADR 0068). It only compiles
 * and reads files: it never loads libsteam_api and never starts Steam.
 *
 *     bun tools/steam_sdk_check.ts <steamworks_sdk folder>
 *
 * 1. Compiles packages/steam/check/sdk_check.cpp against <sdk>/public, which compares every declaration, struct size, field
 *    place, enum value, callback id, limit and interface version with the SDK's. Run it on each platform that ships: Valve
 *    packs structs differently on Windows.
 * 2. Lists the exports of each redistributable library in <sdk>/redistributable_bin (with llvm-nm or nm, or objdump for the
 *    DLL, which read the file without loading it) and names any symbol the shim looks for that one lacks.
 */
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { ROOT, WINDOWS, fail } from "./lib/run";

/** What a program prints, or undefined when it is not here or fails: several are tried in turn. */
function tryCapture(cmd: string[]): string | undefined {
  try {
    const done = Bun.spawnSync(cmd, { stdin: "ignore", stdout: "pipe", stderr: "ignore" });
    return done.exitCode === 0 ? done.stdout.toString() : undefined;
  } catch {
    return undefined;
  }
}

/** The last word of each line, without the underscore that macOS puts before a C name. */
function lastWords(text: string): string[] {
  return text.split("\n").map((line) => line.trim().split(/\s+/).pop()!.replace(/^_/, "")).filter((name) => name !== "");
}

/**
 * The names a library exports, or undefined when no program here can read them. An empty list counts as unread: nm finds "no
 * symbols" in a DLL and still succeeds, because a DLL's exports are in a table of their own, which objdump -p prints.
 */
function exportsOf(lib: string): Set<string> | undefined {
  if (lib.endsWith(".dll")) {
    for (const tool of ["llvm-objdump", "objdump"]) {
      // From the heading of the table (LLVM's or GNU's) to the next empty line, so that no imported name counts.
      const table = tryCapture([tool, "-p", lib])?.replaceAll("\r", "").match(/^(?:Export Table:|\[Ordinal\/Name Pointer\] Table).*\n([^]*?)(?:\n\s*\n|$(?![^]))/m);
      const names = lastWords(table?.[1] ?? "");
      if (names.length > 0) return new Set(names);
    }
    return undefined;
  }
  for (const cmd of [
    ["llvm-nm", "--defined-only", "--extern-only", "--dynamic", lib],
    ["llvm-nm", "--defined-only", "--extern-only", lib],
    ["nm", "-D", "--defined-only", lib],
    ["nm", "-gU", lib],
  ]) {
    const names = lastWords(tryCapture(cmd) ?? "");
    if (names.length > 0) return new Set(names);
  }
  return undefined;
}

const sdk = process.argv[2];
if (!sdk) fail("usage: bun tools/steam_sdk_check.ts <steamworks_sdk folder>");
const headers = join(sdk, "public");
if (!existsSync(join(headers, "steam", "steam_api_flat.h"))) fail(`no public/steam/steam_api_flat.h in ${sdk}: give the folder the SDK's zip unpacks to`);

const csrc = join(ROOT, "packages/steam/csrc");
const check = join(ROOT, "packages/steam/check/sdk_check.cpp");
let failed = false;

// 1. The declarations.
const cmd = WINDOWS
  ? ["clang-cl", "/nologo", "/std:c++17", "/Zs", `-I${headers}`, `-I${csrc}`, check]
  : ["c++", "-std=c++17", "-fsyntax-only", "-Wno-invalid-offsetof", `-I${headers}`, `-I${csrc}`, check];
const compiled = Bun.spawnSync(cmd, { stdout: "pipe", stderr: "pipe" });
if (compiled.exitCode === 0) {
  console.log(`ok   declarations match the SDK's headers on ${process.platform}`);
} else {
  failed = true;
  console.log(`FAIL declarations differ from the SDK's headers on ${process.platform}:`);
  console.log((compiled.stderr.toString() + compiled.stdout.toString()).trim());
}

// 2. The exports.
const wanted = [...readFileSync(join(csrc, "steam_flat.h"), "utf8").matchAll(/^\s*X\([^,]+,\s*(\w+),/gm)].map((m) => m[1]);
/** Interfaces of which the shim takes the version that it finds, so one accessor in the range is enough. */
const ranges = [...readFileSync(join(csrc, "steam_flat.h"), "utf8").matchAll(/^#define SG_(APPS|UGC)_ACCESSOR "(\w+)%03u"/gm)].map((m) => {
  const limit = (end: string) => Number(readFileSync(join(csrc, "steam_flat.h"), "utf8").match(new RegExp(`SG_${m[1]}_VERSION_${end} = (\\d+)`))![1]);
  return { prefix: m[2]!, from: limit("MIN"), to: limit("MAX") };
});
const libraries = ["linux64/libsteam_api.so", "win64/steam_api64.dll", "osx/libsteam_api.dylib"];
for (const rel of libraries) {
  const lib = join(sdk, "redistributable_bin", rel);
  if (!existsSync(lib)) continue;
  const names = exportsOf(lib);
  if (names === undefined) {
    console.log(`skip ${rel}: no ${rel.endsWith(".dll") ? "llvm-objdump or objdump" : "llvm-nm or nm"} here that reads it`);
    continue;
  }
  const missing = wanted.filter((name) => !names.has(name));
  const found: string[] = [];
  for (const { prefix, from, to } of ranges) {
    const version = Array.from({ length: to - from + 1 }, (_, i) => `${prefix}${String(from + i).padStart(3, "0")}`).filter((name) => names.has(name));
    if (version.length > 0) found.push(...version);
    else missing.push(`${prefix}${String(from).padStart(3, "0")} to ${to}`);
  }
  if (missing.length === 0) console.log(`ok   ${rel} exports all ${wanted.length} symbols, and ${found.join(", ")}`);
  else {
    failed = true;
    console.log(`FAIL ${rel} lacks: ${missing.join(", ")}`);
  }
}
process.exit(failed ? 1 : 0);
