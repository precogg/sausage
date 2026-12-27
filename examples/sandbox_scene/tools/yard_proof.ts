/**
 * Plays the yard in `sausage dev` with no window, where a scene, searches, ground and files all come in steps (ADR 0100), and checks that
 * its state is the same however it comes to a tick: live, in a loop, under new code, after going back on the timeline, and in a take with
 * no window. Prints JSON, leaves a picture in build/sandbox_scene_yard, and exits with 1 when a check fails.
 *
 *     bun examples/sandbox_scene/tools/yard_proof.ts      # after `blood build packages/cli -o build/sausage`
 */
import { existsSync, readFileSync, renameSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ROOT } from "../../../tools/lib/run";
import { Copy, Dev, type Json, check, numbers, pictures, prove } from "./play";

const OUT = join(ROOT, "build/sandbox_scene_yard");
const game = new Copy(join(OUT, "game"));
const yard = async (...words: string[]): Promise<Json> => (await game.ask("yard", ...words)).reply;
/** A key of the window of `sausage dev`, in the way that dev_proof presses one. */
async function key(name: string): Promise<void> {
  const file = join(game.dir, ".sausage/dev/loop");
  writeFileSync(`${file}.proof`, JSON.stringify({ id: "yard-key", cmd: "key", message: name, anyway: true }));
  renameSync(`${file}.proof`, file);
  for (let i = 0; existsSync(file); i++) {
    if (i > 200) throw new Error(`nobody took the key ${name}`);
    await Bun.sleep(20);
  }
}
/** Three passes of a loop, each compared with the first time by all of its state. */
async function passes(dev: Dev): Promise<Json[]> { return [await dev.wait("looped"), await dev.wait("looped"), await dev.wait("looped")]; }
const same = (all: Json[]): boolean => all.every((e) => e.same === true && e.tape.ticks >= 80);

async function play(): Promise<void> {
  const dev = new Dev(game);
  try {
    await dev.wait("started");
    await game.must("perf", "enable", "all");
    const often = await game.sausage("--json", "request", "yard", "3");
    check("a yard that is laid out too often is refused, with what would do", often.code !== 0 && (often.out + often.err).includes("yard.too_often"), often.out + often.err);
    await yard("40");
    await Bun.sleep(3000);
    const v = await yard();
    check("a scene, searches and ground come while it is played", v.things === 224 && v.bodies === 224 && v.walkers === 200 && v.laid >= 3 && v.ways > 40 && v.made > 10 && v.fault === "", v);
    Object.assign(numbers, { laid: v.laid, ways: v.ways, pieces: v.made });

    await game.must("loop", "record");
    await dev.wait("loop");
    await Bun.sleep(1700);
    dev.forget();
    await game.must("loop", "play");
    const first = await passes(dev);
    check("each pass of a loop ends in the state it had live", same(first), first.map((e) => [e.same, e.tape.ticks]));
    numbers.loop_ticks = first[0].tape.ticks;
    // New code gets a new show, so all files come again, in other ticks than before.
    game.change("game/src/yard_show.blood", (t) => `${t}\n`);
    const r = (await dev.wait("reloaded")).report;
    await dev.wait("looped");
    const under = await passes(dev);
    check("and so it does under new code, which loads all files anew", r.ok && same(under), [r, under.map((e) => e.same)]);
    await game.must("loop", "stop");
    await dev.wait("loop");

    // The timeline, there and back. What was played with it in the middle is a take, which plays its ticks from a checkpoint.
    await key("F8");
    await Bun.sleep(400);
    await key("F8");
    await Bun.sleep(3500);
    const later = await yard();
    check("it goes on after the timeline", later.laid > 3 && later.fault === "", later);
    pictures.yard = join(OUT, "yard.png");
    await game.must("look", pictures.yard);
    await game.must("dvr", "export", "--last", "3", "--name", "yard");
  } finally { await dev.stop(); }
}

await prove(async () => {
  await play();
  const run = await game.sausage("--json", "loop", "run", ".sausage/dev/takes/yard");
  const told = JSON.parse(run.out);
  // A state as large as this one is kept after every tick while there is room, and then after every sixth, up to the last.
  check("a take comes to the same state, with no window and no GPU", run.code === 0 && told.ok === true && told.diff.same === true && told.diff.compared >= told.ticks / 6 && told.ticks > 150, run.out + run.err);
  Object.assign(numbers, { take_ticks: told.ticks, compared: told.diff.compared });
  const perf = readFileSync(join(game.dir, ".sausage/dev/takes/yard/perf.jsonl"), "utf8");
  check("what the end of a tick did, and what waits, is in the measurements", ["jobs.scene", "jobs.commit_total"].every((n) => perf.includes(n)), perf.slice(0, 600));
});
