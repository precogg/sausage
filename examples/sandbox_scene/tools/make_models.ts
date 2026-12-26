#!/usr/bin/env bun
/**
 * Make the lab's models and pictures, which a person would make in Blender: a kit of parts (kit.glb), a watcher with a
 * skeleton, two clips and two sockets (watcher.glb), floor boards, and what hangs and rings in the yard by day and at dusk (yard/).
 * The files are committed; run this to change them:
 *
 *     bun examples/sandbox_scene/tools/make_models.ts
 */
import { mkdirSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { png, wav } from "../../../tools/lib/media";
import { Random } from "../../../tools/lib/random";

const ASSETS = resolve(import.meta.dir, "../assets");
type V = [number, number, number];
type Quat = [number, number, number, number];

/** One vertex for each corner of each face, so that edges are sharp. `joint` is the one that moves it. */
class Shape {
  pos: number[] = []; normal: number[] = []; uv: number[] = []; color: number[] = []; glow: number[] = []; joint: number[] = [];

  face(corners: V[], color: string, { glow = 0, joint = 0, uv = false } = {}): this {
    const [a, b, c] = corners;
    const [p, q] = [b.map((x, i) => x - a[i]), c.map((x, i) => x - a[i])];
    const n = [p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]];
    const long = Math.hypot(...n);
    const paint = [1, 3, 5].map((i) => (parseInt(color.slice(i, i + 2), 16) / 255) ** 2.2);
    const at = [[0, 0], [0, 1], [1, 1], [1, 0]];
    for (let k = 1; k + 1 < corners.length; k++) {
      for (const i of [0, k, k + 1]) {
        this.pos.push(...corners[i]);
        this.normal.push(...n.map((x) => x / long));
        this.uv.push(...(uv ? at[i] : [0, 0]));
        this.color.push(...paint);
        this.glow.push(glow);
        this.joint.push(joint, 0, 0, 0);
      }
    }
    return this;
  }
  /** `size` is whole, and `at` the middle of its bottom. */
  box(at: V, size: V, color: string, how: { glow?: number; joint?: number; uv?: boolean } = {}): this {
    const [x, y, z] = [size[0] / 2, size[1], size[2] / 2];
    const p = (i: number, j: number, k: number): V => [at[0] + i * x, at[1] + j * y, at[2] + k * z];
    this.face([p(-1, 1, -1), p(-1, 1, 1), p(1, 1, 1), p(1, 1, -1)], color, how);
    this.face([p(-1, 0, 1), p(-1, 0, -1), p(1, 0, -1), p(1, 0, 1)], color, { ...how, uv: false });
    this.face([p(-1, 0, 1), p(1, 0, 1), p(1, 1, 1), p(-1, 1, 1)], color, { ...how, uv: false });
    this.face([p(1, 0, -1), p(-1, 0, -1), p(-1, 1, -1), p(1, 1, -1)], color, { ...how, uv: false });
    this.face([p(1, 0, 1), p(1, 0, -1), p(1, 1, -1), p(1, 1, 1)], color, { ...how, uv: false });
    return this.face([p(-1, 0, -1), p(-1, 0, 1), p(-1, 1, 1), p(-1, 1, -1)], color, { ...how, uv: false });
  }
  /** Rings of `sides` corners, from the lowest up: each a height and a radius. */
  turned(at: V, rings: [number, number][], sides: number, color: string, glow = 0): this {
    const p = ([y, r]: [number, number], k: number): V => [at[0] + Math.sin((k / sides) * 2 * Math.PI) * r, at[1] + y, at[2] + Math.cos((k / sides) * 2 * Math.PI) * r];
    for (let i = 0; i + 1 < rings.length; i++) {
      for (let k = 0; k < sides; k++) {
        const [a, b] = [rings[i], rings[i + 1]];
        const corners = [p(a, k), p(a, k + 1), p(b, k + 1), p(b, k)];
        if (a[1] === 0) this.face([corners[0], corners[2], corners[3]], color, { glow });
        else if (b[1] === 0) this.face([corners[0], corners[1], corners[2]], color, { glow });
        else this.face(corners, color, { glow });
      }
    }
    const [low, high] = [rings[0], rings[rings.length - 1]];
    const round = Array.from({ length: sides }, (_, k) => k);
    if (low[1] > 0) this.face(round.map((k) => p(low, sides - k)), color, { glow });
    if (high[1] > 0) this.face(round.map((k) => p(high, k)), color, { glow });
    return this;
  }
}

