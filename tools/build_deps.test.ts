/**
 * Unit tests for ADR 0111 Slice 1: full-input upstream and jolt_shim stamps (`tools/lib/dep_stamps.ts`).
 */
import { afterAll, expect, test } from "bun:test";
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import {
  type ToolchainIdentity,
  computeDepStamp,
  computeEnvironmentHash,
  computeJoltShimStamp,
} from "./lib/dep_stamps";

const dirs: string[] = [];
afterAll(() => dirs.forEach((d) => rmSync(d, { recursive: true, force: true })));

function makeFixture(): { root: string; cmakeDir: string; csrcDir: string; tc: ToolchainIdentity } {
  const root = mkdtempSync(join(tmpdir(), "sausage-stamps-"));
  dirs.push(root);
  const put = (rel: string, content: string) => {
    mkdirSync(dirname(join(root, rel)), { recursive: true });
    writeFileSync(join(root, rel), content);
  };
  put("tools/build_deps.ts", "const SODIUM_FLAGS = ['-O2'];\n");
  put("tools/lib/vulkan_clock.c", "/* timestamp queries */");
  put("tools/lib/vulkan_clock.cmake", "# SDL adapter");
  put("tools/lib/sources.ts", "export const PINS = {};\n");
  put("tools/lib/licenses.ts", "export const LICENSES = {};\n");
  put("tools/lib/run.ts", "export const ROOT = '';\n");
  put("vendor/install/lib/cmake/Jolt/JoltConfig.cmake", "set(JPH_USE_AVX2 ON)\n");
  put("packages/jolt/csrc/CMakeLists.txt", "add_library(jolt_shim STATIC jolt_shim.cpp)\n");
  put("packages/jolt/csrc/jolt_shim.cpp", "int shim() { return 1; }\n");
  return {
    root,
    cmakeDir: join(root, "vendor/install/lib/cmake/Jolt"),
    csrcDir: join(root, "packages/jolt/csrc"),
    tc: {
      platform: "linux",
      arch: "x64",
      deploymentTarget: "",
      cc: "gcc",
      ccVersion: "gcc (Ubuntu 13.3.0) 13.3.0",
      cxx: "g++",
      cxxVersion: "g++ (Ubuntu 13.3.0) 13.3.0",
      ar: "ar",
    },
  };
}

test("upstream stamp invalidates on recipe-only edits, compiler version changes, arch, and deployment target", () => {
  const f = makeFixture();
  const baseEnv = computeEnvironmentHash(f.root, f.tc);
  const baseStamp = computeDepStamp("pin-sha-1", ["-O2"], baseEnv);
  expect(computeDepStamp("pin-sha-1", ["-O2"], computeEnvironmentHash(f.root, f.tc))).toBe(baseStamp);

  // Recipe-only change (e.g. sodiumFileFlags edit in tools/build_deps.ts) against a restored cache invalidates the stamp.
  writeFileSync(join(f.root, "tools/build_deps.ts"), "const SODIUM_FLAGS = ['-O2', '-fwrapv'];\n");
  const afterRecipe = computeDepStamp("pin-sha-1", ["-O2"], computeEnvironmentHash(f.root, f.tc));
  expect(afterRecipe).not.toBe(baseStamp);

  // Compiler version change invalidates.
  const newerCompiler = computeEnvironmentHash(f.root, { ...f.tc, ccVersion: "gcc (Ubuntu 14.2.0) 14.2.0" });
  expect(computeDepStamp("pin-sha-1", ["-O2"], newerCompiler)).not.toBe(afterRecipe);

  // Architecture change invalidates.
  const armEnv = computeEnvironmentHash(f.root, { ...f.tc, arch: "arm64" });
  expect(computeDepStamp("pin-sha-1", ["-O2"], armEnv)).not.toBe(afterRecipe);

  // macOS deployment target change invalidates.
  const mac15 = computeEnvironmentHash(f.root, { ...f.tc, platform: "darwin", deploymentTarget: "15.0" });
  const mac14 = computeEnvironmentHash(f.root, { ...f.tc, platform: "darwin", deploymentTarget: "14.0" });
  expect(computeDepStamp("pin-sha-1", ["-O2"], mac15)).not.toBe(computeDepStamp("pin-sha-1", ["-O2"], mac14));
});

test("jolt_shim stamp invalidates on csrc edits, Jolt stamp, Jolt CMake config, flags, and toolchain/recipe changes", () => {
  const f = makeFixture();
  const env = computeEnvironmentHash(f.root, f.tc);
  const base = computeJoltShimStamp({
    envHash: env,
    flags: ["-DCMAKE_BUILD_TYPE=Release"],
    joltStamp: "jolt-stamp-a",
    joltCmakeDir: f.cmakeDir,
    csrcDir: f.csrcDir,
  });

  // Identical inputs give identical stamp.
  expect(
    computeJoltShimStamp({
      envHash: env,
      flags: ["-DCMAKE_BUILD_TYPE=Release"],
      joltStamp: "jolt-stamp-a",
      joltCmakeDir: f.cmakeDir,
      csrcDir: f.csrcDir,
    }),
  ).toBe(base);

  // Changing flags invalidates.
  expect(
    computeJoltShimStamp({
      envHash: env,
      flags: ["-DCMAKE_BUILD_TYPE=Release", "/D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH"],
      joltStamp: "jolt-stamp-a",
      joltCmakeDir: f.cmakeDir,
      csrcDir: f.csrcDir,
    }),
  ).not.toBe(base);

  // Changing Jolt stamp invalidates.
  expect(
    computeJoltShimStamp({
      envHash: env,
      flags: ["-DCMAKE_BUILD_TYPE=Release"],
      joltStamp: "jolt-stamp-b",
      joltCmakeDir: f.cmakeDir,
      csrcDir: f.csrcDir,
    }),
  ).not.toBe(base);

  // Changing installed Jolt CMake config invalidates.
  writeFileSync(join(f.cmakeDir, "JoltConfig.cmake"), "set(JPH_USE_AVX2 OFF)\n");
  const afterCmake = computeJoltShimStamp({
    envHash: env,
    flags: ["-DCMAKE_BUILD_TYPE=Release"],
    joltStamp: "jolt-stamp-a",
    joltCmakeDir: f.cmakeDir,
    csrcDir: f.csrcDir,
  });
  expect(afterCmake).not.toBe(base);

  // Editing any file under packages/jolt/csrc/ invalidates.
  writeFileSync(join(f.csrcDir, "jolt_shim.cpp"), "int shim() { return 2; }\n");
  const afterCsrc = computeJoltShimStamp({
    envHash: env,
    flags: ["-DCMAKE_BUILD_TYPE=Release"],
    joltStamp: "jolt-stamp-a",
    joltCmakeDir: f.cmakeDir,
    csrcDir: f.csrcDir,
  });
  expect(afterCsrc).not.toBe(afterCmake);
});
