/** How the C tests of this package are compiled: with its two shims, and what they need of the system. */
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, parse, resolve } from "node:path";
import { WINDOWS, run } from "../../../tools/lib/run";

export const PACKAGE = resolve(import.meta.dir, "..");
export const CC = process.env.CC ?? "clang";
const WARN = ["-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-fno-omit-frame-pointer"];
const INCLUDE = ["-Ivendor/include", "-Icsrc"];
// As in ../package.blood.
const WINDOWS_LIBS = ["SDL3", "user32", "gdi32", "winmm", "imm32", "ole32", "oleaut32", "version", "uuid", "advapi32", "setupapi", "shell32"];
const MAC_FRAMEWORKS = ["Cocoa", "IOKit", "CoreVideo", "CoreAudio", "AudioToolbox", "Metal", "QuartzCore", "GameController", "CoreHaptics", "ForceFeedback", "UniformTypeIdentifiers", "Carbon"];

/** A folder that goes when the script ends. */
export function scratch(name: string): string {
  const dir = mkdtempSync(join(tmpdir(), `${name}-`));
  process.on("exit", () => rmSync(dir, { recursive: true, force: true, maxRetries: 5 }));
  return dir;
}

/** `opus` is the library to link, the one that ships unless another is given. */
export function compile(exe: string, sources: string[], flags: string[], opus?: string): void {
  if (WINDOWS) {
    // Linked as clang-cl does, for the C runtime of SDL3.lib.
    const objects = sources.map((source) => join(parse(exe).dir, `${parse(source).name}.obj`));
    sources.forEach((source, i) => run([CC, ...WARN, ...flags, ...INCLUDE, "-fms-runtime-lib=dll", "-D_CRT_SECURE_NO_WARNINGS", "-c", source, "-o", objects[i]], { cwd: PACKAGE }));
    run([CC, "--driver-mode=cl", "/nologo", "/MD", ...flags, ...objects, `/Fe${exe}`, "/link", "/libpath:vendor/lib", opus ?? "opus.lib", ...WINDOWS_LIBS.map((lib) => `${lib}.lib`)], { cwd: PACKAGE });
    return;
  }
  const system = process.platform === "darwin" ? MAC_FRAMEWORKS.flatMap((f) => ["-framework", f]) : ["-lm", "-ldl", "-lpthread"];
  run([CC, ...WARN, ...flags, ...INCLUDE, ...sources, "-Lvendor/lib", opus ?? "-lopus", "-lSDL3", ...system, "-o", exe], { cwd: PACKAGE });
}