/** The numbers of a glTF file. */
class Gltf {
  private bin: Buffer[] = []; private size = 0; private views: object[] = []; private accessors: object[] = [];

  add(type: string, numbers: number[], kind: "f32" | "u8" = "f32", bounds = false): number {
    const width = { SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16 }[type]!;
    const data = Buffer.from(kind === "f32" ? new Float32Array(numbers).buffer : new Uint8Array(numbers).buffer);
    this.views.push({ buffer: 0, byteOffset: this.size, byteLength: data.length });
    const pick = (f: (...x: number[]) => number) => Array.from({ length: width }, (_, i) => f(...numbers.filter((_, k) => k % width === i).map(Math.fround)));
    this.accessors.push({ bufferView: this.views.length - 1, componentType: kind === "f32" ? 5126 : 5121, count: numbers.length / width, type, ...(bounds && { min: pick(Math.min), max: pick(Math.max) }) });
    const pad = Buffer.alloc((4 - (data.length % 4)) % 4);
    this.bin.push(data, pad);
    this.size += data.length + pad.length;
    return this.accessors.length - 1;
  }
  mesh(name: string, s: Shape, skinned = false): object {
    const attributes: Record<string, number> = { POSITION: this.add("VEC3", s.pos, "f32", true), NORMAL: this.add("VEC3", s.normal), TEXCOORD_0: this.add("VEC2", s.uv), COLOR_0: this.add("VEC3", s.color) };
    if (s.glow.some((g) => g > 0)) attributes._GLOW = this.add("SCALAR", s.glow);
    if (skinned) {
      attributes.JOINTS_0 = this.add("VEC4", s.joint, "u8");
      attributes.WEIGHTS_0 = this.add("VEC4", s.joint.map((_, i) => (i % 4 === 0 ? 1 : 0)));
    }
    return { name, primitives: [{ attributes, material: 0 }] };
  }
  write(name: string, body: object) {
    const json = Buffer.from(JSON.stringify({
      asset: { version: "2.0", generator: "tools/make_models.ts" }, ...body, materials: [{ name: "paint" }], accessors: this.accessors, bufferViews: this.views, buffers: [{ byteLength: this.size }],
    }));
    const text = Buffer.concat([json, Buffer.alloc((4 - (json.length % 4)) % 4, " ")]);
    const word = (...x: number[]) => Buffer.from(new Uint32Array(x).buffer);
    writeFileSync(join(ASSETS, name), Buffer.concat([word(0x46546c67, 2, 28 + text.length + this.size, text.length, 0x4e4f534a), text, word(this.size, 0x004e4942), ...this.bin]));
    console.log(`${name}: ${28 + text.length + this.size} bytes`);
  }
}

// -------- the kit: each part has its origin in the middle of its bottom --------

const [WOOD, DARK, IRON, PLASTER] = ["#e8d8c0", "#a08c74", "#6d7178", "#ffffff"];

