// ADR 0122, slice 5: `sausage touch` plays a round, and `state.json` names the owner in each step. Run with bun test ./tools/touch_round.test.ts.
// It plays examples/touch_round without a window, on lavapipe, so that the GPU of this machine has no part in it. What the overlay looks
// like is left in build/touch_round/overlay.png.
import { afterAll, expect } from "bun:test";
import { cpSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { beforeAll, test } from "./lib/linux_test";

const ROOT = join(import.meta.dir, "..");
const SAUSAGE = join(ROOT, "build/sausage");
const LAVAPIPE = process.env.LAVAPIPE_ICD ?? ["/usr/share/vulkan/icd.d/lvp_icd.json", "/usr/share/vulkan/icd.d/lvp_icd.x86_64.json"].find(existsSync);
// The same folder each time, as Blood keeps a cache for each.
const GAME = join(ROOT, "build/touch_round/game");
const { VK_ICD_FILENAMES, VK_ADD_DRIVER_FILES, ...BARE } = process.env;
const ENV = { ...BARE, VK_DRIVER_FILES: LAVAPIPE ?? "" };
const STATE = join(GAME, ".sausage/dev/state.json");

const write = (path: string, change: (text: string) => string) => writeFileSync(join(GAME, path), change(readFileSync(join(GAME, path), "utf8")));
function sausage(...args: string[]) {
  const r = Bun.spawnSync([SAUSAGE, ...args], { cwd: GAME, env: ENV, stdout: "pipe", stderr: "pipe" });
  return { code: r.exitCode, text: `${r.stdout}${r.stderr}`, out: `${r.stdout}` };
}
const state = () => { try { return JSON.parse(readFileSync(STATE, "utf8")); } catch { return undefined; } };
/// Does it, and gives the `touch` part that state.json has right after the answer. The answer has the same.
function touch(...args: string[]) {
  const r = sausage("touch", ...args, "--json");
  expect(r.code, r.text).toBe(0);
  const answer = JSON.parse(r.out);
  expect(answer.ok).toBe(true);
  const now = state().touch;
  expect(now.fingers.map((f: any) => [f.id, f.owner])).toEqual(answer.event.touch.fingers.map((f: any) => [f.id, f.owner]));
  return now;
}
const finger = (t: any, n: number) => t.fingers.find((f: any) => f.finger === n);
const lifted = (t: any, n: number) => t.ended.findLast((f: any) => f.finger === n);
/// The middle of something to press, by its owner and its name.
function place(t: any, owner: string, on: string) {
  const a = t.areas.find((x: any) => x.owner === owner && x.on === on);
  if (!a) throw new Error(`nothing called ${on}: ${JSON.stringify(t.areas)}`);
  return [Math.round(a.x + a.w / 2), Math.round(a.y + a.h / 2)].map(String);
}
function refused(...args: string[]) {
  const r = sausage("touch", ...args, "--json");
  expect(r.code, r.text).not.toBe(0);
  const d = JSON.parse(r.out || r.text);
  return d.diagnostic ?? d;
}

const game = { said: "", ended: false };
let p: Bun.Subprocess<"ignore", "pipe", "pipe"> | undefined;
async function until<T>(what: string, get: () => T | undefined | false, ms = 400_000): Promise<T> {
  for (const end = Date.now() + ms; Date.now() < end; await Bun.sleep(50)) {
    const x = get();
    if (x) return x;
    // A build that failed mends nothing by itself, and one that failed after a change is the change's fault.
    if (game.ended || game.said.includes('"event":"build_failed"')) break;
  }
  throw new Error(`no ${what}:\n${game.said.slice(-4000)}\n${JSON.stringify(state())?.slice(-3000)}`);
}
const round = (what: string, is: (s: any) => boolean) => until(what, () => { const s = state()?.state; return s && is(s) && s; }, 30_000);

beforeAll(async () => {
  if (!LAVAPIPE) throw new Error("no lavapipe here: install Mesa's Vulkan drivers, or name its JSON file in LAVAPIPE_ICD");
  const r = Bun.spawnSync(["blood", "build", "packages/cli", "-o", SAUSAGE], { cwd: ROOT, stdout: "pipe", stderr: "pipe" });
  if (r.exitCode !== 0) throw new Error(`${r.stdout}${r.stderr}`);
  mkdirSync(GAME, { recursive: true });
  cpSync(join(ROOT, "examples/touch_round"), GAME, { recursive: true, filter: path => !path.includes(".sausage") });
  write("sausage.toml", t => t.replace('path = "../.."', `path = ${JSON.stringify(ROOT)}`));
  rmSync(STATE, { force: true });
  p = Bun.spawn([SAUSAGE, "dev", "--headless", "--jsonl", "--size", "1280x720"], { cwd: GAME, env: ENV, stdin: "ignore", stdout: "pipe", stderr: "pipe" });
  const read = async (s: ReadableStream<Uint8Array>) => { for await (const b of s) game.said += new TextDecoder().decode(b); };
  void Promise.all([read(p.stdout), read(p.stderr), p.exited]).then(() => { game.ended = true; });
  await until("first tick", () => state()?.state?.tick > 5);
}, 900_000);
afterAll(async () => { if (p) { sausage("dev", "--stop"); await p.exited; } });

test("without a touch screen nothing is in state.json, and sausage touch says so", () => {
  expect("touch" in state()).toBe(false);
  const d = refused();
  expect(d.code).toBe("touch.no_screen");
  expect(d.did_you_mean).toBe("sausage touch show");
  expect("touch" in state()).toBe(false);
});

test("sausage touch plays a round, and state.json names the owner in each step", async () => {
  let t = touch("show");
  expect(t).toMatchObject({ made: true, overlay: true, told: true, points: 1, fingers: [], problem: null });

  // A view: its button sends when the finger leaves on it.
  t = touch("down", "1", ...place(t, "view", "START"));
  expect(finger(t, 1)).toMatchObject({ owner: "view", view: 1, on: "START" });
  expect(state().state.round.phase).toBe("Title");
  t = touch("up", "1");
  expect(t.fingers).toEqual([]);
  expect(lifted(t, 1)).toMatchObject({ owner: "view", view: 1, on: "START", cancelled: false });
  await round("start of the round", s => s.round.phase === "Play");

  // The pad: a stick in its zone, and a button beside it.
  t = touch("down", "1", "200", "500");
  expect(finger(t, 1)).toMatchObject({ owner: "pad", on: "stick" });
  t = touch("move", "1", "270,500");
  expect(t.pad).toMatchObject({ shown: true, move_x: 1, held: [] });
  await round("fence", s => s.round.x === 0.5);
  t = touch("down", "2", ...place(t, "pad", "south + confirm"));
  expect(finger(t, 2)).toMatchObject({ owner: "pad", on: "south + confirm" });
  expect(finger(t, 1)).toMatchObject({ owner: "pad", on: "stick" });
  expect(t.pad).toMatchObject({ held: ["south"], menu: ["confirm"], move_x: 1 });
  const look = sausage("look", "--window", join(ROOT, "build/touch_round/overlay.png"));
  expect(look.code, look.text).toBe(0);
  t = touch("up", "2");
  expect(lifted(t, 2)).toMatchObject({ owner: "pad", on: "south + confirm" });
  await round("bell", s => Math.abs(s.round.x - 0.9) < 1e-5);
  t = touch("up", "1");
  expect(lifted(t, 1)).toMatchObject({ owner: "pad", on: "stick" });
  expect(t.pad.move_x).toBe(0);

  // The world has what nobody else wants.
  t = touch("down", "3", "800", "200");
  expect(finger(t, 3)).toMatchObject({ owner: "world", view: null, on: "" });
  t = touch("up", "3");
  expect(lifted(t, 3)).toMatchObject({ owner: "world" });
  const over = await round("end of the round", s => s.round.phase === "Over");
  expect(over.rounds).toBe(1);

  // One that the system takes is no press.
  t = touch("down", "4", ...place(t, "view", "AGAIN"));
  expect(finger(t, 4)).toMatchObject({ owner: "view", on: "AGAIN" });
  t = touch("cancel", "4");
  expect(lifted(t, 4)).toMatchObject({ owner: "view", cancelled: true });
  expect(state().state.round.phase).toBe("Over");
}, 120_000);

test("a script plays the next round", async () => {
  const r = sausage("touch", "play", "round.touch.json");
  expect(r.code, r.text).toBe(0);
  expect(r.text).toContain("finger 4 is up at 640, 200: world");
  const s = await round("second round", s => s.rounds === 2);
  expect(s.round.phase).toBe("Over");
  // Whole frames do not count here, but ticks: each finger had its owner.
  const t = state().touch;
  expect([1, 2, 3, 4].map(n => lifted(t, n)?.owner)).toEqual(["view", "pad", "pad", "world"]);
}, 120_000);

test("what cannot be is refused with what would be right", () => {
  for (const [args, code] of [
    [["dwon", "1", "2", "3"], "cli.bad_touch"], [["down", "9", "2", "3"], "cli.bad_touch"], [["play", "[{\"tick\": 0, \"x\": 1}]"], "cli.bad_touch_script"],
    [["down", "1", "1280", "3"], "touch.off_screen"], [["move", "1", "5", "3"], "touch.not_down"], [["play", "[{\"tick\": 0, \"x\": 5000, \"y\": 1}]"], "touch.off_screen"],
  ] as const) {
    const d = refused(...args);
    expect(d.code).toBe(code);
    for (const field of ["path", "field", "message", "expected", "actual", "fix"]) expect(d[field], `${code} ${field}`).not.toBe("");
  }
  expect(refused("dwon", "1").did_you_mean).toBe("down");
});

test("off takes the screen away, and a game that takes no touches says how to", async () => {
  expect(sausage("touch", "off").code).toBe(0);
  await until("state without a screen", () => state() && !("touch" in state()), 20_000);

  write("game/src/game.blood", t => t.replace("TOUCHES: bool = true", "TOUCHES: bool = false"));
  let d: any;
  await until("build without touches", () => { const r = sausage("touch", "down", "1", "640", "360", "--json"); d = JSON.parse(r.out).diagnostic; if (r.code === 0) sausage("touch", "off"); return r.code === 1 && d; }, 300_000);
  expect(d.code).toBe("touch.not_taken");
  expect(d.did_you_mean).toBe("platform.Input.take_touches(true)");
  expect(d.fix).toContain("on_reload");
  await until("state", () => state() && !("touch" in state()), 20_000);
  expect(game.said).not.toContain('"event":"trap"');
}, 400_000);

test("nothing of the overlay, the made screen or the listener is in what ships", () => {
  const check = sausage("check");
  expect(check.code, check.text).toBe(0);
  const app = join(ROOT, "build/touch_round/app");
  const r = sausage("build", "-o", app);
  expect(r.code, r.text).toBe(0);
  const bytes = readFileSync(app);
  // The game's own part is there, so the words would be found if they were.
  expect(bytes.includes("input.bad_touches") || bytes.includes("input.bad_touch_pad") || bytes.includes("START")).toBe(true);
  for (const word of ["touch.untold", "touch.not_taken", "touch.off_screen", "runner_core"]) expect(bytes.includes(word), word).toBe(false);
  write("app/package.blood", t => t.replace('        Dep { name: "game",', '        Dep { name: "runner_core", source: .Path { path: "../.sausage/packages/runner_core" } }\n        Dep { name: "game",'));
  const wrong = sausage("check");
  expect(wrong.code).not.toBe(0);
  expect(wrong.text).toContain("runner_core");
}, 600_000);
