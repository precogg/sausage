// ADR 0121, slice 4. Run with bun test ./tools/openxr.test.ts, after `bun tools/build_deps.ts --with xr` and `bun tools/monado.ts`.
// packages/openxr plays examples/openxr_proof with Monado and its simulated devices. Both draw on lavapipe alone, never on the GPU of this
// machine, as views lost the device on NVIDIA's driver. Needs clang and the Vulkan headers.
// With OPENXR_ASAN=1 the program has the address sanitizer.
//
// Two layers are between the two. The one of tools/fixtures/openxr_calls.c writes each call down, and plays what Monado's devices never do; the
// one of tools/fixtures/vulkan_passes.c counts images and views. Vulkan's and OpenXR's own validation look at every call.
import { afterAll, beforeAll, expect, test as always } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { MONADO, monadoIsBuilt } from "./monado";

const ROOT = join(import.meta.dir, "..");
const LAVAPIPE = process.env.LAVAPIPE_ICD ?? ["/usr/share/vulkan/icd.d/lvp_icd.json", "/usr/share/vulkan/icd.d/lvp_icd.x86_64.json"].find(existsSync);
/// Without them all tests are left out, but for who asks for them, as compat/checks.toml does.
const HERE = process.env.SAUSAGE_TEST_OPENXR === "1" || (monadoIsBuilt() && existsSync(join(ROOT, "packages/openxr/vendor/lib")));
const test = always.skipIf(!HERE);
/// With the address sanitizer in the C code of packages/openxr and all else that Blood builds. Leaks are not counted, as drivers and layers keep some.
const ASAN = process.env.OPENXR_ASAN === "1";
let dir = "", program = "", panels = "", service: Bun.Subprocess | undefined, hands: Devices;

const must = (cmd: string[]) => {
  const r = Bun.spawnSync(cmd, { cwd: ROOT, stdout: "pipe", stderr: "pipe" });
  if (r.exitCode !== 0) throw new Error(`${cmd.join(" ")}\n${r.stdout}${r.stderr}`);
};
/// Only lavapipe is there for it, and no screen.
const env = (more: Record<string, string>): Record<string, string> => {
  const { VK_ICD_FILENAMES, VK_ADD_DRIVER_FILES, VK_INSTANCE_LAYERS, DISPLAY, WAYLAND_DISPLAY, ...rest } = process.env as Record<string, string>;
  return { ...rest, VK_DRIVER_FILES: LAVAPIPE!, VK_LOADER_LAYERS_DISABLE: "~implicit~", XDG_RUNTIME_DIR: join(dir, "run"), XDG_CONFIG_HOME: join(dir, "home"), XDG_CACHE_HOME: join(dir, "home"), HOME: join(dir, "home"), ...more };
};

// --- Monado's simulated devices ---

type Hand = { at?: [number, number, number]; active?: boolean; a?: boolean; trigger?: number; stick?: [number, number] };
type Pose = { head?: [number, number, number]; left?: Hand; right?: Hand };
/// What `struct r_remote_data` of Monado's src/xrt/drivers/remote/r_interface.h is in bytes.
function packed(p: Pose): Uint8Array {
  const b = new DataView(new ArrayBuffer(376));
  let at = 0;
  const f = (...all: number[]) => { for (const x of all) { b.setFloat32(at, x, true); at += 4; } };
  const flags = (...all: (boolean | undefined)[]) => { for (const x of all) b.setUint8(at++, x ? 1 : 0); };
  const pose = ([x, y, z]: [number, number, number]) => f(0, 0, 0, 1, x, y, z);
  for (const c of "mndrmt3\0") b.setUint8(at++, c.charCodeAt(0));
  for (let eye = 0; eye < 2; ++eye) { f(0, 0, 0, 0); pose([0, 0, 0]); at += 4; }
  pose(p.head ?? [0, 1.6, 0]);
  at += 4;
  for (const [hand, x] of [[p.left ?? {}, -0.2], [p.right ?? {}, 0.2]] as [Hand, number][]) {
    pose(hand.at ?? [x, 1.3, -0.5]);
    f(0.5, 0, 0, 0, 1, 0); // it moves and turns
    f(0, 0, 0, 0, 0, hand.trigger ?? 0, 0, 0, ...(hand.stick ?? [0, 0]), 0, 0, 0);
    const pulls = (hand.trigger ?? 0) > 0.5;
    flags(false, hand.active ?? true, false, false, hand.a, hand.a, false, false, pulls, pulls, false, false, false);
    at += 3;
  }
  if (at !== 376) throw new Error(`packed ${at} bytes`);
  return new Uint8Array(b.buffer);
}
class Devices {
  constructor(private socket: Bun.Socket) {}
  static async connect(): Promise<Devices> {
    for (let i = 0; ; ++i) {
      try { return new Devices(await Bun.connect({ hostname: "127.0.0.1", port: 4242, socket: { data() {} } })); } catch (e) { if (i === 100) throw e; await Bun.sleep(50); }
    }
  }
  set(p: Pose) { this.socket.write(packed(p)); this.socket.flush(); }
  close() { this.socket.end(); }
}

// --- a run ---

type Line = {
  frame: number; step: string; ticks: number; dt: number; plays: boolean; draws: boolean; opened: boolean; drew: boolean; phase: string; overlay: boolean; suspended: boolean; flags: number; buttons: number;
  head: { x: number; y: number; z: number }; hands: { flags: number; grip: { pos: { x: number; y: number; z: number } }; velocity: { x: number }; trigger: number; stick_x: number; stick_y: number }[];
  recentered: number; pad: { active: number; buttons: number; move_x: number; move_y: number }; eyes: any[]; rig: any; textures: number; said: string;
};
type Call = { call?: string; played?: string; state?: number; recenter?: number; frame: number; result: number; time: number; layers: number; eyes: number[][]; slices: number[]; flags: number; render: number; images: number; views: number; [more: string]: any };
type Run = { code: number; lines: Line[]; pixels: any[]; end: any; calls: Call[]; text: string; vulkan: string[]; openxr: string };
let runs = 0;

