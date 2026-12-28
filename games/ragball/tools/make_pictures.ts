#!/usr/bin/env bun
/** Paint what is behind the stands of each arena, assets/venue/*.png. Any 1024 x 256 picture that repeats sideways will do. */
import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { roundEven, wrap } from "../../../tools/lib/math";
import { png } from "../../../tools/lib/media";
import { Random } from "../../../tools/lib/random";

const OUT = resolve(import.meta.dir, "../assets/venue");
const W = 1024, H = 256;
const TAU = 2 * Math.PI;
/** Red, green and blue from 0 to 1. */
type Color = [number, number, number];
type Paint = (x: number, y: number) => Color;

function save(name: string, paint: Paint): void {
  const pixels = new Uint8Array(W * H * 4);
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      const at = (y * W + x) * 4;
      paint(x, y).forEach((c, i) => (pixels[at + i] = Math.min(255, Math.max(0, roundEven(c * 255)))));
      pixels[at + 3] = 255;
    }
  }
  writeFileSync(join(OUT, `${name}.png`), png(W, H, 4, pixels));
}

const mix = (a: Color, b: Color, k: number) => a.map((p, i) => p + (b[i] - p) * k) as Color;
const steps = (k: number, n: number) => Math.floor(k * n) / n;
/** How far `x` is to the right of `from`, by the shorter way around the picture. */
const across = (x: number, from: number) => wrap(x - from + W / 2, W) - W / 2;

/** A line of hills that meets itself. */
function ridge(seed: number, base: number, height: number, waves: number[]): number[] {
  const r = new Random(seed);
  const parts = waves.map((n, i) => ({ n, offset: r.uniform(0, TAU), size: r.uniform(0.5, 1) / (1 + i * 0.6) }));
  const top = parts.reduce((sum, p) => sum + p.size, 0);
  return Array.from({ length: W }, (_, x) => {
    const wave = parts.reduce((sum, p) => sum + p.size * Math.sin((TAU * p.n * x) / W + p.offset), 0);
    return base - height * ((wave / top) * 0.5 + 0.5);
  });
}

// ---------- meadow

const far = ridge(1, 170, 60, [3, 5, 9]), mid = ridge(2, 195, 45, [4, 7, 11]), near = ridge(3, 222, 30, [5, 9, 17]);
// The clouds share a flat base. Smaller lobes catch the afternoon light.
const clouds = [[75, 83, 48], [214, 37, 32], [330, 102, 34], [482, 73, 55],
  [620, 111, 27], [716, 46, 29], [810, 90, 53], [954, 53, 33]];
const spray = new Random(42);
const lobes = clouds.flatMap(([cx, base, width]) => Array.from({ length: 14 }, (_, i) => {
  const offset = (i / 13 - 0.5) * 2;
  const size = width * (0.12 + 0.28 * (1 - Math.abs(offset))) * spray.uniform(0.65, 1.25);
  return { x: cx + offset * width, y: base - size * spray.uniform(0.24, 0.9), size, base };
}));

save("meadow", (x, y) => {
  const t = TAU * x / W;
  const hedge = 1.1 * Math.cos(147 * t) + Math.sin(89 * t) + 0.8 * Math.cos(277 * t);
  const slope = 0.5 + 0.5 * Math.sin(13 * t + Math.sin(5 * t));
  if (y > near[x] + hedge) return mix([0.12, 0.36, 0.28], [0.26, 0.54, 0.32], slope);
  if (y > mid[x] + hedge * 0.7) {
    const orchard = Math.sin(30 * t + y * 0.09) + Math.sin(11 * t - y * 0.13);
    return mix([0.25, 0.52, 0.41], [0.58, 0.73, 0.40], 0.44 + 0.17 * orchard);
  }
  if (y > far[x] + hedge * 0.38) {
    const deep = Math.min(1, (y - far[x]) / 46);
    return mix([0.46, 0.66, 0.70], [0.71, 0.82, 0.70], 0.56 * deep + 0.44 * slope);
  }
  const sky = mix([0.361, 0.659, 0.929], [0.89, 0.96, 0.95], Math.min(1, Math.max(0, (y - 8) / 152)));
  let cover = 0, light = 0;
  for (const l of lobes) {
    const dx = across(x, l.x) / l.size, dy = (y - l.y) / l.size;
    const alpha = Math.min(1, Math.max(0, Math.min((1 - dx * dx - dy * dy) * 6, (l.base - y) * 0.5)));
    cover = Math.max(cover, alpha);
    light = Math.max(light, alpha * Math.min(1, Math.max(0, 0.65 - 0.65 * dy - 0.32 * dx)));
  }
  return mix(sky, mix([0.8, 0.89, 0.95], [1, 0.99, 0.91], light), cover * 0.94);
});

