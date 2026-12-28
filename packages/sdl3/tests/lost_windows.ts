#!/usr/bin/env bun
/**
 * What becomes of a window when its driver fails: a lost device or surface, a swapchain that cannot be made anew, a
 * minimised window. No program may crash or hang of it; a frame fails, with a reason. On Linux, after tools/build_deps.ts:
 *
 *     bun packages/sdl3/tests/lost_windows.ts
 *
 * It needs clang and Mesa's software Vulkan driver, and opens no window on the screen.
 */
import { existsSync, mkdtempSync, readdirSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { fail, run } from "../../../tools/lib/run";

if (process.platform !== "linux") fail("this runs on Linux only: elsewhere SDL has no window for it that nobody sees", 2);
const PACKAGE = resolve(import.meta.dir, "..");
const CC = process.env.CC ?? "clang";

const software = ["/usr/share/vulkan/icd.d", "/usr/local/share/vulkan/icd.d", "/etc/vulkan/icd.d"]
  .filter((dir) => existsSync(dir))
  .flatMap((dir) => readdirSync(dir).filter((name) => /^lvp_icd.*\.json$/.test(name) && !/i[36]86/.test(name)).map((name) => join(dir, name)))[0];
if (!software) fail("Mesa's software Vulkan driver is not here: install mesa-vulkan-drivers", 2);

const tmp = mkdtempSync(join(tmpdir(), "lost-windows-"));
process.on("exit", () => rmSync(tmp, { recursive: true, force: true }));
const [exe, faults] = [join(tmp, "lost_windows"), join(tmp, "faults.so")];
const flags = [CC, "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror"];
run([...flags, "-shared", "-fPIC", "tests/vulkan_faults.c", "-ldl", "-o", faults], { cwd: PACKAGE });
const shim = ["sdl3_shim", "window", "pads", "haptics", "storage", "patty", "loader", "gpu"].map((name) => `csrc/${name}.c`);
const observe = ["GetWindowSizeInPixels", "BlitGPUTexture", "BeginGPURenderPass", "WaitAndAcquireGPUSwapchainTexture", "CopyGPUTextureToTexture"].map((name) => "-Wl,--wrap=SDL_" + name);
run([...flags, ...observe, "-Wno-unused-parameter", "-Ivendor/include", "-Icsrc", "tests/lost_windows.c", ...shim, "-Lvendor/lib", "-lSDL3", "-lm", "-ldl", "-lpthread", "-o", exe], { cwd: PACKAGE });

/** The line it prints, or how it died. */
function told(args: string[], env: Record<string, string>): string {
  const done = Bun.spawnSync([exe, ...args], {
    env: { ...process.env, SDL_VIDEO_DRIVER: "offscreen", SDL_AUDIO_DRIVER: "dummy", ...env }, stdin: "ignore", stdout: "pipe", stderr: "pipe", timeout: 60_000, killSignal: "SIGKILL",
  });
  if (done.exitCode === 0) return done.stdout.toString().trim();
  return done.signalCode === "SIGKILL" ? "it hangs" : `it dies: ${done.signalCode ?? `exit code ${done.exitCode}`}`;
}

// What is not told of `after` does not matter: whether the driver comes back is up to it.
const ALL_WELL = "before 5 0 0 during";
const EXPECTED: [fault: string, about: string, line: RegExp][] = [
  ["none", "nothing fails", new RegExp(`^${ALL_WELL} 10 0 0 after 10 0 0 -$`)],
  ["resize", "a size change before acquisition blits the whole frame and then resumes copying", new RegExp(`^${ALL_WELL} 10 0 0 after 10 0 0 -$`)],
  ["minimised", "a window without a size is empty, and is drawn to again when it has one", new RegExp(`^${ALL_WELL} 0 10 0 after 10 0 0 -$`)],
  ["no_rebuild", "a swapchain that cannot be made anew fails the frames until it can", new RegExp(`^${ALL_WELL} 0 0 10 after 10 0 0 gpu.frame_failed$`)],
  ["surface", "a surface that is lost is made anew", new RegExp(`^${ALL_WELL} 0 10 0 after 10 0 0 -$`)],
  ["no_surface", "one that cannot be made anew fails the frames", new RegExp(`^${ALL_WELL} 0 1 9 after .* gpu.frame_failed$`)],
  ["submit", "so does a frame the device does not take, and its image is not waited for", new RegExp(`^${ALL_WELL} 0 0 10 after 10 0 0 gpu.device_lost$`)],
  ["present", "so does a frame that cannot be shown", new RegExp(`^${ALL_WELL} 0 0 10 after 10 0 0 gpu.device_lost$`)],
  ["device", "so does a device that is lost for good", new RegExp(`^${ALL_WELL} 0 0 10 after .* gpu.device_lost$`)],
];
let bad = 0;
const check = (name: string, about: string, line: string, right: RegExp) => {
  const ok = right.test(line);
  if (!ok) bad++;
  console.log(`${ok ? "ok  " : "FAIL"} ${name}: ${about}${ok ? "" : `\n       ${line}`}`);
};
for (const [fault, about, right] of EXPECTED) check(fault, about, told([faults, fault], { VK_DRIVER_FILES: software, VK_ICD_FILENAMES: software, SDL_VULKAN_LIBRARY: faults }), right);
// The drivers as they are here, of which some may have no such window.
check("this machine", "a window that nobody sees is drawn to or refused", told([], {}), new RegExp(`^(${ALL_WELL} 10 0 0 after 10 0 0 -|refused gpu\\.(unseen_window|no_device))$`));
if (bad) fail(`${bad} of ${EXPECTED.length + 1} are not as they should be`);
