// ADR 0121, slice 5a. Run with bun test ./tools/quest.test.ts. What draws both eyes in one pass runs on lavapipe alone, never on the GPU of
// this machine, as views lost the device on NVIDIA's driver. One eye by itself has no views, so that runs on the machine's GPU too:
// lavapipe has no 2 samples.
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
  dir = mkdtempSync(join(tmpdir(), "quest-"));
  program = join(dir, "eyes_proof");
  const r = Bun.spawnSync(["blood", "build", "--release", "examples/eyes_proof/src/main.blood", "-o", program], { cwd: ROOT, stdout: "pipe", stderr: "pipe" });
  if (r.exitCode !== 0) throw new Error(`${r.stdout}${r.stderr}`);
}, 600_000);
afterAll(() => { if (dir) rmSync(dir, { recursive: true, force: true }); });

/// With `lavapipe` only that is there for it: the loader looks at no other driver.
async function run(mode: "--quest" | "--quest-alone", lavapipe: boolean) {
  if (mode === "--quest" && !lavapipe) throw new Error("both eyes are drawn on lavapipe only");
  const { VK_ICD_FILENAMES, VK_ADD_DRIVER_FILES, ...env } = process.env;
  const p = Bun.spawn([program, mode], { cwd: ROOT, stdout: "pipe", stderr: "pipe", env: lavapipe ? { ...env, VK_DRIVER_FILES: LAVAPIPE! } : process.env });
  const [out, err, code] = await Promise.all([new Response(p.stdout).text(), new Response(p.stderr).text(), p.exited]);
  return { code, text: `${out}${err}` };
}

const numbers = (text: string, re: RegExp) => [...text.matchAll(re)].map(m => m.slice(1).map(Number));

/// What holds for each count of samples that was drawn: two pairs of eyes, two sizes, 2 eyes.
function holds(text: string, counts: number) {
  const depth = numbers(text, /^depth, .*: (\d+) of \d+ pixels wrong, (\d+) on edges, \d+ where the middle sees less, (\d+) empty$/gm);
  expect(depth.length).toBe(counts * 8);
  for (const [wrong, edges, empty] of depth) { expect(wrong).toBe(0); expect(edges).toBeGreaterThan(50); expect(empty).toBeGreaterThan(1000); }
  const half = numbers(text, /^half, .*: corners within ([\d.]+) pixels, (\d+) pixels mixed of (\d+) beside an edge/gm);
  expect(half.length).toBe(counts * 8);
  for (const [corner, mixed, beside] of half) { expect(corner).toBeLessThan(0.75); expect(mixed).toBe(0); expect(beside).toBeGreaterThan(100); }
  // An odd width, an odd height, and both.
  expect(text).toMatch(/^half, .*, \d*[13579]x\d*[13579], /m);
  expect(numbers(text, /^fog, .*: (\d+) of/gm).length).toBe(counts);
}

test("both eyes with 4 samples: depth, half size, fog, and each layer is that eye alone", async () => {
  const r = await run("--quest", true);
  expect(r.text).toEndWith("\nok\n");
  expect(r.code).toBe(0);
  expect(r.text).toContain("4 samples for 2 layers: taken\n");
  // Lavapipe has no 2 samples. They are refused by name, and not made 1 or 4.
  expect(r.text).toContain("2 samples for 2 layers: refused, render.quest_path\n");
  holds(r.text, 1);
  const layers = numbers(r.text, /eye [01]: at most (\d+) of 255 apart/g);
  // Two pairs of eyes, 8 ways to draw, 2 eyes.
  expect(layers.length).toBe(32);
  for (const [off] of layers) expect(off).toBeLessThanOrEqual(2);
}, 120_000);

test("one eye by itself on lavapipe", async () => {
  const r = await run("--quest-alone", true);
  expect(r.text).toEndWith("\nok\n");
  expect(r.code).toBe(0);
  holds(r.text, 1);
}, 120_000);

test("one eye by itself on this machine's own GPU, with 2 samples where it has them", async () => {
  const r = await run("--quest-alone", false);
  expect(r.text).toEndWith("\nok\n");
  expect(r.code).toBe(0);
  const taken = numbers(r.text, /^(\d) samples for 1 layers: taken$/gm).flat();
  if (!taken.includes(2)) console.log("2 samples are not proven here: this device has none");
  expect(taken).toContain(4);
  holds(r.text, taken.length);
}, 120_000);
