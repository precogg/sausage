/**
 * Plays every scene of the lab with no window, checks what came of it, and makes filmstrips to look at. Prints JSON, leaves pictures in
 * build/sandbox_nav, and exits with 1 when a check fails.
 *
 *     bun examples/sandbox_nav/tools/proof.ts      # after `blood build packages/cli -o build/sausage`
 *
 * The game is held and goes on by ticks, until what is waited for is there or a number of ticks is over. So it does not matter how fast the
 * machine is.
 */
import { cpSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { ROOT, program } from "../../../tools/lib/run";

const HERE = resolve(import.meta.dir, "..");
const OUT = join(ROOT, "build/sandbox_nav");
const GAME = join(OUT, "game");
const SAUSAGE = join(ROOT, "build", program("sausage"));

type Json = any;
type Check = { ok: boolean; what: string; seen: unknown };
const checks: Check[] = [];
const numbers: Record<string, unknown> = {};
const pictures: Record<string, string> = {};
function check(what: string, ok: boolean, seen: unknown = ""): void {
  checks.push({ ok, what, seen });
  console.error(`${ok ? "ok  " : "FAIL"} ${what}${ok ? "" : `: ${typeof seen === "string" ? seen : JSON.stringify(seen)}`}`);
}

/** Fresh sources, beside what was built of the last ones, so that a second run is quick. */
function copyGame(): void {
  mkdirSync(GAME, { recursive: true });
  for (const name of readdirSync(GAME)) if (name !== ".sausage" && name !== ".blood") rmSync(join(GAME, name), { recursive: true });
  for (const name of readdirSync(HERE)) {
    if (![".sausage", ".blood", "build", "tools", "smoke.png"].includes(name)) cpSync(join(HERE, name), join(GAME, name), { recursive: true });
  }
  const toml = join(GAME, "sausage.toml");
  writeFileSync(toml, readFileSync(toml, "utf8").replace('path = "../.."', `path = ${JSON.stringify(ROOT.replaceAll("\\", "/"))}`));
}

type Ran = { code: number; out: string; err: string };
async function run(program: string, args: string[]): Promise<Ran> {
  const p = Bun.spawn([program, ...args], { cwd: GAME, stdin: "ignore", stdout: "pipe", stderr: "pipe" });
  const [out, err] = await Promise.all([new Response(p.stdout).text(), new Response(p.stderr).text()]);
  return { code: await p.exited, out, err };
}
const sausage = (...args: string[]): Promise<Ran> => run(SAUSAGE, args);
async function must(...args: string[]): Promise<string> {
  const r = await sausage(...args);
  if (r.code !== 0) throw new Error(`sausage ${args.join(" ")} failed with ${r.code}: ${r.out}${r.err}`);
  return r.out;
}

/** Starts the game, and returns when it runs. */
async function start(): Promise<{ stop(): Promise<number> }> {
  const child = Bun.spawn([SAUSAGE, "dev", "--headless", "--jsonl"], { cwd: GAME, stdin: "ignore", stdout: "pipe", stderr: "pipe" });
  let complaint = "";
  void (async () => { const words = new TextDecoder(); for await (const chunk of child.stderr) complaint = (complaint + words.decode(chunk, { stream: true })).slice(-4000); })();
  const told: string[] = [];
  let [left, started, over] = ["", false, false];
  void (async () => {
    const words = new TextDecoder();
    for await (const chunk of child.stdout) {
      left += words.decode(chunk, { stream: true });
      const lines = left.split("\n");
      left = lines.pop()!;
      for (const l of lines) if (l.trim()) { if (JSON.parse(l).event === "started") started = true; else if (!started) told.push(l.slice(0, 600)); }
    }
    over = true;
  })();
  const until = Date.now() + 180_000;
  while (!started) {
    if (over || Date.now() > until) {
      const how = over ? `it ended with ${await child.exited}${child.signalCode ? ` (${child.signalCode})` : ""}` : "it took longer than 180 s";
      child.kill("SIGINT");
      throw new Error(`the game did not start, ${how}: ${told.join("\n")}\n${complaint}`);
    }
    await Bun.sleep(50);
  }
  return { stop: async () => { child.kill("SIGINT"); return await child.exited; } };
}

const ask = async (...words: string[]): Promise<Json> => JSON.parse(await must("--json", "request", "--hold", ...words)).reply;
/** So many ticks more. */
async function step(ticks: number): Promise<void> { for (let n = ticks; n > 0; n -= 600) await must("request", "--step", String(Math.min(n, 600))); }
/** Until it is so, and what the lab says then. After `most` ticks it says what it is by then, and the check that follows tells. */
async function until(done: (v: Json) => boolean, most: number, by = 60): Promise<Json> {
  let v = await ask("view");
  for (let n = 0; n < most && !done(v); n += by) { await step(by); v = await ask("view"); }
  return v;
}
const all = (v: Json): boolean => v.arrived === v.bodies;

type Shot = [string, string];
async function shoot(name: string, words: string): Promise<Shot> {
  const path = join(OUT, `${name}.png`);
  await must("look", path);
  return [words, path];
}
async function strip(name: string, columns: number, shots: Shot[]): Promise<void> {
  const out = join(OUT, `${name}.png`);
  await must("x", "lab", "film", out, String(columns), ...shots.map(([words, path]) => `${words}=${path}`));
  pictures[name] = out;
}
/** Pictures `by` ticks apart. */
async function series(name: string, n: number, by: number, words: string): Promise<Shot[]> {
  const shots: Shot[] = [];
  for (let i = 0; i < n; i++) { if (i > 0) await step(by); shots.push(await shoot(`${name}_${i}`, `${words}, ${((i * by) / 60).toFixed(2)} s`)); }
  return shots;
}
async function overlays(...on: string[]): Promise<void> { for (const o of ["flower", "corridor", "flow", "links", "mesh", "trails", "all"]) await ask("overlay", o, on.includes(o) ? "on" : "off"); }
/** A scene from its beginning. Everybody stays where they got to. */
async function scene(name: string, seed: number, ...show: string[]): Promise<void> { await ask("scene", name, String(seed), "once"); await overlays(...show); }
const brief = (v: Json): Json => ({ seconds: v.seconds, arrived: v.arrived, bodies: v.bodies, links: v.links, lost: v.lost, overlap: v.overlap, turns_per_s: v.turns_per_s, worst_turns: v.worst_turns, shakes_per_s: v.shakes_per_s, back: v.back, searches: v.searches });

async function play(): Promise<void> {
  const game = await start();
  try {
    // The DVR has to have a past before anything can be asked for.
    const from = Date.now();
    for (;;) {
      const r = await sausage("--json", "request", "--hold", "view");
      if (r.code === 0) break;
      if (Date.now() - from > 60_000) throw new Error(`nobody answers: ${r.out}`);
      await Bun.sleep(100);
    }

    await scene("free", 1, "links", "corridor", "all");
    let shots = [await shoot("floors_0", "Sixteen on all floors, with their ways")];
    await step(150);
    shots.push(await shoot("floors_1", "2.5 s later"));
    let v = await until(all, 2400);
    check("on all floors everybody gets where they want to", all(v) && v.links > 0 && v.lost === 0, v);
    shots.push(await shoot("floors_2", "All have arrived"));
    await overlays("mesh");
    shots.push(await shoot("floors_3", "The polygons they walk on"));
    await strip("floors", 2, shots);

    await scene("door", 1, "corridor", "all");
    shots = [];
    for (let turn = 0; turn < 4; turn++) {
      const at = await until((x) => x.wide.turns > turn || all(x), 600, 10);
      if (at.wide.turns <= turn) break;
      // One tick later they have looked for a way.
      await step(5);
      shots.push(await shoot(`door_${turn}`, `The wide door ${at.wide.shut ? "has shut" : "is open"}, ${((turn + 1) * 2.5).toFixed(1)} s`));
    }
    v = await until(all, 2400);
    check("a door opens and shuts while fourteen are on their way: all find another one, and get there", all(v) && v.wide.turns >= 3 && v.searches > v.bodies, v);
    await strip("door", 2, shots);

    await scene("ladder", 1, "links");
    await until((x) => x.links >= 3, 900, 10);
    await strip("ladder", 3, await series("ladder", 6, 24, "A ladder for one"));
    v = await until(all, 2400);
    check("ten want to use a ladder for one, five from each end: each has a turn", all(v) && v.links === 10 && v.lost === 0, v);

    await scene("vault", 1, "links");
    await until((x) => x.links >= 1, 600, 5);
    await strip("vault", 3, await series("vault", 6, 9, "A wall for three at once"));
    v = await until(all, 1800);
    check("twelve want to cross a wall that three can vault over: ten do or have a nearer way, and two walk around", all(v) && v.links >= 8 && v.links <= 10 && v.lost === 0, v);
    check("and nobody is in anybody, as each has a lane", v.overlap < 0.01, v);

    await scene("swarm", 1, "flow");
    await step(120);
    shots = [await shoot("swarm_0", "A hundred on one FlowField, 2 s")];
    for (const s of [6, 12]) { await step(s === 6 ? 240 : 360); shots.push(await shoot(`swarm_${s}`, `${s} s`)); }
    v = await until(all, 3000);
    shots.push(await shoot("swarm_all", "All have arrived"));
    check("a swarm of a hundred gets to one goal and nobody runs into anybody", all(v) && v.bodies === 100 && v.overlap < 0.02, v);
    await strip("swarm", 2, shots);

    // What is to be judged by eye. First whether they jitter: in the open, at a door for one, and there with bodies that are not so quick.
    await scene("crossing", 1, "trails");
    await step(80);
    await strip("jitter_crossing", 3, await series("crossing", 6, 6, "Crossing"));
    v = await until(all, 1200);
    check("two streams cross in the open", all(v) && v.overlap < 0.01, v);
    numbers.crossing = brief(v);
    for (const lag of [0, 0.15]) {
      await scene("jam", 1, "trails");
      await ask("lag", String(lag));
      await step(300);
      await strip(`jitter_door${lag > 0 ? "_lag" : ""}`, 3, await series(`jam${lag > 0 ? "_lag" : ""}`, 6, 6, lag > 0 ? "0.15 s behind" : "A door for one"));
      v = await until(all, 3000);
      check(`ten on each side of a door for one get through${lag > 0 ? ", also when they follow 0.15 s behind" : ""}`, all(v) && v.overlap < (lag > 0 ? 0.25 : 0.02), v);
      numbers[lag > 0 ? "door_for_one_lag" : "door_for_one"] = brief(v);
    }

    // The step back of a jam. Few seeds jam, and which ones do hangs on the ground's polygons: when this
    // fails after a change of the ground, look for another with `sweep jam 1 first=SEED lag=0.15`.
    await scene("jam", 8, "links", "trails");
    v = await until((x) => x.back_now > 0 || all(x), 3000, 10);
    check("a jam is found, and all but one step back", v.back_now > 0, v);
    await strip("step_back", 3, await series("step_back", 9, 8, "One goes, the others step back"));
    v = await until(all, 3000);
    check("and then all get through", all(v), v);
    await ask("lag", "0");

    // Somebody who never moves.
    await scene("stander", 1, "corridor", "all");
    shots = await series("stander", 6, 60, "Somebody stands in the narrow door");
    v = await until(all, 1800);
    check("somebody stands in a doorway and never moves: all take the other door", all(v) && v.held.length === 1 && v.overlap < 0.01, v);
    await strip("stander", 3, shots);
    await scene("shut", 15, "links", "trails");
    await step(480);
    shots = await series("shut", 5, 60, "And there is no other door");
    v = await ask("view");
    check("without another door they wait", v.arrived === 0 && v.held.length === 1, v);
    numbers.behind_a_stander = brief(v);
    await ask("player", "0", "-9");
    await step(120);
    shots.push(await shoot("shut_go", "Gone: 2 s later"));
    v = await until(all, 2400);
    check("and all get through as soon as the way is free", all(v), v);
    await strip("stander_shut", 3, shots);

    // A player goes right through a stream, and everybody else does all the work of it.
    await scene("circle", 1, "trails");
    await ask("player", "0", "33");
    await ask("stick", "0", "-1");
    await step(60);
    shots = await series("player", 6, 20, "A player walks through a circle");
    await ask("stick", "0", "0");
    v = await until(all, 1800);
    check("a player walks through a crowd, and nobody touches them", all(v) && v.player.z < 28 && v.overlap < 0.05, v);
    numbers.player = brief(v);
    await strip("player", 3, shots);

    // The overlays, from near.
    await scene("vault", 2, "flower", "corridor", "links");
    await ask("follow", "9");
    await step(100);
    shots = [await shoot("overlay_house", "Flower, corridor and links of one body")];
    await scene("crossing", 2, "flower", "all");
    await ask("look", "0", "24", "10");
    await step(80);
    shots.push(await shoot("overlay_all", "The flowers of all"));
    await strip("overlays", 2, shots);
    const one = await ask("body", "3");
    check("a body can be asked what it does and why", typeof one.text === "string" && one.intent.trace !== undefined && one.way !== undefined, one);

    // A take of everything at once: doors that switch, links with lines, and everybody goes on for ever.
    await ask("scene", "free", "3");
    await ask("door", "wide", "150");
    await ask("door", "narrow", "200");
    await ask("player", "3", "9");
    await ask("stick", "-0.6", "-0.8");
    await step(300);
    await must("dvr", "export", "--last", "4", "--name", "walk");
    const again = await sausage("loop", "run", ".sausage/dev/takes/walk");
    check("a take plays again to the same state", again.code === 0, again.out + again.err);
    const line = await sausage("dvr", "timeline", "--actor", "5", "--at", String((await ask("view")).tick));
    check("the timeline knows what a body decided", line.code === 0, line.out + line.err);
  } finally {
    await game.stop();
  }
}

/** Many seeds, side by side. What is said here holds for each of them. */
async function sweeps(): Promise<void> {
  const lab = join(GAME, ".sausage/dev/bin/dev", program("lab"));
  const runs: [string, string, number, ...string[]][] = [
    ["free", "free", 20], ["door", "door", 20], ["ladder", "ladder", 8], ["vault", "vault", 20], ["crossing", "crossing", 20], ["circle", "circle", 10], ["swarm", "swarm", 2], ["swarm_lag", "swarm", 2, "lag=0.15"],
    ["jam", "jam", 12], ["jam_lag", "jam", 12, "lag=0.15"], ["stander", "stander", 20], ["vault_lag", "vault", 20, "lag=0.15"], ["both_doors_45", "door", 8, "doors=45"], ["both_doors_60", "door", 8, "doors=60"], ["both_doors_90", "door", 8, "doors=90"], ["both_doors_150", "door", 8, "doors=150"], ["both_doors_90_then_open", "door", 8, "doors=90", "open_after=30"],
  ];
  // Four at a time: others work on this machine too.
  const told: Json[] = [];
  let next = 0;
  await Promise.all([0, 1, 2, 3].map(async () => {
    while (next < runs.length) {
      const [name, scene, n, ...more] = runs[next++];
      const r = await run(lab, ["sweep", scene, String(n), "first=100", "seconds=90", ...more]);
      told.push([name, r.code === 0 ? JSON.parse(r.out) : { late: [r.err], wrong: [] }]);
    }
  }));
  const bad = told.filter(([, t]) => t.late.length > 0 || t.wrong.length > 0);
  check("from other seeds everybody arrives in every scene", bad.length === 0, bad);
  numbers.sweeps = Object.fromEntries(runs.map(([name]) => told.find(([n]) => n === name)));
}

async function ship(): Promise<void> {
  await must("build");
  const r = await run(join(GAME, "build", program("sandbox_nav")), ["--smoke", "60"]);
  const report = r.code === 0 ? JSON.parse(r.out) : {};
  check("the program that ships plays the lab", report.ok === true && report.lab.bodies === 16, r.out.slice(0, 600) + r.err.slice(-600));
}

async function main(): Promise<void> {
  if (!existsSync(SAUSAGE)) throw new Error("build it first: blood build packages/cli -o build/sausage");
  const from = performance.now();
  copyGame();
  rmSync(join(GAME, ".sausage/dev/takes"), { recursive: true, force: true });
  await must("sync");
  // This builds the tool, too. Then the sweeps are only a program that runs, and the game plays beside them.
  await must("x", "lab", "sweep", "crossing", "1");
  await Promise.all([play(), sweeps()]);
  const walk = await sausage("test", "--max-allocs", "0", "--take", ".sausage/dev/takes/walk", "--warmup", "10");
  check("the example's tests pass, and a tick of the take takes no heap", walk.code === 0, walk.out.slice(-1500) + walk.err.slice(-1500));
  await ship();
  numbers.seconds = Math.round((performance.now() - from) / 1000);
}

try { await main(); } catch (e) { check("the proof runs to its end", false, (e as Error).message); }
const ok = checks.every((c) => c.ok);
console.log(JSON.stringify({ ok, passed: checks.filter((c) => c.ok).length, failed: checks.filter((c) => !c.ok).length, numbers, pictures, checks }, null, 1));
process.exit(ok ? 0 : 1);
