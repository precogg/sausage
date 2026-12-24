#!/usr/bin/env bun
/**
 * Fetch and build the pinned static C/C++ dependencies, then stage them where the Ring 2 packages link them.
 *
 *     bun tools/build_deps.ts                 SDL3, JoltPhysics, ENet, stb_vorbis and the Jolt shim
 *     bun tools/build_deps.ts --shim-only     only the Jolt shim, after editing packages/jolt/csrc
 *
 * Sources, builds and installs live in vendor/. Every step is skipped while its pin and flags are unchanged. A new git
 * worktree starts from a copy of what the main checkout has built.
 */
import { createHash } from "node:crypto";
import { constants, copyFileSync, cpSync, existsSync, mkdirSync, readFileSync, readdirSync, renameSync, rmSync, statSync, utimesSync, writeFileSync } from "node:fs";
import { basename, dirname, isAbsolute, join, parse } from "node:path";
import { parseArgs } from "node:util";
import { ROOT, WINDOWS, capture, fail, run } from "./lib/run";

const PACKAGES = join(ROOT, "packages");
const VENDOR = join(ROOT, "vendor");
const SRC = join(VENDOR, "src");
const BUILD = join(VENDOR, "build");
const INSTALL = join(VENDOR, "install");

// Commits, not tags: a tag can be moved.
const PINS = {
  SDL: ["https://github.com/libsdl-org/SDL.git", "4efb4a0d95e8187a77f2574d197e6843e483c5bf"], // release-3.4.22
  JoltPhysics: ["https://github.com/jrouwe/JoltPhysics.git", "cf16769bb0ede9c45d57d06068ff0689e9702f5c"], // v5.7.0
  enet: ["https://github.com/lsalzman/enet.git", "dc48f76192d0bf144f507c26625d2c6f4a106108"], // v1.3.9
  stb: ["https://github.com/nothings/stb.git", "21866938dc8288aec83f31bb02e655a0d3847cd7"], // stb_vorbis 1.25, public domain or MIT
} as const;
type Dependency = keyof typeof PINS;

// Blood links against the MSVC ABI on Windows, so MinGW's gcc cannot build these there.
const [CC, CXX, AR] = WINDOWS ? ["clang-cl", "clang-cl", "llvm-ar"] : ["gcc", "g++", "ar"];

const libName = (name: string) => (WINDOWS ? `${name}.lib` : `lib${name}.a`);
const installed = (lib: string) => join(INSTALL, "lib", lib);

const SDL_LIB = libName(WINDOWS ? "SDL3-static" : "SDL3");

const CMAKE_COMMON = [
  "-DCMAKE_BUILD_TYPE=Release",
  `-DCMAKE_C_COMPILER=${CC}`,
  `-DCMAKE_CXX_COMPILER=${CXX}`,
  "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
];
// A new Visual Studio's STL turns down the Clang releases before it, though they compile what Jolt uses.
const STL_FLAGS = WINDOWS ? ["-DCMAKE_CXX_FLAGS_INIT=/D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH"] : [];
const JOLT_FLAGS = [
  ...STL_FLAGS,
  "-DTARGET_UNIT_TESTS=OFF",
  "-DTARGET_HELLO_WORLD=OFF",
  "-DTARGET_PERFORMANCE_TEST=OFF",
  "-DTARGET_SAMPLES=OFF",
  "-DTARGET_VIEWER=OFF",
  "-DENABLE_ALL_WARNINGS=OFF",
  "-DINTERPROCEDURAL_OPTIMIZATION=OFF",
  "-DDOUBLE_PRECISION=OFF",
  "-DJPH_PROFILE_ENABLED=OFF",
  "-DJPH_DEBUG_RENDERER=OFF",
  "-DGENERATE_DEBUG_SYMBOLS=OFF",
  "-DUSE_STATIC_MSVC_RUNTIME_LIBRARY=OFF",
];
const SDL_FLAGS = [
  "-DSDL_SHARED=OFF",
  "-DSDL_STATIC=ON",
  "-DSDL_TESTS=OFF",
  "-DSDL_EXAMPLES=OFF",
  "-DSDL_INSTALL_TESTS=OFF",
  "-DSDL_X11_XSCRNSAVER=OFF",
];
const ENET_FLAGS = WINDOWS
  ? ["/O2", "/MD"] // enet's win32.c needs no HAS_* answers
  : [
      "-O2", "-fPIC",
      "-DHAS_FCNTL=1", "-DHAS_POLL=1", "-DHAS_GETADDRINFO=1",
      "-DHAS_GETNAMEINFO=1", "-DHAS_GETHOSTBYNAME_R=1", "-DHAS_GETHOSTBYADDR_R=1",
      "-DHAS_INET_PTON=1", "-DHAS_INET_NTOP=1", "-DHAS_MSGHDR_FLAGS=1",
      "-DHAS_SOCKLEN_T=1",
    ];

