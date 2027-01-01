// ADR 0121, slice 8: panels of both kinds at a desk. Run with bun test ./tools/panels.test.ts. It draws on lavapipe alone, never on the GPU of
// this machine, as views lost the device on NVIDIA's driver. With Monado they are in openxr.test.ts.
// Pictures of each step stay in build/panels/.
import { afterEach, expect } from "bun:test";
import { cpSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { beforeAll, test } from "./lib/linux_test";

const ROOT = join(import.meta.dir, "..");
const SAUSAGE = join(ROOT, "build/sausage");
const LAVAPIPE = process.env.LAVAPIPE_ICD ?? ["/usr/share/vulkan/icd.d/lvp_icd.json", "/usr/share/vulkan/icd.d/lvp_icd.x86_64.json"].find(existsSync);
// The same folder each time, as Blood keeps a cache for each.
const OUT = join(ROOT, "build/panels"), GAME = join(OUT, "game"), PROOF = join(OUT, "panels_proof");
const TAKES = join(GAME, ".sausage/dev/takes");
const { VK_ICD_FILENAMES, VK_ADD_DRIVER_FILES, SAUSAGE_XR, ...BARE } = process.env;
const ENV = { ...BARE, VK_DRIVER_FILES: LAVAPIPE ?? "" };
const SOURCE = "game/src/game.blood";

const write = (path: string, change: (text: string) => string) => {
  const before = readFileSync(join(GAME, path), "utf8"), after = change(before);
  if (after === before) throw new Error(`nothing to change in ${path}`);
  writeFileSync(join(GAME, path), after);
};
function sausage(...args: string[]) {
  const r = Bun.spawnSync([SAUSAGE, ...args], { cwd: GAME, env: ENV, stdout: "pipe", stderr: "pipe" });
  return { code: r.exitCode, text: `${r.stdout}${r.stderr}` };
}
const state = () => { try { return JSON.parse(readFileSync(join(GAME, ".sausage/dev/state.json"), "utf8")); } catch { return undefined; } };

let playing: { p: Bun.Subprocess } | undefined;
function play() {
  rmSync(join(GAME, ".sausage/dev/state.json"), { force: true });
  const p = Bun.spawn([SAUSAGE, "dev", "--headless", "--jsonl", "--size", "1280x720"], { cwd: GAME, env: { ...ENV, SAUSAGE_XR: "sim" }, stdin: "ignore", stdout: "pipe", stderr: "pipe" });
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
  mkdirSync(GAME, { recursive: true });
  for (const args of [["packages/cli", "-o", SAUSAGE], ["--release", "examples/panels_proof/src/main.blood", "-o", PROOF]]) {
    const r = Bun.spawnSync(["blood", "build", ...args], { cwd: ROOT, stdout: "pipe", stderr: "pipe" });
    if (r.exitCode !== 0) throw new Error(`${r.stdout}${r.stderr}`);
  }
  cpSync(join(ROOT, "examples/panels_proof/play"), GAME, { recursive: true, filter: path => !path.includes(".sausage") });
  cpSync(join(ROOT, "examples/panels_proof/room/src"), join(GAME, "game/src"), { recursive: true });
  write("sausage.toml", t => t.replace('path = "../../.."', `path = ${JSON.stringify(ROOT)}`));
}, 600_000);

test("a ray presses the wrist and the menu, a hand hides the one and not the other, and panels of each space are where they were put, in both eyes", () => {
  const r = Bun.spawnSync([PROOF, OUT], { cwd: ROOT, env: ENV, stdout: "pipe", stderr: "pipe" });
  const said = `${r.stdout}${r.stderr}`;
  console.log(said.trim());
  expect(said).toEndWith("\nok\n");
  expect(r.exitCode).toBe(0);
  expect(said.match(/^ok: /gm)!.length).toBe(23);
}, 120_000);