function crate(planks: number): Shape {
  const s = new Shape().box([0, 0.04, 0], [0.9, 0.86, 0.9], DARK);
  for (const x of [-0.45, 0.45]) for (const z of [-0.45, 0.45]) s.box([x, 0, z], [0.1, 1, 0.1], WOOD);
  for (const side of [-0.46, 0.46]) {
    for (let k = 0; k < planks; k++) s.box([0, 0.06 + k * 0.32, side], [0.8, 0.24, 0.06], WOOD).box([side, 0.06 + k * 0.32, 0], [0.06, 0.24, 0.8], WOOD);
  }
  return s;
}
function broken(): Shape {
  const s = new Shape().box([0, 0, 0], [0.96, 0.1, 0.96], DARK);
  s.box([-0.45, 0, -0.45], [0.1, 0.8, 0.1], WOOD).box([0.45, 0, 0.45], [0.1, 0.35, 0.1], WOOD).box([0.45, 0, -0.45], [0.1, 0.55, 0.1], WOOD).box([-0.45, 0, 0.45], [0.1, 0.25, 0.1], WOOD);
  return s.box([0, 0.1, -0.46], [0.8, 0.24, 0.06], WOOD).box([-0.46, 0.1, 0.1], [0.06, 0.2, 0.6], WOOD).box([0.1, 0.1, 0.1], [0.7, 0.05, 0.2], WOOD).box([-0.2, 0.15, 0.05], [0.16, 0.05, 0.7], WOOD);
}
const wedge = (): Shape => {
  const p = (x: number, y: number, z: number): V => [x, y, z];
  const [a, b, c, d, e, f] = [p(-1, 0, 1), p(1, 0, 1), p(1, 0, -1), p(-1, 0, -1), p(1, 0.5, -1), p(-1, 0.5, -1)];
  return new Shape().face([a, b, e, f], WOOD).face([d, f, e, c], DARK).face([b, c, e], DARK).face([a, f, d], DARK).face([a, d, c, b], DARK);
};
const KIT: [string, Shape][] = [
  ["Floor", new Shape().box([0, -0.1, 0], [2, 0.1, 2], PLASTER, { uv: true })],
  ["Wall", new Shape().box([0, 0, 0], [2, 2.4, 0.2], PLASTER).box([0, 0, 0], [2, 0.16, 0.26], DARK)],
  ["Curb", new Shape().box([0, 0, 0], [2, 0.3, 0.2], PLASTER)],
  ["Doorway", new Shape().box([-0.8, 0, 0], [0.4, 2.4, 0.24], PLASTER).box([0.8, 0, 0], [0.4, 2.4, 0.24], PLASTER).box([0, 2, 0], [1.2, 0.4, 0.24], DARK)],
  ["Leaf", new Shape().box([0, 0, 0], [1.2, 2, 0.08], WOOD).box([0, 1.2, 0], [0.9, 0.6, 0.1], DARK).box([0, 0.25, 0], [0.9, 0.7, 0.1], DARK).box([0.48, 0.95, 0], [0.06, 0.12, 0.2], IRON)],
  ["Crate", crate(3)],
  ["CrateBroken", broken()],
  ["Lid", new Shape().box([0, 0, 0], [1.06, 0.07, 1.06], WOOD).box([0, 0.07, 0], [0.3, 0.05, 0.08], IRON)],
  ["Barrel", new Shape().turned([0, 0, 0], [[0, 0.3], [0.2, 0.36], [0.22, 0.36], [0.45, 0.39], [0.68, 0.36], [0.7, 0.36], [0.9, 0.3]], 12, WOOD).turned([0, 0.18, 0], [[0, 0.375], [0.05, 0.38]], 12, IRON).turned([0, 0.67, 0], [[0, 0.38], [0.05, 0.375]], 12, IRON)],
  ["Ball", new Shape().turned([0, 0, 0], Array.from({ length: 9 }, (_, k): [number, number] => [0.3 - 0.3 * Math.cos((k / 8) * Math.PI), k % 8 ? 0.3 * Math.sin((k / 8) * Math.PI) : 0]), 14, PLASTER)],
  ["Lamp", new Shape().turned([0, 0, 0], [[0, 0.22], [0.08, 0.18], [0.1, 0.04], [1.5, 0.04], [1.55, 0.14], [1.6, 0.14]], 10, IRON)],
  ["Flame", new Shape().turned([0, 0, 0], [[0, 0], [0.09, 0.08], [0.24, 0]], 6, "#ffe9a8", 1)],
  ["Lantern", new Shape().turned([0, -0.34, 0], [[0, 0.1], [0.04, 0.1]], 8, IRON).turned([0, -0.12, 0], [[0, 0.11], [0.08, 0.03]], 8, IRON).turned([0, -0.04, 0], [[0, 0.012], [0.05, 0.012]], 6, IRON)
    .box([0.08, -0.3, 0], [0.015, 0.18, 0.015], IRON).box([-0.08, -0.3, 0], [0.015, 0.18, 0.015], IRON).box([0, -0.3, 0.08], [0.015, 0.18, 0.015], IRON).box([0, -0.3, -0.08], [0.015, 0.18, 0.015], IRON)],
  ["Mug", new Shape().turned([0, 0, 0], [[0, 0.07], [0.16, 0.08]], 10, PLASTER).box([0.1, 0.03, 0], [0.05, 0.1, 0.025], PLASTER)],
  ["Keys", new Shape().turned([0, -0.06, 0], [[0, 0.05], [0.015, 0.05]], 8, IRON).box([0, -0.2, 0.03], [0.03, 0.15, 0.01], IRON).box([0, -0.18, -0.02], [0.03, 0.13, 0.01], WOOD)],
  ["Ramp", wedge()],
  ["Pad", new Shape().box([0, 0, 0], [1.6, 0.03, 1.6], IRON).box([0, 0.03, 0], [1.3, 0.02, 1.3], PLASTER)],
];
const kit = new Gltf();
const meshes = KIT.map(([name, s]) => kit.mesh(name, s));
kit.write("kit.glb", { scene: 0, scenes: [{ nodes: KIT.map((_, i) => i) }], nodes: KIT.map(([name], i) => ({ name, mesh: i })), meshes });