/// Plays the program, and lets `at` change the devices as soon as a frame is over. `calls` is what the layers wrote, each with the number of
/// images and views that there were then.
async function play(args: Record<string, number | string>, script = "", at: Record<number, () => void> = {}, more: Record<string, string> = {}, which = program): Promise<Run> {
  const name = join(dir, `run${runs++}`), calls = `${name}.calls`, openxr = `${name}.openxr`;
  hands.set({});
  const p = Bun.spawn([which, ...Object.entries(args).map(([k, v]) => `${k}=${v}`)], {
    cwd: dir, stdout: "pipe", stderr: "pipe",
    env: env({
      XR_RUNTIME_JSON: MONADO.runtime, LD_LIBRARY_PATH: MONADO.libraries,
      VK_LAYER_PATH: `${dir}/vulkan:${MONADO.vulkanLayers}`, VK_INSTANCE_LAYERS: "VK_LAYER_KHRONOS_validation:VK_LAYER_SAUSAGE_passes", VK_LAYER_SETTINGS_PATH: `${dir}/checks`, PASSES_OUT: calls,
      XR_API_LAYER_PATH: `${dir}/openxr`, XR_ENABLE_API_LAYERS: "XR_APILAYER_LUNARG_core_validation:XR_APILAYER_SAUSAGE_calls", CALLS_OUT: calls, CALLS_PLAY: script,
      XR_CORE_VALIDATION_EXPORT_TYPE: "text", XR_CORE_VALIDATION_FILE_NAME: openxr, ...(ASAN ? { ASAN_OPTIONS: "detect_leaks=0" } : {}), ...more,
    }),
  });
  const limit = setTimeout(() => p.kill(9), 45_000);
  const err = new Response(p.stderr).text();
  const r: Run = { code: 0, lines: [], pixels: [], end: undefined, calls: [], text: "", vulkan: [], openxr: "" };
  let rest = "";
  const text = new TextDecoder();
  for await (const piece of p.stdout) {
    const all = (rest + text.decode(piece, { stream: true })).split("\n");
    rest = all.pop()!;
    for (const l of all) {
      if (!l.startsWith("{")) { r.vulkan.push(l); continue; }
      const x = JSON.parse(l);
      if (x.headset) r.end = x; else if (x.middle) r.pixels.push(x); else { r.lines.push(x); if (x.step === "Frame") at[x.frame]?.(); }
    }
  }
  r.code = await p.exited;
  clearTimeout(limit);
  r.text = await err;
  r.openxr = existsSync(openxr) ? readFileSync(openxr, "utf8") : "";
  let [images, views] = [0, 0];
  for (const l of existsSync(calls) ? readFileSync(calls, "utf8").split("\n") : []) {
    if (l.startsWith("{")) r.calls.push({ ...JSON.parse(l), images, views });
    const m = l.match(/^there are (\d+) images (\d+) views$/);
    if (m) [images, views] = [Number(m[1]), Number(m[2])];
  }
  r.calls.push({ call: "over", frame: -1, result: 0, images, views } as Call);
  return r;
}

const frames = (r: Run) => r.lines.filter(l => l.step === "Frame");
const line = (r: Run, frame: number) => frames(r).find(l => l.frame === frame)!;
const named = (r: Run, call: string) => r.calls.filter(c => c.call === call);
const ended = (r: Run, frame: number) => named(r, "xrEndFrame").find(c => c.frame === frame)!;
const near = (a: number, b: number) => expect(Math.abs(a - b)).toBeLessThan(1e-3);
/// What both validations say about a run that went by the rules, what was made and destroyed, and the order of the calls of every frame.
function fine(r: Run, { left = false } = {}) {
  if (r.code !== 0) console.error(r.text.slice(-3000));
  expect(r.code).toBe(0);
  expect(r.vulkan.join("\n")).toBe("");
  expect(r.text).not.toMatch(/AddressSanitizer|VUID|Validation Error|Validation Warning/);
  // It says that it is there, and nothing else.
  expect([...r.openxr.matchAll(/\| ([\w-]+) \|/g)].map(m => m[1])).toEqual(["VUID-CoreValidation-Initialize", "VUID-CoreValidation-Destroy"]);
  const over = r.calls.at(-1)!;
  expect([over.images, over.views]).toEqual([0, 0]);
  for (const what of ["Session", "Swapchain", "ActionSet"]) expect(named(r, `xrDestroy${what}`).length).toBe(named(r, `xrCreate${what}`).filter(c => c.result === 0).length);
  expect(named(r, "xrDestroySpace").length).toBe([...named(r, "xrCreateReferenceSpace"), ...named(r, "xrCreateActionSpace")].length);
  expect(r.end.left).toBe(left);
}
/// The calls of each frame that nothing was wrong in, in short.
function order(r: Run): string[] {
  const short: Record<string, string> = { xrWaitFrame: "wait", xrBeginFrame: "begin", xrSyncActions: "sync", xrLocateViews: "eyes", xrAcquireSwapchainImage: "take", xrWaitSwapchainImage: "ready", xrReleaseSwapchainImage: "give", xrEndFrame: "end" };
  const all = new Map<number, string[]>();
  for (const c of r.calls) if (c.call && short[c.call] && c.result >= 0) all.set(c.frame, [...(all.get(c.frame) ?? []), short[c.call] + (c.call === "xrEndFrame" ? `:${c.layers}` : "")]);
  return [...all.values()].map(x => x.join(" "));
}
const SHOWN = "wait begin sync take ready eyes give end:1";

