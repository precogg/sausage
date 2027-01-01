#!/usr/bin/env bun
/**
 * Fetch and build the pinned static C/C++ dependencies, then stage them where the Ring 2 packages link them.
 *
 *     bun tools/build_deps.ts                 SDL3, JoltPhysics, ENet, libsodium, stb_vorbis and the Jolt shim
 *     bun tools/build_deps.ts --with voice    those, and libopus for packages/voice_native; --all is with every such library
 *     bun tools/build_deps.ts --with xr       those, and the loader of OpenXR for packages/openxr
 *     bun tools/build_deps.ts --shim-only     only the Jolt shim, after editing packages/jolt/csrc
 *     bun tools/build_deps.ts --shim-asan     only a second Jolt shim, with the address sanitizer, for packages/jolt/tests/asan.ts.
 *                                             It stays in vendor/build/jolt_shim_asan, where nothing else looks for it. On Linux
 *
 * What only some games need is optional (ADR 0074, Rule B): it is in OPTIONAL below, and nothing of it is fetched, built or
 * staged unless somebody asks for it by name.
 *
 * Sources, builds and installs live in vendor/. Every step is skipped while its pin and flags are unchanged. A new git
 * worktree starts from a copy of what the main checkout has built, and our images from what SAUSAGE_VENDOR_SEED names.
 */
import { createHash } from "node:crypto";
import { constants, copyFileSync, cpSync, existsSync, mkdirSync, readFileSync, readdirSync, renameSync, rmSync, statSync, utimesSync, writeFileSync } from "node:fs";
import { basename, dirname, isAbsolute, join, parse } from "node:path";
import { parseArgs } from "node:util";
import { ROOT, WINDOWS, capture, fail, run } from "./lib/run";
import { computeDepStamp, computeEnvironmentHash, computeJoltShimStamp } from "./lib/dep_stamps";
import { GCC_LICENSE, LICENSES } from "./lib/licenses";
import { type Dependency, PINS, fetchSource, verifiedSource } from "./lib/sources";

const PACKAGES = join(ROOT, "packages");
const VENDOR = join(ROOT, "vendor");
const BUILD = join(VENDOR, "build");
const INSTALL = join(VENDOR, "install");

// Blood links against the MSVC ABI on Windows, so MinGW's gcc cannot build these there. Elsewhere CC and CXX choose, as the
// container for releases does: the g++ of Debian 11 is too old for Jolt.
const [CC, CXX, AR] = WINDOWS ? ["clang-cl", "clang-cl", "llvm-ar"] : [process.env.CC || "gcc", process.env.CXX || "g++", "ar"];