// -------- the watcher --------

/** Where each joint is while it stands with its arms down, facing +z, so that its left is +x. */
const JOINTS: [string, string, V][] = [
  ["hips", "", [0, 0.86, 0]], ["spine", "hips", [0, 1.0, 0]], ["head", "spine", [0, 1.42, 0]],
  ["arm_l", "spine", [0.24, 1.34, 0]], ["fore_l", "arm_l", [0.24, 1.08, 0]], ["hand_l", "fore_l", [0.24, 0.84, 0]],
  ["arm_r", "spine", [-0.24, 1.34, 0]], ["fore_r", "arm_r", [-0.24, 1.08, 0]], ["hand_r", "fore_r", [-0.24, 0.84, 0]],
  ["leg_l", "hips", [0.1, 0.84, 0]], ["shin_l", "leg_l", [0.1, 0.44, 0]], ["leg_r", "hips", [-0.1, 0.84, 0]], ["shin_r", "leg_r", [-0.1, 0.44, 0]],
];
const index = (name: string) => JOINTS.findIndex(([n]) => n === name);
const [COAT, SKIN, BOOTS] = ["#3f6f8f", "#f0c49c", "#4a3a30"];
const body = new Shape();
const limb = (joint: string, at: V, size: V, color: string) => body.box(at, size, color, { joint: index(joint) });
limb("hips", [0, 0.78, 0], [0.32, 0.22, 0.22], BOOTS);
limb("spine", [0, 0.98, 0], [0.38, 0.42, 0.24], COAT);
limb("head", [0, 1.44, 0], [0.24, 0.24, 0.24], SKIN);
limb("head", [0, 1.62, 0], [0.34, 0.05, 0.36], BOOTS);
limb("head", [0, 1.66, 0], [0.24, 0.12, 0.24], BOOTS);
limb("head", [0, 1.53, 0.13], [0.05, 0.06, 0.05], SKIN);
for (const [side, x] of [["l", 0.24], ["r", -0.24]] as const) {
  limb(`arm_${side}`, [x, 1.08, 0], [0.11, 0.3, 0.13], COAT);
  limb(`fore_${side}`, [x, 0.86, 0], [0.1, 0.24, 0.11], COAT);
  limb(`hand_${side}`, [x, 0.76, 0], [0.09, 0.1, 0.09], SKIN);
  limb(`leg_${side}`, [x / 2.4, 0.44, 0], [0.15, 0.4, 0.17], BOOTS);
  limb(`shin_${side}`, [x / 2.4, 0, 0.02], [0.14, 0.44, 0.18], BOOTS);
}
const about_x = (degrees: number): Quat => [Math.sin((degrees * Math.PI) / 360), 0, 0, Math.cos((degrees * Math.PI) / 360)];
/** The right arm holds something up in front, whatever the rest does. */
const HOLD = { arm_r: -30, fore_r: -60 };
type Clip = { name: string; seconds: number; bend: (turn: number) => Record<string, number>; rise: (turn: number) => number };
const CLIPS: Clip[] = [
  { name: "idle", seconds: 2, bend: (t) => ({ spine: 1.5 * Math.sin(t), arm_l: 3 * Math.sin(t), ...HOLD }), rise: (t) => 0.006 * Math.sin(t) },
  {
    name: "walk", seconds: 0.8, rise: (t) => 0.025 * Math.cos(2 * t),
    bend: (t) => ({
      spine: 4, arm_l: -28 * Math.sin(t), fore_l: -18, arm_r: HOLD.arm_r + 7 * Math.sin(t), fore_r: HOLD.fore_r,
      leg_l: 30 * Math.sin(t), leg_r: -30 * Math.sin(t), shin_l: 22 + 22 * Math.sin(t + 1.9), shin_r: 22 - 22 * Math.sin(t + 1.9),
    }),
  },
];
const man = new Gltf();
const from = (at: V, name: string): V => (name ? (at.map((x, i) => x - JOINTS[index(name)][2][i]) as V) : at);
const nodes: Record<string, unknown>[] = JOINTS.map(([name, parent, at], i) => ({ name, translation: from(at, parent), children: JOINTS.flatMap(([, p], k) => (p === name ? [k] : [])) }));
// Empties: a grip that stays upright while the hand points forward, and a hook on the belt.
for (const [name, joint, at, turn] of [["grip", "hand_r", [0, -0.06, 0], 90], ["belt", "hips", [0.17, 0.06, 0.05], 0]] as const) {
  (nodes[index(joint)].children as number[]).push(nodes.length);
  nodes.push({ name, translation: at, rotation: about_x(turn) });
}
for (const n of nodes) if (!(n.children as number[] | undefined)?.length) delete n.children;
const mesh = man.mesh("Watcher", body, true);
nodes.push({ name: "Watcher", mesh: 0, skin: 0 });
const inverse = man.add("MAT4", JOINTS.flatMap(([, , at]) => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -at[0], -at[1], -at[2], 1]));
const animations = CLIPS.map((c) => {
  const steps = Math.round(c.seconds * 24);
  const turns = Array.from({ length: steps + 1 }, (_, k) => (k / steps) * 2 * Math.PI);
  const input = man.add("SCALAR", turns.map((_, k) => k / 24), "f32", true);
  const samplers = [{ input, output: man.add("VEC3", turns.flatMap((t) => [0, 0.86 + c.rise(t), 0])) }];
  const channels: object[] = [{ sampler: 0, target: { node: 0, path: "translation" } }];
  for (const joint of Object.keys(c.bend(0))) {
    channels.push({ sampler: samplers.length, target: { node: index(joint), path: "rotation" } });
    samplers.push({ input, output: man.add("VEC4", turns.flatMap((t) => about_x(c.bend(t)[joint]))) });
  }
  return { name: c.name, samplers, channels };
});
man.write("watcher.glb", { scene: 0, scenes: [{ nodes: [0, nodes.length - 1] }], nodes, meshes: [mesh], skins: [{ joints: JOINTS.map((_, i) => i), inverseBindMatrices: inverse }], animations });