beforeAll(async () => {
  if (!HERE) return console.warn("left out: packages/openxr needs `bun tools/build_deps.ts --with xr` and `bun tools/monado.ts`");
  if (!LAVAPIPE) throw new Error("no lavapipe here: install Mesa's Vulkan drivers, or name its JSON file in LAVAPIPE_ICD");
  if (!monadoIsBuilt()) throw new Error(`no Monado in ${MONADO.home}: run bun tools/monado.ts`);
  if (!existsSync(join(ROOT, "packages/openxr/vendor/lib"))) throw new Error("no OpenXR loader: run bun tools/build_deps.ts --with xr");
  dir = mkdtempSync(join(tmpdir(), "openxr-"));
  for (const d of ["run", "home", "vulkan", "openxr", "checks", "control"]) mkdirSync(join(dir, d), { mode: 0o700 });
  program = join(dir, "openxr_proof");
  const C = ["clang", "-std=c11", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Werror", "-shared", "-fPIC", "-fvisibility=hidden", "-O1"];
  must([...C, "-o", join(dir, "passes.so"), "tools/fixtures/vulkan_passes.c"]);
  must([...C, "-I", "packages/openxr/vendor/include", "-o", join(dir, "calls.so"), "tools/fixtures/openxr_calls.c"]);
  writeFileSync(join(dir, "vulkan/passes.json"), JSON.stringify({
    file_format_version: "1.2.0",
    layer: { name: "VK_LAYER_SAUSAGE_passes", type: "GLOBAL", library_path: join(dir, "passes.so"), api_version: "1.3.0", implementation_version: "1", description: "what passes are made of" },
  }));
  // With full paths: a name alone is looked for where the system has its libraries, and a layer that is not found there is passed over.
  for (const [file, name, library] of [["calls", "XR_APILAYER_SAUSAGE_calls", join(dir, "calls.so")], ["checks", "XR_APILAYER_LUNARG_core_validation", MONADO.openxrValidation]])
    writeFileSync(join(dir, `openxr/${file}.json`), JSON.stringify({ file_format_version: "1.0.0", api_layer: { name, library_path: library, api_version: "1.0", implementation_version: "1", description: file } }));
  // This version of the layer takes its settings from a file, and no variable. The other one is to see that it says something at all.
  for (const [d, enables] of [["checks", "SYNCHRONIZATION_VALIDATION"], ["control", "BEST_PRACTICES"]])
    writeFileSync(join(dir, d, "vk_layer_settings.txt"), `khronos_validation.enables = VK_VALIDATION_FEATURE_ENABLE_${enables}_EXT\nkhronos_validation.report_flags = error,warn\nkhronos_validation.debug_action = VK_DBG_LAYER_ACTION_LOG_MSG\nkhronos_validation.log_filename = stdout\n`);
  panels = join(dir, "panels_headset");
  must(["blood", "build", ...(ASAN ? ["--asan"] : []), "examples/openxr_proof/src/main.blood", "-o", program]);
  must(["blood", "build", ...(ASAN ? ["--asan"] : []), "examples/panels_proof/headset/src/main.blood", "-o", panels]);
  service = Bun.spawn([MONADO.service], {
    stdin: "ignore", stdout: Bun.file(join(dir, "monado.log")), stderr: Bun.file(join(dir, "monado.err")),
    env: env({ LD_LIBRARY_PATH: MONADO.libraries, XRT_COMPOSITOR_NULL: "1", P_OVERRIDE_ACTIVE_CONFIG: "remote", XRT_NO_STDIN: "1" }),
  });
  hands = await Devices.connect();
  for (let i = 0; i < 100 && !existsSync(join(dir, "run/monado_comp_ipc")); ++i) await Bun.sleep(50);
  if (service.exitCode !== null) throw new Error(`Monado has ended, maybe as another one runs here:\n${readFileSync(join(dir, "monado.err"), "utf8").slice(-2000)}`);
  // Which GPU it has: never this machine's own.
  expect(readFileSync(join(dir, "monado.err"), "utf8")).not.toMatch(/NVIDIA|GeForce|Radeon|Intel\(R\)/);
}, 600_000);
afterAll(async () => {
  hands?.close();
  service?.kill();
  await service?.exited;
  if (dir && !process.env.KEEP) rmSync(dir, { recursive: true, force: true }); else console.log(dir);
});

test("a game plays in the headset: 3 ticks a frame, each with its own poses, the runtime's own eyes back while the play space turns, and hands that get lost", async () => {
  const r = await play({ hz: 60, frames: 75, turn: 3, pulse_at: 30, budget: 1 }, "50:recenter", {
    32: () => hands.set({ head: [0.3, 1.7, 0.1], right: { a: true, trigger: 1, stick: [0, 1] }, left: { stick: [0.5, 0.25] } }),
    40: () => hands.set({ left: { active: false } }),
    48: () => hands.set({ left: { at: [-0.4, 1.2, -0.3] } }),
  });
  fine(r);
  const steady = frames(r).filter(l => l.frame > 10);
  expect(steady.filter(l => l.ticks === 3).length).toBeGreaterThan(50);
  for (const l of steady) { expect(l.drew).toBe(true); expect(l.said).toBe(""); expect(ended(r, l.frame).layers).toBe(1); }
  expect(new Set(order(r).slice(10))).toEqual(new Set([SHOWN]));

  // The ticks of a frame are as far apart as ticks are, and the last one is when the frame is seen.
  const shown = named(r, "xrWaitFrame").find(c => c.frame === 25)!.time, heads = named(r, "xrLocateSpace").filter(c => c.frame === 25).map(c => shown - c.time);
  expect(heads.length).toBe(line(r, 25).ticks);
  heads.forEach((t, i) => expect(Math.abs(t - (heads.length - 1 - i) * 1e9 / 60)).toBeLessThan(1000));

  // The runtime gets what it gave for that frame, to the last digit, and the game draws from where its play space is.
  for (const l of steady) {
    const gave = named(r, "xrLocateViews").filter(c => c.frame === l.frame), got = ended(r, l.frame);
    expect(gave.length).toBe(1);
    expect(got.eyes).toEqual(gave[0].eyes);
    expect(got.time).toBe(gave[0].time);
    expect(got.slices).toEqual([0, 1]);
    const deg = 3 * l.frame * Math.PI / 180, [x, y, z] = gave[0].eyes[0];
    near(l.eyes[0].pose.pos.x, 0.06 * l.frame + x * Math.cos(deg) + z * Math.sin(deg));
    near(l.eyes[0].pose.pos.y, y);
    near(l.eyes[0].pose.pos.z, z * Math.cos(deg) - x * Math.sin(deg));
  }

  // XR_A | XR_RIGHT_TRIGGER, and up is negative as on every stick here. Poses in the play space, without the rig.
  const pressed = line(r, 38);
  expect(pressed.buttons).toBe(1 | 256);
  near(pressed.head.x, 0.3); near(pressed.head.y, 1.7);
  expect(pressed.hands[1].trigger).toBe(1); expect(pressed.hands[1].stick_y).toBe(-1);
  expect(pressed.hands[0].flags).toBe(63); near(pressed.hands[0].velocity.x, 0.5);
  near(pressed.pad.move_x, 0.5); near(pressed.pad.move_y, -0.25); expect(pressed.pad.active).toBe(1);
  // A lost hand stays where it was, and says that it is lost; the other one and the head go on.
  const lost = line(r, 46);
  expect(lost.hands[0].flags).toBe(0); near(lost.hands[0].grip.pos.x, -0.2); expect(lost.hands[0].velocity.x).toBe(0);
  expect(lost.hands[1].flags).toBe(63); expect(lost.flags).toBe(7); expect(lost.buttons).toBe(0);
  expect(line(r, 54).hands[0].flags).toBe(63); near(line(r, 54).hands[0].grip.pos.x, -0.4);

  // One tick hears that the play space lies elsewhere: the first whose poses are of after that.
  const told = r.calls.find(c => c.recenter)!.recenter!, heard = frames(r).filter(l => l.recentered);
  expect(heard.length).toBe(1); expect(heard[0].recentered).toBe(1);
  expect(Math.max(...named(r, "xrLocateSpace").filter(c => c.frame === heard[0].frame).map(c => c.time))).toBeGreaterThanOrEqual(told);

  const pulse = named(r, "xrApplyHapticFeedback");
  expect(pulse.length).toBe(1); expect(pulse[0].frame).toBe(30); expect(pulse[0].ms).toBe(100); near(pulse[0].strength, 0.5);
  expect(r.end.headset.counts.shown).toBeGreaterThan(60);
  expect(r.end.text).toContain("Monado");
}, 60_000);

test("frames without a tick: nothing is asked of the poses, and what was pressed in them is heard once by the next tick", async () => {
  // 4 or 5 frames to a tick, and a press of 2 frames every 16.
  const at: Record<number, () => void> = {};
  for (const f of [15, 31, 47, 63]) { at[f] = () => hands.set({ right: { a: true } }); at[f + 2] = () => hands.set({}); }
  const r = await play({ hz: 4, frames: 75 }, "", at);
  fine(r);
  const all = frames(r).filter(l => l.frame > 10);
  expect(new Set(all.map(l => l.ticks))).toEqual(new Set([0, 1]));
  expect(new Set(order(r).slice(10))).toEqual(new Set([SHOWN]));
  for (const l of all.filter(l => l.ticks === 0)) { expect(named(r, "xrLocateSpace").some(c => c.frame === l.frame)).toBe(false); expect(l.drew).toBe(true); }
  const ticks = all.filter(l => l.ticks === 1).map(l => l.buttons & 1);
  expect(ticks.filter((b, i) => b && !ticks[i - 1]).length).toBe(4);
}, 60_000);

test("the system's menu, the headset taken off and put on again, frames that nobody sees, and a late image", async () => {
  hands.set({});
  const hold = { 5: () => hands.set({ right: { a: true, trigger: 1, stick: [1, 0] as [number, number] } }) };
  const r = await play({ hz: 60, frames: 95 }, "20:visible 30:focused 38:synchronized 44:visible 48:focused 52:stopping 70:hidden 76:shown 82:late 88:dropped", hold);
  fine(r);
  expect(line(r, 18).buttons).toBe(1 | 256);
  // Under a menu the game goes on, hears nothing of the controllers, and still sees where they are, though not that they move.
  // What the layer plays in a frame is heard by the next one.
  for (let f = 21; f < 31; ++f) {
    const l = line(r, f);
    expect([l.phase, l.overlay, l.suspended, l.plays, l.drew]).toEqual(["Visible", true, false, true, true]);
    expect([l.buttons, l.hands[1].trigger, l.hands[1].stick_x, l.pad.buttons]).toEqual([0, 0, 0, 0]);
    expect([l.hands[1].flags, l.hands[1].velocity.x]).toEqual([15, 0]);
  }
  expect(line(r, 33).buttons).toBe(1 | 256);
  for (let f = 39; f < 45; ++f) { const l = line(r, f); expect([l.phase, l.plays, l.ticks, l.opened, ended(r, f).layers]).toEqual(["Synchronized", false, 0, false, 0]); }
  // The time in which the game stood still is no time for it.
  expect(line(r, 45).dt).toBe(0);

  // Taken off: the session ends and begins again, and is the same one with the same images.
  const states = r.calls.filter(c => c.state).map(c => c.state);
  expect(states.join(" ")).toContain("4 3 6 1 2 3 4 5");
  expect(named(r, "xrEndSession").length).toBe(1);
  expect(named(r, "xrBeginSession").length).toBe(2);
  expect(named(r, "xrCreateSession").length).toBe(1);
  const off = r.lines.filter(l => l.step === "Idle" && l.frame >= 50);
  expect(off.length).toBeGreaterThan(0);
  for (const l of off) { expect(l.suspended).toBe(true); }
  const back = frames(r).filter(l => l.frame > 52 && l.plays);
  expect(back[0].dt).toBe(0);
  expect(line(r, 65).buttons).toBe(1 | 256);

  // The runtime wants no picture: none is drawn, and the ticks go on.
  for (let f = 70; f < 76; ++f) { const l = line(r, f); expect([l.draws, l.opened, ended(r, f).layers]).toEqual([false, false, 0]); expect(l.ticks).toBeGreaterThan(0); }
  // An image that does not come in time is waited for in the next frame, and not taken twice.
  const late = named(r, "xrWaitSwapchainImage").find(c => c.result === 1)!;
  expect(ended(r, late.frame).layers).toBe(0);
  expect(named(r, "xrAcquireSwapchainImage").some(c => c.frame === late.frame + 1)).toBe(false);
  expect(ended(r, late.frame + 1).layers).toBe(1);
  expect(named(r, "xrAcquireSwapchainImage").length).toBe(named(r, "xrReleaseSwapchainImage").length);
  expect(r.end.headset.counts.late_images).toBe(1);
  expect(frames(r).some(l => l.said.startsWith("xr.events_lost"))).toBe(true);
}, 60_000);

test("a draw that fails, one that is left out, and a head that is lost or nowhere end their frames with nothing, and the next one is shown", async () => {
  const r = await play({ hz: 60, frames: 75, fail_at: 20, skip_at: 25 }, "30:blind 35:seeing 40:broken 45:whole 50:fails=xrLocateViews 55:fails=xrAcquireSwapchainImage 60:fails=xrSyncActions");
  fine(r);
  expect(line(r, 20).said).toBe("render.bad_eyes");
  const empty = named(r, "xrEndFrame").filter(c => c.frame > 10 && c.layers === 0).map(c => c.frame);
  expect(empty).toEqual([20, 25, 30, 31, 32, 33, 34, 40, 41, 42, 43, 44, 50, 55]);
  for (const f of [21, 26, 36, 46, 51, 56, 61]) { expect(ended(r, f).layers).toBe(1); expect(line(r, f).drew).toBe(true); }
  // The image goes back whenever it was taken.
  expect(named(r, "xrAcquireSwapchainImage").filter(c => c.result === 0).length).toBe(named(r, "xrReleaseSwapchainImage").length);
  // A head that nobody sees stays where it was and is not valid; one at NaN is the same, and is counted.
  for (const f of [32, 42]) { const l = line(r, f); expect(l.flags).toBe(1); near(l.head.y, 1.6); expect(l.ticks).toBeGreaterThan(0); }
  expect(line(r, 47).flags).toBe(7);
  expect(r.end.headset.refused_poses).toBeGreaterThan(0);
  for (const [f, call] of [[50, "xrLocateViews"], [55, "xrAcquireSwapchainImage"], [60, "xrSyncActions"]] as const) expect(line(r, f).said).toContain(call);
  expect(line(r, 60).buttons).toBe(0);
}, 60_000);

test("whichever call finds the session lost, a new one is made, with as many images and views as before, and a quit ends it", async () => {
  const calls = ["xrWaitFrame", "xrBeginFrame", "xrSyncActions", "xrLocateViews", "xrAcquireSwapchainImage", "xrReleaseSwapchainImage", "xrEndFrame"];
  const r = await play({ hz: 60, frames: 999, exit_at: 150 }, [...calls.map((c, i) => `${15 * (i + 1)}:lost=${c}`), "120:loss", "120:away=2"].join(" "));
  fine(r, { left: true });
  expect(named(r, "xrCreateSession").length).toBe(9);
  expect(r.end.headset.counts.lost).toBe(8);
  // Of the last frame that was shown in each session.
  const counts: string[] = [];
  let last: Call | undefined;
  for (const c of r.calls) { if (c.call === "xrEndFrame" && c.layers === 1) last = c; if (c.call === "xrDestroySession") counts.push(`${last!.images} images, ${last!.views} views`); }
  expect(counts.length).toBe(9);
  expect(new Set(counts).size).toBe(1);
  const textures = calls.map((_, i) => line(r, 15 * (i + 1) - 2).textures);
  expect(new Set(textures).size).toBe(1);
  // The headset was gone for a while, and looked for twice.
  expect(named(r, "xrGetSystem").filter(c => c.result === -35).length).toBe(2);
  // The real end, by the runtime: STOPPING, IDLE, EXITING.
  expect(r.calls.filter(c => c.state).map(c => c.state).slice(-3)).toEqual([6, 1, 8]);
  expect(r.lines.at(-1)!.step).toBe("Leave");
}, 60_000);

test("a runtime that ends, one without a headset, one without linear light, and none at all are told for what they are", async () => {
  const ends = await play({ frames: 60 }, "15:ended");
  fine(ends, { left: true });
  expect(ends.lines.at(-1)!.said).toStartWith("xr.instance_lost");
  const gone = await play({}, "0:away=99");
  expect(gone.code).toBe(2); expect(gone.text).toContain("xr.no_headset");
  const unorm = await play({}, "0:unorm");
  expect(unorm.text + JSON.stringify(unorm.lines)).toContain("xr.no_format");
  const none = await play({}, "", {}, { XR_RUNTIME_JSON: join(dir, "nothing.json") });
  expect(none.code).toBe(2); expect(none.text).toContain("xr.no_runtime");
}, 60_000);

for (const [what, args] of [["plain", {}], ["with 4 samples and half the size", { aa: 4, scale: 50 }], ["through the post pass", { post: 1, scale: 100 }], ["by the Quest path", { quest: 1 }], ["by the Quest path at half the size and through the post pass", { quest: 1, post: 1, scale: 50 }]] as const) {
  test(`a known grey is that grey in the runtime's image, ${what}`, async () => {
    for (const grey of [16, 128, 235]) {
      const r = await play({ frames: 16, read_at: 14, scale: 100, grey, ...args });
      fine(r);
      expect(r.calls.find(c => c.format)!.format).toBe(43); // VK_FORMAT_R8G8B8A8_SRGB
      const [p] = r.pixels;
      expect(p.same).toBe(true);
      for (const px of [p.middle, p.other]) for (const c of px.slice(0, 3)) expect(Math.abs(c - grey)).toBeLessThanOrEqual(1);
    }
  }, 60_000);
}

test("a headset gets the Quest path when the game asks for it, and the full one when not", async () => {
  for (const [quest, pass, other] of [[1, "nearest depth", "depth"], [0, "depth", "nearest depth"]] as const) {
    const r = await play({ frames: 8, quest, depth: 1, scale: 50 });
    fine(r);
    expect(r.end.headset.counts.shown).toBeGreaterThan(0);
    expect(r.end.passes).toContain(pass);
    expect(r.end.passes).not.toContain(other);
  }
}, 60_000);

// --- panels (slice 8) ---

// Monado's null compositor cannot be read back. So these look at the layers that it is given in xrEndFrame, and at the images of the panels
// before they are given back: what is in them, which chain each is of, and where the layer says that it is.

type Quad = { at: number; chain: number; of_head: number; flags: number; both: number; slice: number; pose: number[]; size: number[]; px: number[] };
const show = (args: Record<string, number | string>, script = "", at: Record<number, () => void> = {}, more: Record<string, string> = {}) => play(args, script, at, more, panels);
const quads = (r: Run, frame: number): Quad[] => ended(r, frame).quads;
const all_near = (a: number[], b: number[], by = 1e-4) => { expect(a.length).toBe(b.length); a.forEach((x, i) => expect(Math.abs(x - b[i]), `${a} is not ${b}`).toBeLessThan(by)); };
const close_to = (a: number[], b: number[]) => a.forEach((x, i) => expect(Math.abs(x - b[i]), `${a} is not ${b}`).toBeLessThanOrEqual(1));
type V = [number, number, number];
type Q = [number, number, number, number];
const turned = ([x, y, z, w]: Q, [a, b, c]: V): V => {
  const [u, v, t] = [2 * (y * c - z * b), 2 * (z * a - x * c), 2 * (x * b - y * a)];
  return [a + w * u + y * t - z * v, b + w * v + z * u - x * t, c + w * t + x * v - y * u];
};
const times = ([ax, ay, az, aw]: Q, [bx, by, bz, bw]: Q): Q => [aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx, aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz];
const about = (axis: 0 | 1 | 2, rad: number): Q => { const q: Q = [0, 0, 0, Math.cos(rad / 2)]; q[axis] = Math.sin(rad / 2); return q; };
/// Images of panels are taken, waited for and given back in turn, each as often as the others, and a layer only shows one that was given back.
function chains_are_fine(r: Run) {
  const taken = new Map<number, number>(), given = new Set<number>();
  for (const c of r.calls) {
    if (c.call === "xrAcquireSwapchainImage" && c.result === 0) { expect(taken.get(c.chain) ?? 0).toBe(0); taken.set(c.chain, 1); }
    if (c.call === "xrReleaseSwapchainImage" && c.result === 0) { expect(taken.get(c.chain)).toBe(1); taken.set(c.chain, 0); given.add(c.chain); }
    if (c.call === "xrEndFrame") for (const q of (c.quads ?? []) as Quad[]) { expect(taken.get(q.chain)).toBe(0); expect(given.has(q.chain)).toBe(true); expect([q.both, q.slice, q.px[0], q.px[1]]).toEqual([1, 0, 0, 0]); }
  }
}

test("a button on the wrist is pressed by the hand's ray and a hand hides it, and a pause menu of the compositor is pressed, changes and goes away", async () => {
  const right = (at: V, trigger = 0) => () => hands.set({ right: { at, trigger } });
  const [button, change, close]: V[] = [[-0.2, 1.35, -0.2], [-0.1625, 1.6, -0.5], [0.1625, 1.6, -0.5]];
  const r = await show({ mode: "room", frames: 85, read: "12,22,42,60,80" }, "", {
    14: right([-0.11, 1.462, -0.25]), 24: right(button), 29: right(button, 1), 34: right(button), 44: right(change), 49: right(change, 1), 54: right(change), 62: right(close), 67: right(close, 1), 72: right(close),
  });
  fine(r); chains_are_fine(r);
  const at = (f: number) => line(r, f) as any;
  for (const l of frames(r)) expect(l.said).toBe("");
  // The computer on the wrist is a mesh in the picture of the eyes, which the runtime has for itself: no layer is made for it.
  expect(at(12).wrist.of).toBeGreaterThan(80);
  expect([at(12).wrist.left, at(12).wrist.right]).toEqual([at(12).wrist.of, at(12).wrist.of]);
  for (const n of [at(22).wrist.left, at(22).wrist.right]) expect(n).toBeLessThan(at(22).wrist.of * 0.75);
  expect([at(28).game.at, at(28).game.presses, at(28).game.menu]).toEqual(["Wrist", 0, false]);
  expect(quads(r, 28)).toEqual([]);

  expect([at(42).game.presses, at(42).game.menu]).toEqual([1, true]);
  for (const f of [42, 60]) {
    const [q, ...more] = quads(r, f);
    expect(more).toEqual([]);
    // Over the eyes, where it was opened in the play space: the rig of the game is taken off again.
    expect([q.at, q.of_head, q.flags, q.px[2], q.px[3]]).toEqual([1, 0, 0, 640, 400]);
    all_near(q.pose, [0, 1.6, -1.2, 0, 0, 0, 1]); all_near(q.size, [0.8, 0.5]);
    expect(ended(r, f).layers).toBe(2);
  }
  expect([at(48).game.at, at(48).game.presses]).toEqual(["Menu", 1]);
  expect([at(60).game.presses, at(60).game.ground]).toEqual([2, 1]);
  const [one, two] = [at(42).images[0], at(60).images[0]];
  close_to(one.corner, [115, 26, 128, 255]); close_to(two.corner, [13, 115, 115, 255]);
  expect([one.width, one.height]).toEqual([640, 400]);

  // The pulse of each press, and nothing of the menu after the last one.
  expect([at(80).game.presses, at(80).game.menu, at(80).images.length]).toEqual([3, false, 0]);
  expect([quads(r, 80).length, ended(r, 80).layers]).toEqual([0, 1]);
  expect(named(r, "xrApplyHapticFeedback").length).toBe(3);
  // It was paused for as long as the menu was there.
  expect(at(66).game.played).toBe(at(42).game.played);
  expect(at(80).game.played).toBeGreaterThan(at(66).game.played);
}, 60_000);

test("panels of the world, the play space and the head lie where they are while the play space turns, and alpha counts where it should", async () => {
  hands.set({});
  const r = await show({ mode: "spaces", frames: 40, read: "20" }, "", { 25: () => hands.set({ head: [0.4, 1.5, 0.2] }) });
  fine(r); chains_are_fine(r);
  for (let f = 10; f <= 40; ++f) {
    const l = line(r, f) as any, [world, play, head] = quads(r, f);
    expect(quads(r, f).length).toBe(3);
    expect([world.of_head, play.of_head, head.of_head]).toEqual([0, 0, 1]);
    // XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT, and not the one that says that the colors are not multiplied with it.
    expect([world.flags, play.flags, head.flags]).toEqual([0, 2, 0]);
    // The rig of this very frame, put before it again, gives the place in the world.
    const back = about(1, 0.04 * l.frame), place = turned(back, world.pose.slice(0, 3) as V), q = times(back, world.pose.slice(3) as Q);
    all_near([place[0] + 0.05 * l.frame, place[1], place[2]], [1, 1.5, -2], 1e-3);
    all_near(q.map(x => x * Math.sign(q[3])), about(0, 0.5), 1e-3);
    for (const p of [play, head]) all_near(p.pose, [0.1, 1.4, -1, 0, 0, 0, 1]);
    for (const p of [world, play, head]) all_near(p.size, [0.6, 0.3]);
  }
  const [red, white, green] = (line(r, 20) as any).images;
  close_to(red.middle, [200, 10, 10, 255]);
  // Half of it in linear light, and the alpha beside it.
  const linear = (x: number) => x <= 0.04045 ? x / 12.92 : ((x + 0.055) / 1.055) ** 2.4, srgb = (x: number) => x <= 0.0031308 ? x * 12.92 : 1.055 * x ** (1 / 2.4) - 0.055;
  const half = 255 * srgb(linear(240 / 255) * 128 / 255);
  close_to(white.middle, [half, half, half, 128]);
  close_to(green.middle, [10, 200, 10, 255]);
  expect([red, white, green].map(i => [i.width, i.height])).toEqual([[64, 32], [64, 64], [40, 20]]);
}, 60_000);

test("a texture that changes its size gets other images, and one that is gone takes its panel away, is told once, and leaves the others", async () => {
  const r = await show({ mode: "sizes", frames: 145, read: "12,18,35" });
  fine(r); chains_are_fine(r);
  const made = named(r, "xrCreateSwapchain").filter(c => c.layers_of !== 2 && c.layers === 1);
  expect(made.map(c => [c.width, c.height])).toEqual([[32, 32], [64, 32], [100, 50]]);
  const of = (frame: number) => quads(r, frame).map(q => [q.px[2], q.px[3]]);
  expect(of(12)).toEqual([[32, 32], [64, 32]]);
  for (const f of [15, 18, 29]) expect(of(f)).toEqual([[32, 32], [100, 50]]);
  close_to((line(r, 18) as any).images[1].middle, [200, 200, 10, 255]);
  for (const f of [30, 35, 39, 45]) expect(of(f)).toEqual([[32, 32]]);
  const said = frames(r).filter(l => l.said);
  expect(said.map(l => l.frame)).toEqual([30]);
  expect(said[0].said).toStartWith("xr.panel_gone");
  expect((line(r, 35) as any).panels.map((p: any) => p.fate)).toEqual(["Shown", "Gone"]);
  // The images that nobody uses any more go before the session does.
  const destroyed = named(r, "xrDestroySwapchain").filter(c => c.frame > 0 && c.frame < 140);
  expect(destroyed.map(c => c.chain).sort()).toEqual(made.slice(1).map(c => c.chain).sort());
}, 60_000);

test("broken panels are refused with what to do, and those before them stay", async () => {
  const r = await show({ mode: "broken", frames: 40 });
  fine(r); chains_are_fine(r);
  const said = frames(r).filter(l => l.said);
  // A wrong size and one too many are told each time that the game asks for them, and a texture that is no picture once.
  const first = (code: string) => said.find(l => l.said.startsWith(code))!;
  expect(first("xr.bad_panel:").frame).toBe(10);
  expect(first("xr.bad_panel_texture").frame).toBe(20);
  expect(first("xr.too_many_panels").frame).toBe(30);
  for (const l of [first("xr.bad_panel:"), first("xr.bad_panel_texture"), first("xr.too_many_panels")]) expect(l.said).toMatch(/\(.+; .+; .+; .+\)$/);
  expect(said.filter(l => l.said.startsWith("xr.bad_panel_texture")).length).toBe(1);
  for (const f of [9, 12, 15, 19, 35]) expect(quads(r, f).length).toBe(2);
  // One too many changes nothing of what was there in the frame before.
  for (const f of [20, 25, 29, 30]) expect(quads(r, f).length).toBe(1);
  expect((line(r, 25) as any).panels.map((p: any) => p.fate)).toEqual(["Shown", "Refused"]);
}, 60_000);

test("of more panels than the runtime has layers the last ones are shown, and it is told once", async () => {
  const few = await show({ mode: "many", frames: 20 }, "0:layers=4");
  fine(few); chains_are_fine(few);
  const xs = (r: Run, f: number) => quads(r, f).map(q => Math.round(q.pose[0]));
  for (const f of [5, 15]) { expect(ended(few, f).layers).toBe(4); expect(xs(few, f)).toEqual([12, 13, 14]); expect(quads(few, f).map(q => q.at)).toEqual([1, 2, 3]); }
  const said = frames(few).filter(l => l.said);
  expect(said.length).toBe(1); expect(said[0].said).toStartWith("xr.panels_over_limit"); expect(said[0].said).toContain("at most 3");
  const all = await show({ mode: "many", frames: 20 }, "0:layers=16");
  fine(all); chains_are_fine(all);
  for (const f of [5, 15]) { expect(ended(all, f).layers).toBe(16); expect(xs(all, f)).toEqual([...Array(15).keys()]); }
}, 60_000);

test("panels outlive a lost session, with as many images and views as before, and whatever goes wrong with one leaves the picture and gives its image back", async () => {
  const calls = ["panel:xrCreateSwapchain", "panel:xrAcquireSwapchainImage", "panel:xrWaitSwapchainImage", "panel:xrReleaseSwapchainImage", "xrEndFrame", "xrWaitFrame"];
  const r = await show({ mode: "keep", frames: 95 }, calls.map((c, i) => `${15 * i}:lost=${c}`).join(" "));
  fine(r);
  expect(named(r, "xrCreateSession").length).toBe(7);
  const counts: string[] = [];
  let last: Call | undefined;
  for (const c of r.calls) { if (c.call === "xrEndFrame" && c.layers === 3) last = c; if (c.call === "xrDestroySession" && last) { counts.push(`${last.images} images, ${last.views} views`); last = undefined; } }
  expect(counts.length).toBe(6);
  expect(new Set(counts).size).toBe(1);
  expect(quads(r, 93).length).toBe(2);

  const ills = await show({ mode: "keep", frames: 90 }, "20:late_panel 30:fails=panel:xrAcquireSwapchainImage 40:fails=panel:xrWaitSwapchainImage 50:fails=panel:xrReleaseSwapchainImage");
  fine(ills);
  // One that is late shows what it had before; one that failed is not there for that frame.
  expect(quads(ills, 20).length).toBe(2);
  expect(frames(ills).some(l => (l as any).panels.some((p: any) => p.fate === "Late"))).toBe(true);
  for (const f of [30, 40, 50]) { expect(quads(ills, f).length).toBe(1); expect(ended(ills, f).layers).toBe(2); }
  for (const f of [22, 33, 43, 53, 88]) expect(quads(ills, f).length).toBe(2);
  for (const [f, call] of [[30, "xrAcquireSwapchainImage"], [40, "xrWaitSwapchainImage"], [50, "xrReleaseSwapchainImage"]] as const) { expect(line(ills, f).said).toStartWith("xr.failed"); expect(line(ills, f).said).toContain(call); }
}, 90_000);

test("an image that was taken is given back also when the GPU refused the copy into it, and the next frame shows it", async () => {
  const r = await show({ mode: "copy", frames: 35 }, "", {}, { PASSES_SPOIL: "77x55" });
  fine(r); chains_are_fine(r);
  const each = (call: string, frame: number) => named(r, call).filter(c => c.frame === frame && c.panel && c.result === 0).length;
  expect(line(r, 20).said).toStartWith("xr.panel_not_drawn");
  expect([each("xrAcquireSwapchainImage", 20), each("xrWaitSwapchainImage", 20), each("xrReleaseSwapchainImage", 20)]).toEqual([3, 3, 3]);
  // The first one found no memory for what draws it. The two after it had some, and the eyes are there.
  expect((line(r, 20) as any).panels.map((p: any) => p.fate)).toEqual(["Failed", "Shown", "Shown"]);
  expect([quads(r, 20).length, ended(r, 20).layers]).toEqual([2, 3]);
  for (const f of [21, 30]) { expect(line(r, f).said).toBe(""); expect(quads(r, f).length).toBe(3); }
}, 60_000);

test("a frame with panels allocates nothing, and the order is OpenXR's: no image is given back before all are drawn, and none shown before that", async () => {
  const r = await show({ mode: "keep", frames: 70, budget: 1 });
  fine(r); chains_are_fine(r);
  expect(new Set(order(r).slice(10, 48))).toEqual(new Set(["wait begin sync take ready eyes take ready take ready give give give end:3"]));
  // The eyes' own image takes a little of bgpu to give back. Panels add nothing to it.
  // bgpu keeps its fences in a list that it makes anew when one is still waited for, which is one more at times and not ours.
  const allocs = (from: number, to: number) => Math.min(...frames(r).filter(l => l.frame >= from && l.frame <= to).map(l => (l as any).end_allocs));
  expect(allocs(20, 49)).toBe(allocs(55, 70));
  expect(r.end.headset.counts.panel_chains).toBe(2);
}, 60_000);

test("Vulkan's validation would have said something", async () => {
  const r = await play({ frames: 5 }, "", {}, { VK_LAYER_SETTINGS_PATH: `${dir}/control` });
  expect(r.vulkan.join("\n")).toContain("BestPractices");
}, 60_000);