// What Blood links for. Without it, a library is built for the macOS of the machine, and an older one does not take it.
if (process.platform === "darwin") process.env.MACOSX_DEPLOYMENT_TARGET ??= "15.0";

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
  ...(process.platform === "darwin" ? [] : [`-DCMAKE_PROJECT_SDL3_INCLUDE=${join(ROOT, "tools/lib/vulkan_clock.cmake").replaceAll("\\", "/")}`]),
  "-DSDL_SHARED=OFF",
  "-DSDL_STATIC=ON",
  "-DSDL_TESTS=OFF",
  "-DSDL_EXAMPLES=OFF",
  "-DSDL_INSTALL_TESTS=OFF",
  "-DSDL_X11_XSCRNSAVER=OFF",
  // No game asks for a webcam, and on a Mac it would link AVFoundation and CoreMedia into each of them.
  ...(process.platform === "darwin" ? ["-DSDL_CAMERA=OFF"] : []),
];
// OPUS_DRED and OPUS_OSCE are neural networks of several megabytes. Off is what they are by default, as the float API and
// hardening are on; all four are written out so that a new pin cannot change them unseen.
const OPUS_FLAGS = [
  "-DOPUS_BUILD_SHARED_LIBRARY=OFF",
  "-DOPUS_BUILD_TESTING=OFF",
  "-DOPUS_BUILD_PROGRAMS=OFF",
  "-DOPUS_DRED=OFF",
  "-DOPUS_OSCE=OFF",
  "-DOPUS_ENABLE_FLOAT_API=ON",
  "-DOPUS_HARDENING=ON",
];
const OPENXR_FLAGS = [
  "-DDYNAMIC_LOADER=OFF",
  "-DBUILD_LOADER=ON",
  "-DBUILD_TESTS=OFF",
  "-DBUILD_SDK_TESTS=OFF",
  "-DBUILD_API_LAYERS=OFF",
  "-DBUILD_CONFORMANCE_TESTS=OFF",
  // The one in its source: what a machine has installed would make another library of it.
  "-DBUILD_WITH_SYSTEM_JSONCPP=OFF",
  "-DCMAKE_INSTALL_LIBDIR=lib",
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

// What libsodium's own builds that have no `configure` say: its build.zig, and on Windows its project for Visual Studio, where
// its headers find the rest by themselves. HAVE_CET_H is left out, as not every compiler has that header.
const SODIUM_VECTORS = ["MMINTRIN", "EMMINTRIN", "PMMINTRIN", "TMMINTRIN", "SMMINTRIN", "AVXINTRIN", "AVX2INTRIN", "AVX512FINTRIN", "WMMINTRIN", "SHAINTRIN"];
const SODIUM_HAS = [
  "ATOMIC_OPS", "C11_MEMORY_FENCES", "GCC_MEMORY_FENCES", "INLINE_ASM", "INTTYPES_H", "STDINT_H", "TI_MODE", "WEAK_SYMBOLS",
  "CATCHABLE_ABRT", "CATCHABLE_SEGV", "CLOCK_GETTIME", "GETPID", "MADVISE", "MLOCK", "MMAP", "MPROTECT", "NANOSLEEP",
  "POSIX_MEMALIGN", "PTHREAD", "PTHREAD_PRIO_INHERIT", "RAISE", "SYSCONF", "SYS_MMAN_H", "SYS_PARAM_H", "SYS_RANDOM_H",
  ...(process.platform === "darwin" ? ["ARC4RANDOM", "ARC4RANDOM_BUF", "GETENTROPY", "MEMSET_S"] : ["GETAUXVAL", "SYS_AUXV_H"]),
  ...(process.arch === "x64" ? ["AMD64_ASM", "AVX_ASM", "CPUID", "XGETBV_ASM", "RDRAND", ...SODIUM_VECTORS.map((v) => `${v}_H`)] : ["ARMCRYPTO"]),
];
const SODIUM_FLAGS = WINDOWS
  ? ["/O2", "/MD", "/DNDEBUG", "/DSODIUM_STATIC", "/DNATIVE_LITTLE_ENDIAN", "/D_CRT_SECURE_NO_WARNINGS", "/clang:-fno-strict-aliasing", "/clang:-fwrapv"]
  : [
      "-O2", "-fPIC", "-fvisibility=hidden", "-fno-strict-aliasing", "-fno-strict-overflow", "-fwrapv", "-flax-vector-conversions", "-Werror=vla",
      "-D_GNU_SOURCE=1", "-DCONFIGURED=1", "-DDEV_MODE=1", "-DNATIVE_LITTLE_ENDIAN=1", "-DSODIUM_STATIC=1", "-DTLS=_Thread_local",
      `-DASM_HIDE_SYMBOL=${process.platform === "darwin" ? ".private_extern" : ".hidden"}`,
      ...SODIUM_HAS.map((name) => `-DHAVE_${name}=1`),
    ];
/**
 * What one file needs besides. Its vector code names the processor's features in a pragma, and that is enough but for clang on
 * Windows: there its headers have no AVX types unless the command line asks for them. `configure` gives such files flags too.
 */
const SODIUM_FEATURES = ["sse2", "ssse3", "sse4.1", "avx", "avx2", "avx512f", "aes", "pclmul", "sha", "rdrnd"];
function sodiumFileFlags(text: string): string[] {
  if (!WINDOWS || process.arch !== "x64") return [];
  const asked = [...text.matchAll(/pragma clang attribute push\(__attribute__\(\(target\("([^"]+)"/g)].flatMap((m) => m[1].split(","));
  return SODIUM_FEATURES.filter((feature) => asked.includes(feature)).map((feature) => `/clang:-m${feature}`);
}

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

/** What is installed under `install`, by the stamps of its builds. */
function stampsOf(install: string): string {
  const dir = join(install, "stamps");
  if (!existsSync(dir)) return "";
  return readdirSync(dir).sort().map((name) => `${name} ${readFileSync(join(dir, name), "utf8")}`).join("\n");
}

/**
 * Where nothing is built yet, copies what is: the install that SAUSAGE_VENDOR_SEED names, as in our images (ADR 0111), or in a
 * worktree that of the main checkout. It is only a start: each step still compares its stamp, and builds what has another pin or
 * other flags here.
 */
function startFromElsewhere(): void {
  if (existsSync(INSTALL)) return;
  const seed = process.env.SAUSAGE_VENDOR_SEED;
  if (seed) {
    if (!stampsOf(seed)) fail(`SAUSAGE_VENDOR_SEED is ${seed}, which has no libraries of build_deps.ts; unset it to build them here`);
    return startFrom(seed);
  }
  const git = capture(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], ROOT);
  if (git && basename(git) === ".git") startFrom(join(dirname(git), "vendor/install"));
}

function startFrom(theirs: string): void {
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

/** The licence of a dependency, from its pinned source. It has a stamp of its own, as an install from before had none. */
function license(name: Dependency): string {
  const text = join(INSTALL, "share/licenses", `${name}.txt`);
  const recipe = readFileSync(join(ROOT, "tools/lib/licenses.ts"), "utf8");
  const key = createHash("sha256").update(`${PINS[name][1]}\n${recipe}`).digest("hex");
  const stamp = join(INSTALL, "stamps", `${name}.license`);
  if (!existsSync(text) || !existsSync(stamp) || readFileSync(stamp, "utf8") !== key) {
    mkdirSync(dirname(text), { recursive: true });
    mkdirSync(dirname(stamp), { recursive: true });
    writeFileSync(text, LICENSES[name](verifiedSource(name)));
    writeFileSync(stamp, key);
  }
  return text;
}

let cachedEnvHash: string | undefined;
function envHash(): string {
  if (!cachedEnvHash) {
    cachedEnvHash = computeEnvironmentHash(ROOT, {
      platform: process.platform,
      arch: process.arch,
      deploymentTarget: process.platform === "darwin" ? (process.env.MACOSX_DEPLOYMENT_TARGET ?? "") : "",
      cc: CC,
      ccVersion: capture([CC, "--version"])?.split("\n")[0] ?? "",
      cxx: CXX,
      cxxVersion: capture([CXX, "--version"])?.split("\n")[0] ?? "",
      ar: AR,
    });
  }
  return cachedEnvHash;
}

/** Runs one dependency's build, unless `output` exists and was built from the same pin, flags, toolchain, and recipe. */
function step(name: Dependency, output: string, flags: string[], make: () => void): void {
  const key = computeDepStamp(PINS[name][1], flags, envHash());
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

/** The full library, for packages/net (ADR 0095): the minimal one has no Ristretto group. */
function buildSodium(): void {
  const output = installed(libName("sodium"));
  step("sodium", output, SODIUM_FLAGS, () => {
    const src = verifiedSource("sodium");
    const code = join(src, "src/libsodium");
    const dir = join(BUILD, "sodium");
    rmSync(dir, { recursive: true, force: true });
    mkdirSync(dir, { recursive: true });
    // `configure` would make this header, for all systems the same.
    copyFile(join(src, "builds/msvc/version.h"), join(dir, "version.h"));
    const sources = readdirSync(code, { recursive: true, encoding: "utf8" }).filter((f) => f.endsWith(".c") || (!WINDOWS && f.endsWith(".S"))).sort();
    console.log(`+ ${CC} -c ${SODIUM_FLAGS.join(" ")} (libsodium's ${sources.length} files)`);
    const objects = sources.map((file, i) => {
      const object = `${i}_${parse(file).name}.o`; // two files in different folders may have one name
      run([CC, "-c", ...SODIUM_FLAGS, ...sodiumFileFlags(readFileSync(join(code, file), "utf8")), `-I${join(code, "include/sodium")}`, `-I${dir}`, join(code, file), "-o", object], { cwd: dir });
      return object;
    });
    mkdirSync(dirname(output), { recursive: true });
    rmSync(output, { force: true });
    build([AR, "rcs", output, ...objects], dir);
    const include = join(INSTALL, "include");
    copyTree(join(code, "include/sodium"), join(include, "sodium"));
    rmSync(join(include, "sodium/private"), { recursive: true });
    copyFile(join(dir, "version.h"), join(include, "sodium/version.h"));
    copyFile(join(code, "include/sodium.h"), join(include, "sodium.h"));
  });
}

function stageNet(): void {
  stage("net", [installed(libName("enet")), installed(libName("sodium"))], { enet: license("enet"), sodium: license("sodium") }, "enet");
  const include = join(PACKAGES, "net/vendor/include");
  copyTree(join(INSTALL, "include/sodium"), join(include, "sodium"));
  copyFile(join(INSTALL, "include/sodium.h"), join(include, "sodium.h"));
}

/** One file, which packages/audio compiles. */
function fetchStb(): void {
  const output = join(INSTALL, "include/stb_vorbis.c");
  // Its assertions name their file, with the whole path of the game that is built, and that would ship in every game.
  const name = '#line 1 "stb_vorbis.c"\n';
  step("stb", output, [name], () => {
    const source = join(fetchSource("stb"), "stb_vorbis.c");
    mkdirSync(dirname(output), { recursive: true });
    writeFileSync(output, name + readFileSync(source, "utf8"));
  });
}

/** Through CMake, so the shim gets the exact ABI defines Jolt was built with. Ninja skips it when unchanged. */
function cmakeJoltShim(name: string, flags: string[] = []): string {
  if (!existsSync(installed(libName("Jolt")))) fail("JoltPhysics is not built yet: run tools/build_deps.ts without other options first");
  return join(cmake(join(PACKAGES, "jolt/csrc"), name, [...CMAKE_COMMON, ...STL_FLAGS, ...flags]), libName("jolt_shim"));
}

function buildJoltShim(): void {
  const output = installed(libName("jolt_shim"));
  const stamp = join(INSTALL, "stamps", "jolt_shim");
  const joltStampPath = join(INSTALL, "stamps", "JoltPhysics");
  const joltStamp = existsSync(joltStampPath) ? readFileSync(joltStampPath, "utf8") : "";
  const key = computeJoltShimStamp({
    envHash: envHash(),
    flags: [...CMAKE_COMMON, ...STL_FLAGS],
    joltStamp,
    joltCmakeDir: join(INSTALL, "lib/cmake/Jolt"),
    csrcDir: join(PACKAGES, "jolt/csrc"),
  });
  if (existsSync(output) && existsSync(stamp) && readFileSync(stamp, "utf8") === key) {
    console.log("[ok] jolt_shim is up to date");
    return;
  }
  rmSync(stamp, { force: true });
  copyFile(cmakeJoltShim("jolt_shim"), output);
  mkdirSync(dirname(stamp), { recursive: true });
  writeFileSync(stamp, key);
}

/**
 * Neither installed nor staged: no other test and no game may link it. What g++ puts in calls the runtime of clang, which Blood
 * links. With the macro, a step past the end of a std::vector counts also where the vector has room left.
 */
function buildSanitizedJoltShim(): void {
  cmakeJoltShim("jolt_shim_asan", ["-DCMAKE_CXX_FLAGS=-fsanitize=address -fno-omit-frame-pointer -g -D_GLIBCXX_SANITIZE_VECTOR=1"]);
}

/**
 * Into the package's own vendor/: Blood refuses a Link path that leaves the package. `licenses` has the text for each archive,
 * and for each file of C in include/, by its name: `sausage build` puts them beside a game that has the package, and refuses
 * to build one where an archive has none.
 */
function stage(name: string, libs: string[], licenses: Record<string, string>, headers?: string): void {
  const vendor = join(PACKAGES, name, "vendor");
  mkdirSync(join(vendor, "lib"), { recursive: true });
  // SDL's static library has another name on Windows; the manifests say SDL3 everywhere.
  for (const lib of libs) copyFile(lib, join(vendor, "lib", basename(lib).replace("SDL3-static", "SDL3")));
  if (headers) copyTree(join(INSTALL, "include", headers), join(vendor, "include", headers));
  rmSync(join(vendor, "licenses"), { recursive: true, force: true });
  mkdirSync(join(vendor, "licenses"));
  for (const [library, text] of Object.entries(licenses)) copyFile(text, join(vendor, "licenses", `${library}.txt`));
}

function gccArchive(name: string): string {
  const path = capture(["g++", `-print-file-name=${name}`]);
  if (!path || !isAbsolute(path)) fail(`g++ has no ${name}; install the static C++ runtime (libstdc++-dev)`);
  return path;
}

function stageJolt(): void {
  const libs = [installed(libName("Jolt")), installed(libName("jolt_shim"))];
  const licenses: Record<string, string> = { Jolt: license("JoltPhysics") };
  // Archives, so a shipped game does not need the player's libstdc++.
  if (process.platform === "linux") {
    libs.push(gccArchive("libstdc++.a"), gccArchive("libgcc_eh.a"));
    licenses["stdc++"] = licenses.gcc_eh = GCC_LICENSE;
  }
  stage("jolt", libs, licenses);
}

function stageAudio(): void {
  stage("audio", [installed(SDL_LIB)], { SDL3: license("SDL"), stb_vorbis: license("stb") }, "SDL3");
  copyFile(join(INSTALL, "include/stb_vorbis.c"), join(PACKAGES, "audio/vendor/include/stb_vorbis.c"));
}

/** libopus, for packages/voice_native (ADR 0075). */
function voice(): void {
  const flags = [...CMAKE_COMMON, ...OPUS_FLAGS];
  // Its hardening names the file of each assertion, with the whole path, and that would ship in every game. The path is not among
  // the flags of the stamp, so that a library that was built in another checkout still counts.
  step("opus", installed(libName("opus")), [...flags, "names of files without the path"], () => {
    const source = verifiedSource("opus");
    const map = `-fmacro-prefix-map=${source}=opus`;
    build(["cmake", "--install", cmake(source, "opus", [...flags, `-DCMAKE_C_FLAGS=${WINDOWS ? `/DWIN32 /D_WINDOWS "/clang:${map}"` : `"${map}"`}`])]);
  });
  stage("voice_native", [installed(libName("opus")), installed(SDL_LIB)], { opus: license("opus"), SDL3: license("SDL") }, "SDL3");
  copyTree(join(INSTALL, "include/opus"), join(PACKAGES, "voice_native/vendor/include/opus"));
}

/** The loader of OpenXR, for packages/openxr (ADR 0121). It finds the runtime of the player's headset and has none itself. */
function xr(): void {
  const flags = [...CMAKE_COMMON, ...OPENXR_FLAGS];
  step("openxr", installed(libName("openxr_loader")), [...flags, "names of files without the path"], () => {
    const source = verifiedSource("openxr");
    const map = `-fmacro-prefix-map=${source}=openxr`;
    const cxx = WINDOWS ? `/DWIN32 /D_WINDOWS /EHsc /D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH "/clang:${map}"` : `"${map}"`;
    build(["cmake", "--install", cmake(source, "openxr", [...flags, `-DCMAKE_CXX_FLAGS=${cxx}`])]);
  });
  const libs = [installed(libName("openxr_loader"))];
  const licenses: Record<string, string> = { openxr_loader: license("openxr") };
  if (process.platform === "linux") {
    libs.push(gccArchive("libstdc++.a"), gccArchive("libgcc_eh.a"));
    licenses["stdc++"] = licenses.gcc_eh = GCC_LICENSE;
  }
  stage("openxr", libs, licenses, "openxr");
}

/** What `--with` can name, and what builds and stages it. Another optional library is another line here. */
const OPTIONAL: Record<string, () => void> = { voice, xr };

const NAMES = Object.keys(OPTIONAL);
const { values } = (() => {
  try {
    return parseArgs({ options: { "shim-only": { type: "boolean" }, "shim-asan": { type: "boolean" }, with: { type: "string", multiple: true }, all: { type: "boolean" } } });
  } catch (e) {
    return fail(`${(e as Error).message}; --with takes ${NAMES.join(", ")}`, 2);
  }
})();
// `--with a --with b` and `--with a,b` are the same.
const wanted = values.all ? NAMES : [...new Set((values.with ?? []).flatMap((w) => w.split(",")).map((w) => w.trim()).filter(Boolean))];
const unknown = wanted.filter((w) => !NAMES.includes(w));
if (unknown.length) fail(`there is no optional library ${unknown.join(", ")}; --with takes ${NAMES.join(", ")}, and --all takes them all`, 2);
if (values.with && !wanted.length) fail(`--with takes ${NAMES.join(", ")}`, 2);
if (values["shim-only"] && wanted.length) fail("--shim-only builds nothing but the Jolt shim: leave out --with and --all", 2);
if (values["shim-asan"] && (values["shim-only"] || wanted.length)) fail("--shim-asan builds nothing but the sanitized Jolt shim: leave out the other options", 2);
if (values["shim-asan"] && process.platform !== "linux") fail("--shim-asan is for Linux only", 2);

startFromElsewhere();
if (values["shim-asan"]) {
  buildSanitizedJoltShim();
} else if (values["shim-only"]) {
  buildJoltShim();
  stageJolt();
} else {
  buildWithCmake("SDL", SDL_LIB, SDL_FLAGS);
  buildEnet();
  buildSodium();
  fetchStb();
  buildWithCmake("JoltPhysics", libName("Jolt"), JOLT_FLAGS, "Build");
  buildJoltShim();
  stageNet();
  stage("sdl3", [installed(SDL_LIB)], { SDL3: license("SDL") }, "SDL3");
  stageAudio();
  stageJolt();
  for (const name of wanted) OPTIONAL[name]();
  console.log("\nNative dependencies are built and staged.");
}
