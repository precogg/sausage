/**
 * Builds a C test beside this, which has the files of csrc in it that it is about, with SDL, and runs it. For loader.ts and uploads.ts.
 */
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { delimiter, join, resolve } from "node:path";
import { parseArgs } from "node:util";
import { WINDOWS, capture, fail, program, run } from "../../../tools/lib/run";

const PACKAGE = resolve(import.meta.dir, "..");
const CC = process.env.CC ?? "clang";
// As in ../package.blood.
const WINDOWS_LIBS = ["SDL3", "user32", "gdi32", "winmm", "imm32", "ole32", "oleaut32", "version", "uuid", "advapi32", "setupapi", "shell32"];
const FRAMEWORKS = ["Cocoa", "IOKit", "CoreVideo", "CoreAudio", "AudioToolbox", "Metal", "QuartzCore", "GameController", "CoreHaptics", "ForceFeedback", "UniformTypeIdentifiers", "Carbon"];

/** `sanitizers`: what `--sanitize` takes. The program gets a folder of its own to write to. `env` is added to this process's own. */
export function runWithSdl(name: string, defines: string[], sanitizers: string[], env: Record<string, string> = {}): void {
  const { sanitize } = parseArgs({ options: { sanitize: { type: "string" } } }).values;
  if (sanitize && !sanitizers.includes(sanitize)) fail(`--sanitize takes ${sanitizers.join(" or ")}`, 2);
  if (WINDOWS && sanitize && sanitize !== "address") fail(`--sanitize ${sanitize} is for Linux and macOS`, 2);

  const tmp = mkdtempSync(join(tmpdir(), `${name}-`));
  process.on("exit", () => rmSync(tmp, { recursive: true, force: true, maxRetries: 5 }));
  const exe = join(tmp, program(name));
  const sanitizer = sanitize ? [`-fsanitize=${sanitize}`, "-fno-omit-frame-pointer", ...(sanitize === "undefined" ? ["-fno-sanitize-recover=all"] : [])] : [];
  const compile = [CC, "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", ...defines.map((d) => `-D${d}`), ...sanitizer, "-Ivendor/include", "-Icsrc"];
  const source = `tests/${name}.c`;

  if (WINDOWS) {
    // Linked as clang-cl does: only that way does ASan go with the C runtime of SDL3.lib, which is /MD.
    const object = join(tmp, `${name}.obj`);
    run([...compile, "-fms-runtime-lib=dll", "-D_CRT_SECURE_NO_WARNINGS", "-c", source, "-o", object], { cwd: PACKAGE });
    run([CC, "--driver-mode=cl", "/nologo", "/MD", ...sanitizer.slice(0, 1), object, `/Fe${exe}`,
      "/link", "/libpath:vendor/lib", ...WINDOWS_LIBS.map((lib) => `${lib}.lib`)], { cwd: PACKAGE });
    // ASan's runtime is a DLL next to clang's own libraries.
    if (sanitize) env = { ...env, PATH: join(capture([CC, "-print-resource-dir"])!, "lib/windows") + delimiter + process.env.PATH };
  } else {
    const libs = process.platform === "darwin" ? FRAMEWORKS.flatMap((f) => ["-framework", f]) : ["-lm", "-ldl", "-lpthread"];
    run([...compile, source, "-Lvendor/lib", "-lSDL3", ...libs, "-o", exe], { cwd: PACKAGE });
  }
  run([exe, tmp], { env });
}
