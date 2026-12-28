#!/usr/bin/env bun
/** Make the game's sounds in assets/. They stand in until someone records better ones: any .wav or .ogg by the same name. */
import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { roundEven, wrap } from "../../../tools/lib/math";
import { wav } from "../../../tools/lib/media";
import { Random } from "../../../tools/lib/random";

const OUT = resolve(import.meta.dir, "../assets");
const RATE = 24000;
const TAU = 2 * Math.PI;
const { abs, exp, min, sin, tanh } = Math;
/** A sound: its level at a time in seconds. */
type Sound = (t: number) => number;

function save(name: string, seconds: number, f: Sound, gain = 0.5): void {
  const n = Math.trunc(seconds * RATE);
  const x = Array.from({ length: n }, (_, i) => f(i / RATE));
  const top = x.reduce((most, v) => Math.max(most, abs(v)), 0);
  // The last 5 ms fade, so that nothing clicks.
  writeFileSync(join(OUT, `${name}.wav`), wav(RATE, x.map((v, i) => roundEven((v / top) * gain * 32767 * min(1, (n - i) / 120)))));
}

/** Noise without what is above about `cut` Hz. */
function noise(cut: number, seed: number): Sound {
  const r = new Random(seed);
  const k = 1 - exp((-TAU * cut) / RATE);
  let a = 0, b = 0;
  return () => {
    a += (r.uniform(-1, 1) - a) * k;
    b += (a - b) * k;
    return b;
  };
}

/** A sine that goes from a to b Hz. */
const slide = (a: number, b: number, t: number, length: number) => sin(TAU * (a * t + ((b - a) * t * t) / (2 * length)));

const thud = noise(500, 2), air = noise(1800, 3);
save("jump", 0.18, (t) => slide(260, 720, t, 0.18) * (1 - t / 0.18), 0.3);
save("kick", 0.3, (t) => (slide(190, 60, t, 0.3) + thud(t) * 3 * exp(-t * 60)) * exp(-t * 14), 0.7);
save("bonk", 0.45, (t) => (slide(520, 130, t, 0.45) + 0.4 * slide(1240, 310, t, 0.45)) * exp(-t * 9) + thud(t) * 2 * exp(-t * 40), 0.6);
save("coin", 0.22, (t) => sin(TAU * (t < 0.07 ? 988 : 1319) * t) * exp(-t * 10), 0.25);
save("whistle", 0.5, (t) => (sin(TAU * 2300 * t + 9 * sin(TAU * 28 * t)) + air(t)) * min(1, t * 60), 0.25);
save("horn", 1.6, (t) => [174.6, 220, 261.6].reduce((sum, f) => sum + tanh(3 * sin(TAU * f * t)), 0) * min(1, t * 30) * min(1, (1.6 - t) * 3), 0.5);

// ---------- the music of each arena: loops that end where they begin

type Part = (t: number, whole: number) => number;

/** f(t since `at`), and nothing before or long after. It wraps around the end of the loop. */
const hit = (at: number, length: number, f: Sound): Part => (t, whole) => {
  const since = wrap(t - at, whole);
  return since < length ? f(since) : 0;
};

function song(name: string, whole: number, parts: Part[], gain = 0.4): void {
  save(name, whole, (t) => parts.reduce((sum, p) => sum + p(t, whole), 0), gain);
}

const kick = (at: number, v = 1) =>
  hit(at, 0.35, (t) => v * sin(TAU * (46 * t + (14 * (1 - exp(-t * 26))) / 2.6)) * exp(-t * 11) * 1.3);

function clap(at: number, v = 1): Part {
  const n = new Random(at * 1000 + 5);
  return hit(at, 0.25, (t) => v * n.uniform(-1, 1) * (exp(-t * 24) + (t > 0.013 ? 0.7 * exp(-(t - 0.013) * 60) : 0)) * 0.6);
}

function hat(at: number, v = 0.2): Part {
  const n = new Random(at * 1000 + 9);
  return hit(at, 0.06, (t) => v * n.uniform(-1, 1) * exp(-t * 90));
}

const WAVES = {
  square: (x: number) => tanh(2.5 * sin(TAU * x)),
  sine: (x: number) => sin(TAU * x) + 0.25 * sin(TAU * 2.756 * x),
  saw: (x: number) => 2 * (x % 1) - 1,
};
const tone = (at: number, length: number, f: number, v: number, wave: keyof typeof WAVES = "square") =>
  hit(at, length, (t) => v * WAVES[wave](f * t) * min(1, t * 200) * exp((-t * 3.2) / length) * min(1, (length - t) * 60));

const NOTES = "C C# D D# E F F# G G# A A# B".split(" ");
const pitch = (name: string, octave: number) => 440 * 2 ** ((NOTES.indexOf(name) - 9) / 12) * 2 ** (octave - 4);
const count = (n: number) => Array.from({ length: n }, (_, i) => i);

{
  // Stomp, stomp, clap, and a bass that goes for a walk.
  const b = 60 / 112;
  song("venue/meadow", 8 * b, [
    ...[0, 4].flatMap((bar) => [
      kick(bar * b), kick((bar + 0.5) * b, 0.8), clap((bar + 1) * b), kick((bar + 2) * b), kick((bar + 2.5) * b, 0.8), clap((bar + 3) * b),
    ]),
    ..."CCGGAAFG".split("").map((n, i) => tone(i * b, b * 0.8, pitch(n, 2), 0.33)),
    ..."EGDBCEAB".split("").map((n, i) => tone((i + 0.5) * b, b * 0.4, pitch(n, 4), 0.12)),
  ]);
}
{
  // Four to the floor, and an arpeggio over it.
  const b = 60 / 126;
  song("venue/neon", 8 * b, [
    ...count(8).map((i) => kick(i * b)),
    ...[1, 3, 5, 7].map((i) => clap(i * b, 0.7)),
    ...count(8).map((i) => hat((i + 0.5) * b)),
    ...count(32).map((i) => tone((i * b) / 4, b * 0.3, pitch((i < 16 ? "ACEA" : "FACF")[i % 4], i % 4 === 3 ? 5 : 4), 0.13, "saw")),
    ...count(8).map((i) => tone((i + 0.5) * b, b * 0.45, pitch(i < 4 ? "A" : "F", 2), 0.4, "saw")),
  ]);
}
{
  // Half as fast, with bells.
  const b = 60 / 92;
  song("venue/frost", 8 * b, [
    kick(0), kick(2.5 * b, 0.8), clap(2 * b, 0.8), kick(4 * b), kick(5.5 * b, 0.7), clap(6 * b, 0.8), hat(1 * b), hat(3 * b), hat(5 * b), hat(7 * b),
    ..."EBGDECBG".split("").map((n, i) => tone(i * b, b * 1.9, pitch(n, 5), 0.2, "sine")),
    ...([[0, "E"], [2, "E"], [4, "C"], [6, "D"]] as const).map(([i, n]) => tone(i * b, b * 1.8, pitch(n, 2), 0.3)),
  ]);
}
