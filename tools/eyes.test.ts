// ADR 0121, slice 3. Run with bun test ./tools/eyes.test.ts. It draws on lavapipe alone, never on the GPU of this machine, as views lost the
// device on NVIDIA's driver.
import { afterAll, expect } from "bun:test";
import { existsSync, mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { beforeAll, test } from "./lib/linux_test";

const ROOT = join(import.meta.dir, "..");
const LAVAPIPE = process.env.LAVAPIPE_ICD ?? ["/usr/share/vulkan/icd.d/lvp_icd.json", "/usr/share/vulkan/icd.d/lvp_icd.x86_64.json"].find(existsSync);
let dir = "", program = "";

beforeAll(() => {
  if (!LAVAPIPE) throw new Error("no lavapipe here: install Mesa's Vulkan drivers, or name its JSON file in LAVAPIPE_ICD");
  dir = mkdtempSync(join(tmpdir(), "eyes-"));
  program = join(dir, "eyes_proof");
  const r = Bun.spawnSync(["blood", "build", "--release", "examples/eyes_proof/src/main.blood", "-o", program], { cwd: ROOT, stdout: "pipe", stderr: "pipe" });
  if (r.exitCode !== 0) throw new Error(`${r.stdout}${r.stderr}`);
}, 600_000);
afterAll(() => { if (dir) rmSync(dir, { recursive: true, force: true }); });

/// Only lavapipe is there for it: the loader looks at no other driver.
function run(args: string[]) {
  const { VK_ICD_FILENAMES, VK_ADD_DRIVER_FILES, ...env } = process.env;
  const r = Bun.spawnSync([program, ...args], { cwd: ROOT, stdout: "pipe", stderr: "pipe", env: { ...env, VK_DRIVER_FILES: LAVAPIPE! } });
  return { code: r.exitCode, text: `${r.stdout}${r.stderr}` };
}

test("points land where they should, each eye is what it is alone, and one shader draws flat and for the eyes", () => {
  const r = run([]);
  expect(r.text).toEndWith("one shader drew a flat picture and the eyes in one frame, also after a reload\nok\n");
  expect(r.code).toBe(0);
  const layers = [...r.text.matchAll(/eye [01]: at most (\d+) of 255 apart/g)];
  // Two pairs of eyes, 10 ways to draw, 2 eyes.
  expect(layers.length).toBe(40);
  for (const m of layers) expect(Number(m[1])).toBeLessThanOrEqual(2);
}, 120_000);

test("recording a frame for both eyes takes at most 1.15 times as long as for one", () => {
  const r = run(["--cost"]);
  const ratios = [...r.text.matchAll(/, ([\d.]+) times/g)].map(m => Number(m[1]));
  console.log(r.text.trim());
  expect(ratios.length).toBe(3);
  for (const x of ratios) expect(x).toBeLessThanOrEqual(1.15);
}, 120_000);
