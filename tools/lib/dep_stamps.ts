/**
 * Content-hash stamp computation for native dependency builds (`tools/build_deps.ts`, ADR 0111).
 *
 * Every upstream stamp includes the effective compiler identity/version, target architecture, macOS deployment target,
 * and build recipe files so broad cache `restore-keys` never silently reuse obsolete binaries after a recipe change.
 * The `jolt_shim` stamp additionally hashes the installed Jolt stamp, installed Jolt CMake configuration, and the
 * complete `packages/jolt/csrc/` tree while keeping ASan builds completely separate.
 */
import { createHash } from "node:crypto";
import { existsSync, readFileSync, readdirSync } from "node:fs";
import { join } from "node:path";

export const RECIPE_FILES = [
  "tools/build_deps.ts",
  "tools/lib/vulkan_clock.c",
  "tools/lib/vulkan_clock.cmake",
  "tools/lib/sources.ts",
  "tools/lib/licenses.ts",
  "tools/lib/run.ts",
] as const;

export type ToolchainIdentity = {
  platform: string;
  arch: string;
  deploymentTarget: string;
  cc: string;
  ccVersion: string;
  cxx: string;
  cxxVersion: string;
  ar: string;
};

/** Sorted recursive listing of regular files below `dir` as POSIX-style relative paths. */
export function walkFiles(dir: string, prefix = ""): string[] {
  if (!existsSync(dir)) return [];
  const out: string[] = [];
  for (const entry of readdirSync(dir, { withFileTypes: true }).sort((a, b) => (a.name < b.name ? -1 : a.name > b.name ? 1 : 0))) {
    const rel = prefix ? `${prefix}/${entry.name}` : entry.name;
    const full = join(dir, entry.name);
    if (entry.isDirectory()) out.push(...walkFiles(full, rel));
    else if (entry.isFile()) out.push(rel);
  }
  return out;
}

/** Deterministic SHA-256 over a set of file paths relative to `root`. */
export function hashFileList(root: string, relPaths: readonly string[]): string {
  const h = createHash("sha256");
  for (const rel of [...relPaths].sort()) {
    const full = join(root, rel);
    h.update(`file:${rel}\0`);
    if (existsSync(full)) h.update(readFileSync(full));
    else h.update("<missing>");
    h.update("\0");
  }
  return h.digest("hex");
}

/** Deterministic SHA-256 over an entire directory tree. */
export function hashDirectoryTree(dir: string): string {
  const files = walkFiles(dir);
  return hashFileList(dir, files);
}

/** Deterministic SHA-256 of the host toolchain identity and build recipe files. */
export function computeEnvironmentHash(root: string, toolchain: ToolchainIdentity, recipeFiles: readonly string[] = RECIPE_FILES): string {
  const h = createHash("sha256");
  h.update(JSON.stringify(toolchain));
  h.update("\n");
  h.update(hashFileList(root, recipeFiles));
  return h.digest("hex");
}

/** Stamp key for an upstream dependency in `build_deps.ts`. */
export function computeDepStamp(pin: string, flags: readonly string[], envHash: string): string {
  return createHash("sha256").update([pin, ...flags, `env:${envHash}`].join("\n")).digest("hex");
}

/** Stamp key for `jolt_shim`, hashing toolchain/recipe, flags, Jolt stamp & CMake config, and all of `packages/jolt/csrc/`. */
export function computeJoltShimStamp(opts: {
  envHash: string;
  flags: readonly string[];
  joltStamp: string;
  joltCmakeDir: string;
  csrcDir: string;
}): string {
  return createHash("sha256")
    .update(
      [
        "jolt_shim:v1",
        `env:${opts.envHash}`,
        `jolt_stamp:${opts.joltStamp}`,
        `jolt_cmake:${hashDirectoryTree(opts.joltCmakeDir)}`,
        `csrc:${hashDirectoryTree(opts.csrcDir)}`,
        ...opts.flags,
      ].join("\n"),
    )
    .digest("hex");
}