function build(cmd: string[], cwd?: string): void {
  run(cmd, { cwd, echo: true });
}

/** With its times, so that whatever is built from the copy is not built again. */
function copyFile(from: string, to: string): void {
  copyFileSync(from, to);
  const { atime, mtime } = statSync(from);
  utimesSync(to, atime, mtime);
}

function copyTree(from: string, to: string): void {
  rmSync(to, { recursive: true, force: true });
  cpSync(from, to, { recursive: true, preserveTimestamps: true });
}

function fetchSource(name: Dependency): string {
  const [url, commit] = PINS[name];
  const dir = join(SRC, name);
  if (!existsSync(join(dir, ".git"))) {
    mkdirSync(dir, { recursive: true });
    build(["git", "init", "--quiet"], dir);
    build(["git", "remote", "add", "origin", url], dir);
  }
  if (capture(["git", "rev-parse", "--verify", "--quiet", "HEAD"], dir) !== commit) {
    build(["git", "fetch", "--depth", "1", "origin", commit], dir);
    build(["git", "checkout", "--quiet", "--detach", commit], dir);
  }
  return dir;
}

/** What is installed under `install`, by the stamps of its builds. */
function stampsOf(install: string): string {
  const dir = join(install, "stamps");
  if (!existsSync(dir)) return "";
  return readdirSync(dir).sort().map((name) => `${name} ${readFileSync(join(dir, name), "utf8")}`).join("\n");
}

/**
 * In a worktree that has built nothing yet, copies the main checkout's install. It is only a start: each step still compares
 * its stamp, and builds what has another pin or other flags here.
 */
function startFromMainCheckout(): void {
  if (existsSync(INSTALL)) return;
  const git = capture(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], ROOT);
  if (!git || basename(git) !== ".git") return;
  const theirs = join(dirname(git), "vendor/install");
  if (theirs === INSTALL) return;
  const stamps = stampsOf(theirs);
  if (!stamps) return;
  const next = `${INSTALL}.next`;
  rmSync(next, { recursive: true, force: true });
  try {
    cpSync(theirs, next, { recursive: true, preserveTimestamps: true, mode: constants.COPYFILE_FICLONE });
  } catch (e) {
    rmSync(next, { recursive: true, force: true });
    console.log(`cannot copy ${theirs}, so everything is built here: ${(e as Error).message}`);
    return;
  }
  // A build there meanwhile takes a stamp away or changes it, and the copy may be half of each.
  if (stampsOf(theirs) !== stamps || stampsOf(next) !== stamps) return rmSync(next, { recursive: true, force: true });
  renameSync(next, INSTALL);
  console.log(`[ok] started from ${theirs}`);
}

/** Runs one dependency's build, unless `output` exists and was built from the same pin and flags. */
function step(name: Dependency, output: string, flags: string[], make: () => void): void {
  const key = createHash("sha256").update([PINS[name][1], ...flags].join("\n")).digest("hex");
  const stamp = join(INSTALL, "stamps", name);
  if (existsSync(output) && existsSync(stamp) && readFileSync(stamp, "utf8") === key) {
    console.log(`[ok] ${name} is up to date`);
    return;
  }
  rmSync(stamp, { force: true }); // while it is being built, nothing vouches for what is there
  make();
  mkdirSync(dirname(stamp), { recursive: true });
  writeFileSync(stamp, key);
}

function cmake(src: string, name: string, flags: string[]): string {
  const dir = join(BUILD, name);
  build(["cmake", "-S", src, "-B", dir, "-G", "Ninja", ...flags, `-DCMAKE_PREFIX_PATH=${INSTALL}`, `-DCMAKE_INSTALL_PREFIX=${INSTALL}`]);
  build(["cmake", "--build", dir, "--parallel"]);
  return dir;
}