// ---------- neon

// The order in which numbers are taken from `r`, here and for the peaks, is part of the pictures.
const r = new Random(7);
type House = { x: number; w: number; top: number; hue: number };
/** The house at each x. */
const column: House[] = [];
while (column.length < W) {
  const x = column.length;
  const w = Math.min(r.int(22, 60), W - x);
  const house = { x, w, top: r.int(70, 185), hue: r.random() };
  for (let i = 0; i < w; i++) column.push(house);
}
const lit = Array.from({ length: Math.floor(W / 6) + 1 }, () => Array.from({ length: H / 8 + 1 }, () => r.random()));

save("neon", (x, y) => {
  const { x: hx, w, top, hue } = column[x];
  if (y > top) {
    if (y - top < 2) return mix([0.1, 0.95, 1], [1, 0.2, 0.8], hue);
    const light = lit[Math.floor(x / 6)][Math.floor(y / 8)];
    const pane = x - hx > 3 && x - hx < w - 3 && [1, 2, 3].includes(x % 6) && [2, 3, 4, 5].includes(y % 8);
    return pane && light > 0.62 ? mix([1, 0.82, 0.4], [0.35, 0.9, 1], light * 2.6 - 1.6) : [0.07, 0.05, 0.16];
  }
  const inside = Math.hypot(x - 256, y - 110) < 62;
  if (inside && !(y > 100 && (y - 100) % 14 < (y - 100) / 7)) return mix([1, 0.85, 0.35], [1, 0.2, 0.55], (y - 48) / 124);
  return mix([0.1, 0.05, 0.26], [0.62, 0.16, 0.5], steps(Math.max(0, y / 190), 14));
});

// ---------- frost

const peaks = Array.from({ length: 13 }, () => ({ x: r.int(0, W), top: r.int(60, 130), slope: r.uniform(1.0, 1.7) }));

save("frost", (x, y) => {
  let best: { dx: number; deep: number; i: number } | undefined;
  peaks.forEach((p, i) => {
    const dx = across(x, p.x);
    const jag = 5 * Math.sin(dx * 0.23 + i) + 3 * Math.sin(dx * 0.61 + i * 2);
    if (y > p.top + Math.abs(dx) * p.slope * 0.8 + jag * Math.min(1, Math.abs(dx) / 12)) best = { dx, deep: y - p.top, i };
  });
  if (best) {
    const { dx, deep, i } = best;
    const snow = deep < 46 + 9 * Math.sin(dx * 0.4 + i);
    const c: Color = snow ? (dx < 0 ? [0.96, 0.98, 1] : [0.76, 0.85, 0.95]) : dx < 0 ? [0.5, 0.6, 0.74] : [0.4, 0.5, 0.66];
    return mix(c, [0.8, 0.89, 0.96], Math.min(1, Math.max(0, (y - 120) / 150)));
  }
  const glow = Math.max(0, Math.sin((x / W) * TAU * 2 + Math.sin(y * 0.05) * 0.8)) * Math.max(0, 1 - Math.abs(y - 60) / 50);
  return mix(mix([0.4, 0.58, 0.8], [0.86, 0.93, 0.98], steps(y / 200, 14)), [0.45, 0.95, 0.78], steps(glow, 6) * 0.45);
});