// -------- floor boards --------

const SIDE = 128;
const dice = new Random(7);
const boards = Array.from({ length: 4 }, () => dice.uniform(0.82, 1));
const pixels = new Uint8Array(SIDE * SIDE * 3);
for (let y = 0; y < SIDE; y++) {
  const grain = dice.uniform(0.97, 1.03);
  for (let x = 0; x < SIDE; x++) {
    const row = Math.floor(y / 32);
    const gap = y % 32 < 2 || (x + row * 48) % SIDE < 2;
    const k = (gap ? 0.55 : boards[row]) * grain;
    [196, 164, 128].forEach((c, i) => (pixels[(y * SIDE + x) * 3 + i] = Math.min(255, Math.round(c * k))));
  }
}
writeFileSync(join(ASSETS, "pics/boards.png"), png(SIDE, SIDE, 3, pixels));

// -------- the yard's banners and bells --------

mkdirSync(join(ASSETS, "yard"), { recursive: true });
/** For each hour twelve banners, and a bell with its overtones that rings for half a second. */
for (const [hour, bell, back, front] of [["day", 660, [236, 226, 200], [196, 72, 48]], ["dusk", 440, [40, 44, 84], [240, 176, 72]]] as const) {
  for (let i = 0; i < 12; i++) {
    const [N, spots] = [64, new Uint8Array(64 * 64 * 3)];
    for (let y = 0; y < N; y++) {
      for (let x = 0; x < N; x++) {
        // A flower with 3 to 14 petals.
        const [dx, dy] = [x - 31.5, y - 31.5];
        const petal = Math.hypot(dx, dy) < 18 + 9 * Math.cos((i + 3) * Math.atan2(dy, dx));
        (petal ? front : back).forEach((c, k) => (spots[(y * N + x) * 3 + k] = c));
      }
    }
    writeFileSync(join(ASSETS, `yard/${hour}_${i}.png`), png(N, N, 3, spots));
  }
  const ring = (t: number) => [1, 2.76, 5.4].reduce((sum, over, k) => sum + Math.sin(2 * Math.PI * bell * over * t) * Math.exp(-t * (6 + 5 * k)) / (k + 1), 0);
  writeFileSync(join(ASSETS, `yard/${hour}.wav`), wav(24000, Array.from({ length: 12000 }, (_, i) => Math.round(9000 * ring(i / 24000)))));
}