function buildWithCmake(name: Dependency, lib: string, ownFlags: string[], subdir = "."): void {
  const flags = [...CMAKE_COMMON, ...ownFlags];
  step(name, installed(lib), flags, () => build(["cmake", "--install", cmake(join(fetchSource(name), subdir), name, flags)]));
}

function buildEnet(): void {
  const output = installed(libName("enet"));
  step("enet", output, ENET_FLAGS, () => {
    const src = fetchSource("enet");
    const dir = join(BUILD, "enet");
    mkdirSync(dir, { recursive: true });
    const objects: string[] = [];
    for (const file of readdirSync(src).filter((f) => f.endsWith(".c")).sort()) {
      if (WINDOWS && file === "unix.c") continue; // POSIX only; win32.c takes its place
      const object = join(dir, `${parse(file).name}.o`);
      build([CC, "-c", ...ENET_FLAGS, `-I${join(src, "include")}`, join(src, file), "-o", object]);
      objects.push(object);
    }
    mkdirSync(dirname(output), { recursive: true });
    rmSync(output, { force: true });
    build([AR, "rcs", output, ...objects]);
    copyTree(join(src, "include/enet"), join(INSTALL, "include/enet"));
  });
}

/** One file, which packages/audio compiles. */
function fetchStb(): void {
  const output = join(INSTALL, "include/stb_vorbis.c");
  step("stb", output, [], () => {
    const source = join(fetchSource("stb"), "stb_vorbis.c");
    mkdirSync(dirname(output), { recursive: true });
    copyFile(source, output);
  });
}

/** Through CMake, so the shim gets the exact ABI defines Jolt was built with. Ninja skips it when unchanged. */
function buildJoltShim(): void {
  if (!existsSync(installed(libName("Jolt")))) fail("JoltPhysics is not built yet: run tools/build_deps.ts without --shim-only first");
  const dir = cmake(join(PACKAGES, "jolt/csrc"), "jolt_shim", [...CMAKE_COMMON, ...STL_FLAGS]);
  copyFile(join(dir, libName("jolt_shim")), installed(libName("jolt_shim")));
}

/** Into the package's own vendor/: Blood refuses a Link path that leaves the package. */
function stage(name: string, libs: string[], headers?: string): void {
  const vendor = join(PACKAGES, name, "vendor");
  mkdirSync(join(vendor, "lib"), { recursive: true });
  // SDL's static library has another name on Windows; the manifests say SDL3 everywhere.
  for (const lib of libs) copyFile(lib, join(vendor, "lib", basename(lib).replace("SDL3-static", "SDL3")));
  if (headers) copyTree(join(INSTALL, "include", headers), join(vendor, "include", headers));
}

function gccArchive(name: string): string {
  const path = capture(["g++", `-print-file-name=${name}`]);
  if (!path || !isAbsolute(path)) fail(`g++ has no ${name}; install the static C++ runtime (libstdc++-dev)`);
  return path;
}

function stageJolt(): void {
  const libs = [installed(libName("Jolt")), installed(libName("jolt_shim"))];
  // Archives, so a shipped game does not need the player's libstdc++.
  if (process.platform === "linux") libs.push(gccArchive("libstdc++.a"), gccArchive("libgcc_eh.a"));
  stage("jolt", libs);
}

function stageAudio(): void {
  stage("audio", [installed(SDL_LIB)], "SDL3");
  copyFile(join(INSTALL, "include/stb_vorbis.c"), join(PACKAGES, "audio/vendor/include/stb_vorbis.c"));
}

startFromMainCheckout();
const { values } = parseArgs({ options: { "shim-only": { type: "boolean" } } });
if (values["shim-only"]) {
  buildJoltShim();
  stageJolt();
} else {
  buildWithCmake("SDL", SDL_LIB, SDL_FLAGS);
  buildEnet();
  fetchStb();
  buildWithCmake("JoltPhysics", libName("Jolt"), JOLT_FLAGS, "Build");
  buildJoltShim();
  stage("net", [installed(libName("enet"))], "enet");
  stage("sdl3", [installed(SDL_LIB)], "SDL3");
  stageAudio();
  stageJolt();
  console.log("\nNative dependencies are built and staged.");
}