/// How many pixels of a picture of the window have this color.
function count(png: string, [r, g, b]: number[]): number {
  const raw = Bun.spawnSync(["ffmpeg", "-v", "error", "-i", png, "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], { stdout: "pipe" }).stdout;
  let n = 0;
  for (let i = 0; i < raw.length; i += 3) if (Math.abs(raw[i] - r) + Math.abs(raw[i + 1] - g) + Math.abs(raw[i + 2] - b) <= 6) n++;
  return n;
}
function window_has(name: string): number {
  const png = join(OUT, `${name}.png`), look = sausage("look", "--window", png);
  expect(look.code, look.text).toBe(0);
  return count(png, [115, 26, 128]);
}

test("the window of sausage dev shows the menu over both eyes, a new build goes on with it, and one that is refused after its trial changes no panel", async () => {
  // Nobody has a mouse here, so the menu is open from the start.
  write(SOURCE, t => t.replace("    s.build = BUILD\n", "    s.build = BUILD\n    if s.tick == 0u64 { s.menu = true; s.menu_at = rig().mul(platform.Pose { pos: core.V3.new(0.0f32, 1.6f32, -1.2f32) }) }\n"));
  const game = play();
  const panels = (s: any) => s?.modules?.xr?.headset.panels;
  await until("menu", game, () => { const s = state(); return s?.state?.tick > 60 && panels(s)?.length === 1 && s; });
  expect(panels(state())[0]).toMatchObject({ space: "World", size_m: { x: 0.8, y: 0.5 }, see_through: false });
  const first = window_has("window");
  expect(first).toBeGreaterThan(5000);

  write(SOURCE, t => t.replace("BUILD: u32 = 1u32", "BUILD: u32 = 2u32"));
  await until("second build", game, () => { const s = state(); return s?.state?.build === 2 && panels(s)?.length === 1 && s; });
  await Bun.sleep(500);
  expect(Math.abs(window_has("window_reloaded") - first)).toBeLessThan(first / 20);

  // One that would take the menu away, and falls over in its first tick.
  write(SOURCE, t => t.replace("BUILD: u32 = 2u32", "BUILD: u32 = 3u32").replace("    s.tick += 1u64\n", "    s.tick += 1u64\n    let none: [u32; 2] = [1u32, 2u32]\n    s.presses += none[s.tick + 7u64]\n").replace("if s.menu { xr.Show.set_panels(", "if s.build < 3u32 { xr.Show.set_panels("));
  const before = game.said.length;
  await until("refusal", game, () => game.said.slice(before).includes('"code":"hot.trap"'), 200_000);
  await Bun.sleep(1000);
  const s = state();
  expect(s.state.build).toBe(2);
  expect(panels(s).length).toBe(1);
  expect(Math.abs(window_has("window_refused") - first)).toBeLessThan(first / 20);
  expect(game.said).not.toContain('"code":"render.');
  expect(game.said).not.toContain('"code":"xr.');
}, 900_000);

test("a take with a press by ray plays to the same state twice", async () => {
  cpSync(join(ROOT, "examples/panels_proof/room/src"), join(GAME, "game/src"), { recursive: true });
  const game = play();
  await until("start", game, () => state()?.state?.tick > 30);
  for (const x of ["still", "hands", "played"]) rmSync(join(TAKES, x), { force: true, recursive: true });
  const still = sausage("dvr", "export", "--last", "1", "--name", "still");
  expect(still.code, still.text).toBe(0);
  sausage("dev", "--stop");
  await game.p.exited;
  const made = sausage("x", "hands", join(TAKES, "still"), join(TAKES, "hands"));
  expect(made.code, made.text).toBe(0);
  // The first pass has nothing to compare with, and says so by its exit code. The second is compared with it.
  expect(sausage("loop", "run", join(TAKES, "hands"), "--out", join(TAKES, "played")).text).toContain("played 90 of 90 ticks");
  const again = sausage("loop", "run", join(TAKES, "played"));
  expect(again.code, again.text).toBe(0);
  expect(again.text).toContain("90 states that were recorded are the same");

  const states = readFileSync(join(TAKES, "played/states.jsonl"), "utf8").trim().split("\n").map(x => JSON.parse(x));
  const at = (tick: number) => states.find(x => x.at === tick).state;
  expect(at(24)).toMatchObject({ presses: 0, menu: false, at: "Wrist" });
  expect(at(29)).toMatchObject({ presses: 1, menu: true });
  expect(at(58)).toMatchObject({ presses: 1, ground: 0, at: "Menu" });
  expect(at(90)).toMatchObject({ presses: 2, menu: true, ground: 1 });
}, 600_000);
