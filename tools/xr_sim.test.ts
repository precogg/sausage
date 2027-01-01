// ADR 0121, slice 3: a game for a headset at a desk. Run with bun test ./tools/xr_sim.test.ts.
// It plays examples/eyes_proof/play with SAUSAGE_XR=sim on lavapipe alone, never on the GPU of this machine, as views lost the device on
// NVIDIA's driver. What the window shows is left in build/xr_sim/eyes.png.
import { afterEach, expect } from "bun:test";
import { cpSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { beforeAll, test } from "./lib/linux_test";

const ROOT = join(import.meta.dir, "..");
const SAUSAGE = join(ROOT, "build/sausage");
const LAVAPIPE = process.env.LAVAPIPE_ICD ?? ["/usr/share/vulkan/icd.d/lvp_icd.json", "/usr/share/vulkan/icd.d/lvp_icd.x86_64.json"].find(existsSync);
// The same folder each time, as Blood keeps a cache for each.
const GAME = join(ROOT, "build/xr_sim/game");
const PICTURE = join(ROOT, "build/xr_sim/eyes.png");
const { VK_ICD_FILENAMES, VK_ADD_DRIVER_FILES, SAUSAGE_XR, ...BARE } = process.env;
const ENV = { ...BARE, VK_DRIVER_FILES: LAVAPIPE ?? "" };

const write = (path: string, change: (text: string) => string) => writeFileSync(join(GAME, path), change(readFileSync(join(GAME, path), "utf8")));
function sausage(...args: string[]) {
  const r = Bun.spawnSync([SAUSAGE, ...args], { cwd: GAME, env: ENV, stdout: "pipe", stderr: "pipe" });
  return { code: r.exitCode, text: `${r.stdout}${r.stderr}` };
}
const state = () => { try { return JSON.parse(readFileSync(join(GAME, ".sausage/dev/state.json"), "utf8")); } catch { return undefined; } };

let playing: { p: Bun.Subprocess } | undefined;
/// Plays with `SAUSAGE_XR` as `mode`. `said` is what it prints, a diagnostic for a line.
function play(mode: string) {
  rmSync(join(GAME, ".sausage/dev/state.json"), { force: true });
  const p = Bun.spawn([SAUSAGE, "dev", "--headless", "--jsonl", "--size", "1280x720"], { cwd: GAME, env: { ...ENV, SAUSAGE_XR: mode }, stdin: "ignore", stdout: "pipe", stderr: "pipe" });
  const game = { said: "", ended: false, p };
  playing = game;
  const read = async (s: ReadableStream<Uint8Array>) => { for await (const b of s) game.said += new TextDecoder().decode(b); };
  void Promise.all([read(p.stdout), read(p.stderr), p.exited]).then(() => { game.ended = true; });
  return game;
}
async function until<T>(what: string, game: ReturnType<typeof play>, get: () => T | undefined | false, ms = 400_000): Promise<T> {
  for (const end = Date.now() + ms; Date.now() < end; await Bun.sleep(200)) {
    const x = get();
    if (x) return x;
    if (game.ended) break;
  }
  throw new Error(`no ${what}:\n${game.said.slice(-4000)}\n${JSON.stringify(state())?.slice(-3000)}`);
}
// Also after a test that failed, as the next one would find the game of that.
afterEach(async () => { if (playing) { sausage("dev", "--stop"); await playing.p.exited; playing = undefined; } });

beforeAll(() => {
  if (!LAVAPIPE) throw new Error("no lavapipe here: install Mesa's Vulkan drivers, or name its JSON file in LAVAPIPE_ICD");
  const r = Bun.spawnSync(["blood", "build", "packages/cli", "-o", SAUSAGE], { cwd: ROOT, stdout: "pipe", stderr: "pipe" });
  if (r.exitCode !== 0) throw new Error(`${r.stdout}${r.stderr}`);
  mkdirSync(GAME, { recursive: true });
  cpSync(join(ROOT, "examples/eyes_proof/play"), GAME, { recursive: true, filter: path => !path.includes(".sausage") });
  write("sausage.toml", t => t.replace('path = "../../.."', `path = ${JSON.stringify(ROOT)}`));
}, 600_000);

test("a game for a headset plays at a desk with SAUSAGE_XR=sim, and the session outlives a new build", async () => {
  const game = play("sim");
  const first = await until("frame with hands", game, () => { const s = state(); return s?.state?.with_hands > 90 && s.modules?.xr?.headset.pulsed > 0 && s; });
  const xr = first.modules.xr;
  console.log(JSON.stringify(xr));
  expect(first.render.viewports).toBe(1);
  expect(first.state.head.y).toBeCloseTo(1.6, 3);
  const look = sausage("look", "--window", PICTURE);
  expect(look.text).toContain("eyes.png");
  expect(look.code).toBe(0);

  write("game/src/game.blood", t => t.replace("BUILD: u32 = 1u32", "BUILD: u32 = 2u32"));
  const second = await until("second build", game, () => { const s = state(); return s?.state?.build === 2 && s.modules.xr.headset.pulsed > xr.headset.pulsed && s; });
  // The same state goes on, and so does the session that is in the program around it.
  expect(second.state.with_hands).toBeGreaterThan(first.state.with_hands);
  expect(second.modules.xr.asked).toBeGreaterThan(xr.asked);
  expect(game.said).not.toContain('"code":"render.');
}, 600_000);

test("without it the game plays flat, and a word that is no mode is told", async () => {
  const game = play("simm");
  const s = await until("flat frame", game, () => { const s = state(); return s?.state?.tick > 30 && s; });
  expect(s.state.with_hands).toBe(0);
  await until("diagnostic", game, () => game.said.includes("xr.bad_mode"), 20_000);
}, 600_000);

test("what ships may not have the simulator in it", () => {
  expect(sausage("check").text).not.toContain("xr_dev");
  write("app/package.blood", t => t.replace('        Dep { name: "xr",', '        Dep { name: "xr_dev", source: .Path { path: "../.sausage/packages/xr_dev" }, allow_ffi: true }\n        Dep { name: "xr",'));
  const r = sausage("check");
  console.log(r.text.trim().slice(0, 900));
  expect(r.code).not.toBe(0);
  expect(r.text).toContain("xr_dev");
}, 300_000);
