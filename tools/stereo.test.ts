// ADR 0121, slice 1. Run with bun test ./tools/stereo.test.ts. It draws on lavapipe alone, never on the GPU of this machine, as views lost the
// device on NVIDIA's driver. Needs lavapipe, clang and the Vulkan headers.
import { afterAll, expect } from "bun:test";
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { beforeAll, test } from "./lib/linux_test";

const ROOT = join(import.meta.dir, "..");
const LAVAPIPE = process.env.LAVAPIPE_ICD ?? ["/usr/share/vulkan/icd.d/lvp_icd.json", "/usr/share/vulkan/icd.d/lvp_icd.x86_64.json"].find(existsSync);
let dir = "", program = "";

const must = (cmd: string[]) => {
  const r = Bun.spawnSync(cmd, { cwd: ROOT, stdout: "pipe", stderr: "pipe" });
  if (r.exitCode !== 0) throw new Error(`${cmd.join(" ")}\n${r.stdout}${r.stderr}`);
};

beforeAll(() => {
  if (!LAVAPIPE) throw new Error("no lavapipe here: install Mesa's Vulkan drivers, or name its JSON file in LAVAPIPE_ICD");
  dir = mkdtempSync(join(tmpdir(), "stereo-"));
  program = join(dir, "stereo_proof");
  must(["clang", "-std=c11", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Werror", "-shared", "-fPIC", "-fvisibility=hidden", "-O1", "-o", join(dir, "passes.so"), "tools/fixtures/vulkan_passes.c"]);
  writeFileSync(join(dir, "passes.json"), JSON.stringify({
    file_format_version: "1.2.0",
    layer: { name: "VK_LAYER_SAUSAGE_passes", type: "GLOBAL", library_path: join(dir, "passes.so"), api_version: "1.3.0", implementation_version: "1", description: "what passes are made of" },
  }));
  must(["blood", "build", "examples/stereo_proof/src/main.blood", "-o", program]);
}, 600_000);
afterAll(() => { if (dir) rmSync(dir, { recursive: true, force: true }); });

/// Only lavapipe is there for it: the loader looks at no other driver. What the layer wrote comes as lines.
function run(args: string[], name: string, more: Record<string, string> = {}) {
  const out = join(dir, name);
  const { VK_ICD_FILENAMES, VK_ADD_DRIVER_FILES, ...env } = process.env;
  const r = Bun.spawnSync([program, ...args], {
    stdout: "pipe", stderr: "pipe",
    env: { ...env, VK_DRIVER_FILES: LAVAPIPE!, VK_ADD_LAYER_PATH: dir, VK_INSTANCE_LAYERS: "VK_LAYER_SAUSAGE_passes", VK_LOADER_LAYERS_DISABLE: "~implicit~", PASSES_OUT: out, ...more },
  });
  return { code: r.exitCode, text: `${r.stdout}${r.stderr}`, lines: existsSync(out) ? readFileSync(out, "utf8").trim().split("\n") : [] };
}

for (const samples of [1, 2, 4]) {
  test(`both eyes come right from one pass with ${samples} samples, which the images and pipelines really have`, () => {
    const r = run(["--samples", `${samples}`], `passes-${samples}`);
    // Lavapipe has 1, 4 and 8. A count that the driver lacks is refused, never lowered, so 2 needs a GPU: see `stereo-nvidia` in compat/checks.toml.
    const counts = Number(r.text.match(/got 'counts (\d+) in 2 layers/)?.[1] ?? samples);
    if (samples === 2 && !(counts & 2)) {
      expect(r.code).toBe(1);
      expect(r.text).toContain("expected 2 samples in 2 layers");
      expect(r.lines.some(l => l.startsWith("begin"))).toBe(false);
      console.warn(`not proven here: 2 samples, as this driver has the counts ${counts}`);
      return;
    }
    expect(r.text).toBe(`ok: both eyes with ${samples} samples\n`);
    expect(r.code).toBe(0);
    const eyes = r.lines.filter(l => l.startsWith("render_pass views 3 "));
    expect(eyes.length).toBeGreaterThan(0);
    // Color, what it resolves to where it does, and depth.
    const [many, resolved] = [`render_pass views 3 samples ${samples} ${samples}`, `render_pass views 3 samples ${samples} 1 ${samples}`];
    for (const l of eyes) expect([many, resolved]).toContain(l);
    if (samples > 1) expect(eyes).toContain(resolved);
    expect(r.lines).toContain(`image samples ${samples} layers 2`);
    expect(r.lines).toContain(`pipeline samples ${samples}`);
    expect(r.lines.filter(l => /^(image|pipeline) samples/.test(l)).map(l => Number(l.split(" ")[2])).every(n => n === 1 || n === samples)).toBe(true);

    // The viewport and the scissor are set inside of each pass, before its first draw, and nowhere else.
    const order = r.lines.filter(l => /^(begin|end|viewport|scissor|draw)$/.test(l)).join(" ");
    expect(order).toMatch(/^(begin viewport scissor( (viewport|scissor|draw))* end ?)+$/);
    expect(order).toContain("draw");
    expect(r.lines).toContain("submit");
  }, 60_000);
}

test("views are refused on NVIDIA's driver before there is a device, unless asked for all the same", () => {
  const no = run([], "nvidia", { PASSES_VENDOR: "10de" });
  expect(no.code).toBe(1);
  expect(no.text).toContain("gpu.unproven_views");
  expect(no.lines).not.toContain("device");
  const yes = run(["--unproven", "--samples", "1"], "nvidia-unproven", { PASSES_VENDOR: "10de" });
  expect(yes.text).toBe("ok: both eyes with 1 samples\n");
}, 60_000);

test("--compile-only makes the pipelines of all views and gives the GPU nothing to do", () => {
  const r = run(["--compile-only", "--samples", "1"], "compiled");
  expect(r.text).toBe("ok: compiled for 1 samples, and drew nothing\n");
  expect(r.lines.filter(l => l.startsWith("pipeline")).length).toBe(4);
  expect(r.lines).not.toContain("submit");
  expect(r.lines).not.toContain("begin");
}, 60_000);

// NVIDIA's compiler (580.178.04) writes another header in each run, or crashes, for a vertex shader that reads `view_index` and writes a
// point size. Only points need that size, so bgpu leaves it out of pipelines with views that draw none.
test("a vertex shader for views writes no point size", () => {
  const r = run(["--compile-only", "--samples", "1"], "point-size");
  expect(r.code).toBe(0);
  const shaders = r.lines.filter(l => l.startsWith("vertex "));
  // Three pipelines with views, one of which does not read `view_index`, and one without views.
  expect(shaders).toEqual(["vertex view_index 1 point_size 0", "vertex view_index 0 point_size 0", "vertex view_index 1 point_size 0", "vertex view_index 0 point_size 1"]);
}, 60_000);
