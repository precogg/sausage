/**
 * What the yard costs on this machine (ADR 0100), by hand, with little else going on. Prints JSON, and the load of the machine.
 *
 *     bun examples/sandbox_scene/tools/yard_times.ts [loading] [uploading] [spawning] [arriving]    # after `blood build packages/cli -o build/sausage`
 *
 * It builds and cooks first. Only what is measured, about a minute, waits for its turn with the GPU.
 */
import { cpSync, existsSync, mkdirSync, writeFileSync } from "node:fs";
import { loadavg } from "node:os";
import { join } from "node:path";
import { png } from "../../../tools/lib/media";
import { ROOT } from "../../../tools/lib/run";
import { Copy, SAUSAGE } from "./play";

const OUT = join(ROOT, "build/sandbox_scene");
const SIZES = [64, 128, 256, 512, 1024];

/** An evening sky with some grain, which makes a PNG as large as a photo's. */
function evening(n: number): Buffer {
  const pixels = new Uint8Array(n * n * 4);
  let seed = 1;
  for (let y = 0; y < n; y++) {
    const up = Math.floor((y * 200) / n);
    for (let x = 0; x < n; x++) {
      seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff;
      const at = (y * n + x) * 4;
      [220 - up, 90 + (up >> 1), 40 + up + Math.floor((x * 8) / n)].forEach((c, k) => (pixels[at + k] = Math.min(255, c + ((seed >> 16) % 5))));
      pixels[at + 3] = 255;
    }
  }
  return png(n, n, 4, pixels);
}

const parts = process.argv.slice(2).length > 0 ? process.argv.slice(2) : ["loading", "uploading", "spawning", "arriving"];
const game = new Copy(join(OUT, "yard_times"));
await game.must("sync");
const folders: string[] = [];
for (const n of SIZES) {
  const picture = evening(n);
  for (const hour of ["day", "dusk"]) for (let k = 0; k < 12; k++) writeFileSync(game.asset(`yard/${hour}_${k}.png`), picture);
  await game.must("cook");
  const folder = join(OUT, `yard_cooked/${n}x${n}`);
  mkdirSync(folder, { recursive: true });
  cpSync(join(game.dir, ".sausage/assets"), folder, { recursive: true });
  folders.push(folder);
}
// It says how to call it, once it is built.
await game.sausage("x", "--release", "--no-cook", "yard");

const lock = `${process.env.XDG_RUNTIME_DIR}/sausage-gpu.lock`;
const turn = process.platform === "linux" && existsSync(process.env.XDG_RUNTIME_DIR ?? "") ? ["flock", lock] : [];
for (const part of parts) {
  const args = [...turn, SAUSAGE, "x", "--release", "--no-cook", "yard", part, ...(part === "loading" ? folders : [])];
  const p = Bun.spawnSync(args, { cwd: game.dir, stdin: "ignore", stderr: "inherit" });
  if (p.exitCode !== 0) process.exit(1);
  console.log(p.stdout.toString().trim());
  console.log(JSON.stringify({ part, load: loadavg().map((x) => Math.round(x * 10) / 10) }));
}
