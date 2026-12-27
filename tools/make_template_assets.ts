#!/usr/bin/env bun
/**
 * Make hero.png, hero.mesh, sfx/jump.wav, sfx/land.wav and vfx/soft.png of the scaffolded game, in
 * packages/cli/templates/game/assets/.
 *
 * The mesh is a cube of one meter with rounded edges that stands on its origin. Its front, toward +z, shows the right half
 * of the picture and the other sides the left half. The format is described in packages/render/src/mesh.blood.
 */
import { mkdirSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { roundEven } from "./lib/math";
import { png, wav } from "./lib/media";

const OUT = resolve(import.meta.dir, "../packages/cli/templates/game/assets");
const SIZE = 32;
type Vec3 = [number, number, number];

function picture(): Uint8Array {
  const out: number[] = [];
  for (let y = 0; y < SIZE; y++) {
    for (let x = 0; x < SIZE * 2; x++) {
      const u = x % SIZE;
      const front = x >= SIZE;
      let c = y < 22 ? [242, 120, 52] : [206, 84, 40];
      if (front && 9 <= y && y < 17 && ((7 <= u && u < 12) || (20 <= u && u < 25))) {
        c = y < 11 && [7, 8, 20, 21].includes(u) ? [255, 255, 255] : [40, 26, 34];
      }
      if (front && 19 <= y && y < 21 && 12 <= u && u < 20) c = [40, 26, 34];
      out.push(...c);
    }
  }
  return Uint8Array.from(out);
}

function mesh(): Buffer {
  const half = 0.5, bevel = 0.1;
  const inner = half - bevel;
  const steps = [-half, -half + bevel * 0.4, -inner, inner, half - bevel * 0.4, half];
  // Right, up and out of each side; the front is the first.
  const sides: [Vec3, Vec3, Vec3][] = [
    [[1, 0, 0], [0, 1, 0], [0, 0, 1]], [[-1, 0, 0], [0, 1, 0], [0, 0, -1]],
    [[0, 0, -1], [0, 1, 0], [1, 0, 0]], [[0, 0, 1], [0, 1, 0], [-1, 0, 0]],
    [[1, 0, 0], [0, 0, -1], [0, 1, 0]], [[1, 0, 0], [0, 0, 1], [0, -1, 0]],
  ];
  const n = steps.length;
  const stride = 52; // position, normal, uv and a second uv as f32; then 4 u8 and 4 u16 for bones, all 0
  const vertices = Buffer.alloc(sides.length * n * n * stride);
  const indices: number[] = [];
  let vertex = 0;
  sides.forEach(([right, up, out], side) => {
    for (const b of steps) {
      for (const a of steps) {
        const p = [0, 1, 2].map((i) => right[i] * a + up[i] * b + out[i] * half);
        const core = p.map((x) => Math.max(-inner, Math.min(inner, x)));
        const away = p.map((x, i) => x - core[i]);
        const length = Math.sqrt(away.reduce((sum, x) => sum + x * x, 0));
        const normal = away.map((x) => x / length);
        const at = core.map((c, i) => c + normal[i] * bevel);
        const u = (a + half) / 2 + (side === 0 ? 0.5 : 0);
        const v = half - b;
        [at[0], at[1] + half, at[2], ...normal, u, v].forEach((x, i) => vertices.writeFloatLE(x, vertex * stride + i * 4));
        vertex++;
      }
    }
    for (let y = 0; y < n - 1; y++) {
      for (let x = 0; x < n - 1; x++) {
        const i = side * n * n + y * n + x;
        indices.push(i, i + 1, i + n + 1, i, i + n + 1, i + n);
      }
    }
  });
  const head = Buffer.alloc(20);
  head.write("GSM2", 0, "latin1");
  [vertex, indices.length, indices.length, 0].forEach((x, i) => head.writeUInt32LE(x, 4 + i * 4));
  const tail = Buffer.alloc(indices.length * 4);
  indices.forEach((x, i) => tail.writeUInt32LE(x, i * 4));
  return Buffer.concat([head, vertices, tail]);
}

/** A tone that slides from one pitch to another, in Hz, and dies away. */
function tone(first: number, last: number, seconds: number): Buffer {
  const rate = 24000;
  const n = Math.trunc(seconds * rate);
  let turns = 0;
  const samples: number[] = [];
  for (let i = 0; i < n; i++) {
    const t = i / n;
    turns += (first + (last - first) * t) / rate;
    samples.push(roundEven(Math.sin(turns * (2 * Math.PI)) * (1 - t) * 0.4 * 32767));
  }
  return wav(rate, samples);
}

/** A round spot that fades out to its edge, for particles. */
function spot(): Uint8Array {
  const n = 32;
  const out: number[] = [];
  for (let y = 0; y < n; y++) {
    for (let x = 0; x < n; x++) {
      const r = Math.min(1, Math.hypot(x + 0.5 - n / 2, y + 0.5 - n / 2) / (n / 2));
      out.push(255, 255, 255, roundEven((1 - r * r) ** 2 * 255));
    }
  }
  return Uint8Array.from(out);
}

for (const folder of ["sfx", "vfx"]) mkdirSync(join(OUT, folder), { recursive: true });
writeFileSync(join(OUT, "hero.png"), png(SIZE * 2, SIZE, 3, picture()));
writeFileSync(join(OUT, "hero.mesh"), mesh());
writeFileSync(join(OUT, "sfx/jump.wav"), tone(280, 700, 0.18));
writeFileSync(join(OUT, "sfx/land.wav"), tone(170, 60, 0.12));
writeFileSync(join(OUT, "vfx/soft.png"), png(32, 32, 4, spot()));
