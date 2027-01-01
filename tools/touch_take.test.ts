/**
 * A take of a phone that is turned on the way, as a video of another size (ADR 0122, slice 6): `sausage x phone` of examples/sandbox_touch
 * puts the fingers into a take of `sausage dev`, `sausage loop run` plays it twice the same, and `sausage tape video` renders it. It needs
 * ffmpeg and lavapipe, and leaves the GPU alone.
 *
 *     bun test ./tools/touch_take.test.ts
 *
 * The video and two of its frames stay in build/touch_take/.
 */
import { expect } from "bun:test";
import { existsSync, mkdirSync, readFileSync, rmSync } from "node:fs";
import { join } from "node:path";
import { beforeAll, test } from "./lib/linux_test";
import { program, ROOT } from "./lib/run";

const GAME = join(ROOT, "examples/sandbox_touch");
const SAUSAGE = join(ROOT, "build", program("sausage"));
const OUT = join(ROOT, "build/touch_take");
const LAVAPIPE = process.env.LAVAPIPE_ICD ?? ["/usr/share/vulkan/icd.d/lvp_icd.json", "/usr/share/vulkan/icd.d/lvp_icd.x86_64.json"].find(existsSync);
const { VK_ICD_FILENAMES, VK_ADD_DRIVER_FILES, ...BARE } = process.env;
const ENV = { ...BARE, VK_DRIVER_FILES: LAVAPIPE ?? "" };
const [W, H, TURN] = [960, 540, 90];

function run(...args: string[]): string {
  const r = Bun.spawnSync(args, { cwd: GAME, env: ENV, stdout: "pipe", stderr: "pipe" });
  const said = `${r.stdout}${r.stderr}`;
  if (r.exitCode !== 0) throw Error(args.join(" ") + "\n" + said);
  return said;
}

beforeAll(() => {
  const r = Bun.spawnSync(["blood", "build", "packages/cli", "-o", SAUSAGE], { cwd: ROOT, stdout: "pipe", stderr: "pipe" });
  if (r.exitCode !== 0) throw Error(`${r.stdout}${r.stderr}`);
}, 600_000);

/** Any take will do, as only its first state is used. */
async function still(take: string) {
  rmSync(take, { force: true, recursive: true });
  const dev = Bun.spawn([SAUSAGE, "dev", "--headless", "--jsonl", "--size", "1280x720"], { cwd: GAME, env: ENV, stdout: "pipe", stderr: "pipe" });
  let said = "";
  const reading = Promise.all([dev.stdout, dev.stderr].map(async (s) => { for await (const x of s) said += new TextDecoder().decode(x); }));
  try {
    for (let i = 0; !said.includes('"event":"started"'); i++) {
      if (i > 3000 || dev.exitCode !== null || said.includes('failed"')) throw Error("sausage dev does not start:\n" + said);
      await Bun.sleep(100);
    }
    // On a processor that also draws, it takes a while until two ticks are kept.
    for (let i = 0; ; i++) {
      await Bun.sleep(1200);
      const r = Bun.spawnSync([SAUSAGE, "dvr", "export", "--last", "1", "--name", "still"], { cwd: GAME, env: ENV, stdout: "pipe", stderr: "pipe" });
      if (r.exitCode === 0) break;
      const why = `${r.stdout}${r.stderr}`;
      if (i > 50 || !why.includes("dvr.out_of_range")) throw Error("sausage dvr export:\n" + why);
    }
    run(SAUSAGE, "dev", "--stop");
    await dev.exited;
  } finally {
    if (dev.exitCode === null) dev.kill();
    await reading;
  }
}

/** The columns and rows of a frame in which anything is drawn beside the black around it: from, to. */
function drawn(rgb: Uint8Array): [number, number, number, number] {
  const box: [number, number, number, number] = [W, -1, H, -1];
  for (let y = 0; y < H; y++)
    for (let x = 0; x < W; x++) {
      const i = (y * W + x) * 3;
      if (rgb[i] + rgb[i + 1] + rgb[i + 2] < 60) continue;
      box[0] = Math.min(box[0], x); box[1] = Math.max(box[1], x); box[2] = Math.min(box[2], y); box[3] = Math.max(box[3], y);
    }
  return box;
}

test("a take that is turned on the way plays as recorded, and is a video of another size", async () => {
  if (!LAVAPIPE) throw Error("no lavapipe here: install Mesa's Vulkan drivers, or name its JSON file in LAVAPIPE_ICD");
  mkdirSync(OUT, { recursive: true });
  const [base, phone, played] = ["still", "phone", "played"].map((x) => join(GAME, ".sausage/dev/takes", x));
  await still(base);
  run(SAUSAGE, "x", "phone", base, phone);
  // The first pass has nothing to compare with, and says so by its exit code. The second is compared with it.
  rmSync(played, { force: true, recursive: true });
  const first = Bun.spawnSync([SAUSAGE, "loop", "run", phone, "--out", played], { cwd: GAME, env: ENV, stdout: "pipe", stderr: "pipe" });
  expect(`${first.stdout}${first.stderr}`).toContain("played 150 of 150 ticks");
  expect(run(SAUSAGE, "loop", "run", played)).toContain("150 states that were recorded are the same");

  const states = readFileSync(join(played, "states.jsonl"), "utf8").trim().split("\n").map((x) => JSON.parse(x));
  const at = (tick: number) => states.find((x) => x.at === tick).state;
  expect(at(TURN)).toMatchObject({ page: "Sticks", came: 2, cancelled: 0 });
  expect(at(TURN).walker.z).toBeLessThan(-3);
  expect(at(TURN + 1)).toMatchObject({ came: 2, cancelled: 2 });
  expect(at(TURN + 1).fingers.safe).toEqual({ left: 0, top: 94, right: 0, bottom: 68 });
  expect(at(150)).toMatchObject({ page: "Map", came: 5, cancelled: 2 });
  expect(at(150).chart.zoom).toBeCloseTo(160, 1);

  const video = join(OUT, "turned.mp4");
  run(SAUSAGE, "tape", "video", played, video, "--width", String(W), "--height", String(H));
  expect(run("ffprobe", "-v", "error", "-select_streams", "v", "-show_entries", "stream=width,height,nb_frames", "-of", "csv=p=0", video).trim()).toBe(`${W},${H},150`);
  // 1720 by 800 in 960 by 540, and then 800 by 1720: as large as each fits, in the middle.
  for (const [tick, w, h] of [[60, 960, 447], [140, 251, 540]]) {
    run("ffmpeg", "-v", "error", "-y", "-i", video, "-vf", `select=eq(n\\,${tick})`, "-frames:v", "1", join(OUT, `tick_${tick}.png`));
    const raw = Bun.spawnSync(["ffmpeg", "-v", "error", "-i", video, "-vf", `select=eq(n\\,${tick})`, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], { stdout: "pipe" });
    const [x0, x1, y0, y1] = drawn(raw.stdout);
    const off = [x0 - (W - w) / 2, x1 + 1 - (W + w) / 2, y0 - (H - h) / 2, y1 + 1 - (H + h) / 2];
    expect(off.every((d) => Math.abs(d) <= 3), `tick ${tick} is drawn in ${[x0, x1, y0, y1]}`).toBe(true);
  }
}, 600_000);
