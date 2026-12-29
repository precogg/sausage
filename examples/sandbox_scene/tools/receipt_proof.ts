/**
 * Changes the level the way an agent does while `sausage dev` plays it with no window, and sees each change in the game (ADR 0093):
 * four commands with pictures, programs that change it at once, and changes that the game refuses or stops at. Prints JSON, leaves
 * pictures in build/sandbox_scene_receipt, and exits with 1 when a check fails.
 *
 *     bun examples/sandbox_scene/tools/receipt_proof.ts      # after `blood build packages/cli -o build/sausage`
 */
import { existsSync, readFileSync, rmSync } from "node:fs";
import { join } from "node:path";
import { ROOT, WINDOWS } from "../../../tools/lib/run";
import { Copy, Dev, type Json, check, differs, numbers, pictures, png, prove, replaced } from "./play";

const OUT = join(ROOT, "build/sandbox_scene_receipt");
const HOUSE = "levels/house.scene.toml";
const game = new Copy(join(OUT, "game"));

type Told = { code: number; said: Json; ms: number };
async function edit(...args: string[]): Promise<Told> {
  const from = performance.now();
  const r = await game.sausage("--json", "edit", ...args);
  let said: Json;
  try { said = JSON.parse(r.out); } catch { said = { ok: false, warnings: [], remaining: [{ code: "no_json", message: r.out + r.err }] }; }
  return { code: r.code, said, ms: Math.round(performance.now() - from) };
}
/** The place of a picture. One of an earlier run is taken away, as it must not be taken for the new one. */
function picture(name: string): string {
  const path = join(OUT, `${name}.png`);
  rmSync(path, { force: true });
  pictures[name] = path;
  return path;
}
const revision = async (): Promise<string> => (await edit("query", "house", "--limit", "1")).said.doc_rev;
const codes = (t: Told): string => t.said.warnings.map((w: Json) => w.code).join();
const house = (): string => readFileSync(game.asset(HOUSE), "utf8");
/** `committed cooked applied captured`, as 1 and 0. */
const steps = (t: Told): string => ["committed", "cooked", "applied", "captured"].map((k) => (t.said.receipt?.[k] ? 1 : 0)).join("");
const things = async (): Promise<number> => (await game.ask("count")).reply.things;

/** An agent with four commands. Each answer has what the next command needs, and the picture is of the game that has the change. */
async function agent(): Promise<void> {
  const first = house();
  const before = await things();
  const found = await edit("discover", "house");
  // In front of the house, where no ground is: what is loose begins to fall, and the ramps stay.
  const row = Array.from({ length: 20 }, (_, i) => ({ op: "place", key: `row_${i}`, bp: i % 2 ? "kit/ramp" : "props/crate", at: [(i % 5) * 1.6 - 3.2, 0, 6 + Math.floor(i / 5) * 1.6], turn: i * 10, scale: i % 2 ? 0.5 : 1 }));
  await Bun.write(join(game.dir, "row.json"), JSON.stringify(row));
  const twenty = picture("twenty");
  const batch = await edit("batch", "house", "--file", "row.json", "--base-rev", found.said.doc_rev, "--author", "agent", "--look", twenty, "--frame", "affected");
  const { receipt, data } = batch.said;
  numbers.batch_and_look_ms = batch.ms;
  check("one command places twenty things, and shows them in the running game", batch.code === 0 && steps(batch) === "1111" && receipt.doc_rev === batch.said.doc_rev && receipt.game_problems.length === 0 && receipt.build > 0 && batch.said.warnings.length === 0, batch.said);
  check("all twenty are framed, and the game has them", [...data.framed].sort().join() === row.map((o) => o.key).sort().join() && data.picture === twenty && existsSync(twenty) && (await things()) >= before + 20, [data, before]);
  const { cam } = data;
  const eye = [cam.eye, cam.target].flatMap((p: Json) => [p.x, p.y, p.z]).join(",");
  const view = ["--cam", eye, "--fov", `${cam.fov_deg}`];

  const one = picture("one");
  const moved = await edit("move", "house", "row_7", "--at", "0,1.5,0", "--relative", "--base-rev", batch.said.doc_rev, "--author", "agent", "--look", one, "--frame", "affected");
  numbers.move_and_look_ms = moved.ms;
  check("a correction goes by the answer before it, and its picture is of the one thing", moved.code === 0 && steps(moved) === "1111" && moved.said.data.framed.join() === "row_7" && moved.said.receipt.build > receipt.build, moved.said);
  const there = (await game.ask("tell", "row_7")).reply.at.pos;
  check("the game has it where the answer says", JSON.stringify(there) === JSON.stringify(moved.said.affected[0].world.pos) && there.y === 1.5, [there, moved.said.affected]);
  await edit("undo", "--tx", moved.said.tx_id);

  const back = await edit("undo", "--tx", batch.said.tx_id, "--wait");
  numbers.undo_and_wait_ms = back.ms;
  check("undo takes all twenty out of the file and the game, and waits for that without a picture", back.code === 0 && steps(back) === "1110" && back.said.data === null && house() === first && (await things()) === before, back.said);
  const empty = picture("taken_back");
  await game.must("edit", "look", empty, ...view);
  const share = differs(png(twenty), png(empty));
  check("from the same place, the picture with them is another one", share > 0.02, share);
}

/** Of several programs at once, each is told whether the game had its own state, or that a later one came first. */
async function together(): Promise<void> {
  const all = await Promise.all(Array.from({ length: 6 }, async (_, i) => {
    for (let n = 0; n < 80; n++) {
      const r = await edit("place", "house", "props/barrel", "--key", `at_once_${i}`, "--at", `${i - 3},0,8`, "--base-rev", await revision(), "--wait");
      if (r.code !== 1 || r.said.remaining?.[0]?.code !== "edit.stale_revision") return r;
    }
    return { code: 1, said: { warnings: [], remaining: ["too many tries"] }, ms: 0 } as Told;
  }));
  const applied = all.filter((r) => r.code === 0 && steps(r) === "1110" && codes(r) === "");
  const late = all.filter((r) => r.code === 4 && steps(r) === "1100" && codes(r) === "edit.superseded" && r.said.warnings[0].actual !== r.said.receipt.doc_rev && r.said.warnings[0].expected === r.said.doc_rev);
  numbers.at_once_applied = applied.length;
  numbers.at_once_superseded = late.length;
  check("six programs at once: each change is in the file, and is either what the game has or is told as passed by a later one", applied.length + late.length === 6 && all.every((_, i) => house().includes(`[placements.at_once_${i}]`)), all.map((r) => r.said));
  const now = await revision();
  check("and the last of them is what the game has", applied.some((r) => r.said.doc_rev === now), [now, all.map((r) => r.said.doc_rev)]);
  for (const [i, r] of all.reverse().entries()) await edit("undo", "--tx", r.said.tx_id, ...(i === all.length - 1 ? ["--wait"] : []));
  if (WINDOWS) return;

  // The game has all of the above by now. Stopped while it cooks, `sausage dev` would keep the lock that every edit needs.
  // `sausage dev` stands still until both have changed the file, so the game never has what the first one left.
  const pid = Number(readFileSync(join(game.dir, ".sausage/dev/requests.lock"), "utf8"));
  const made = async (key: string): Promise<void> => {
    const end = Date.now() + 30_000;
    while (!house().includes(`[placements.${key}]`)) {
      if (Date.now() > end) { process.kill(pid, "SIGCONT"); throw new Error(`the change ${key} was not in the file after 30 seconds`); }
      await Bun.sleep(5);
    }
  };
  process.kill(pid, "SIGSTOP");
  const one = edit("place", "house", "kit/ramp", "--key", "passed", "--at", "-2,0,8", "--base-rev", await revision(), "--look", picture("passed"), "--frame", "affected");
  await made("passed");
  const two = edit("place", "house", "kit/ramp", "--key", "last", "--at", "2,0,8", "--base-rev", await revision(), "--wait");
  await made("last");
  process.kill(pid, "SIGCONT");
  const [a, b] = await Promise.all([one, two]);
  check("a change that was passed by another before the game had it is not said to be applied, and names the state that is", a.code === 4 && steps(a) === "1100" && codes(a) === "edit.superseded" && a.said.warnings[0].expected === a.said.doc_rev && a.said.warnings[0].actual === b.said.doc_rev && existsSync(pictures.passed), a.said);
  check("and the other one is", b.code === 0 && steps(b) === "1110", b.said);
  for (const r of [b, a]) await edit("undo", "--tx", r.said.tx_id);
}

/** The game says no, in its own words, or stops. */
async function refused(dev: Dev): Promise<void> {
  const first = house();
  const place = async (key: string, ...more: string[]): Promise<Told> => edit("place", "house", "props/crate", "--key", key, "--at", "0,0,7", "--base-rev", await revision(), ...more);
  const wrong = picture("no_such_thing");
  const lost = await place("here", "--look", wrong, "--frame", "affected,nowhere");
  check("a picture that cannot be framed leaves the change, and says that the game has it", lost.code === 4 && steps(lost) === "1110" && codes(lost) === "edit.unknown_path" && !existsSync(wrong) && house().includes("[placements.here]"), lost.said);
  await edit("undo", "--tx", lost.said.tx_id, "--wait");

  // The game shows the house, which has the store in it twice.
  const store = (await edit("query", "store", "--limit", "1")).said.doc_rev;
  const inner = await edit("move", "store", "crate_1", "--at", "0,0,0.3", "--relative", "--base-rev", store, "--wait");
  check("a change of a scene that the game shows only inside another one is made, and not said to be applied", inner.code === 4 && steps(inner) === "1100" && codes(inner) === "edit.other_scene", inner.said);
  await edit("undo", "--tx", inner.said.tx_id);
  const outer = await edit("move", "house", "west.crate_1", "--at", "0,0,0.3", "--relative", "--target", "source", "--base-rev", await revision(), "--wait");
  check("through the one that it shows, it is", outer.code === 0 && steps(outer) === "1110" && outer.said.touched_files.join().endsWith("rooms/store.scene.toml"), outer.said);
  await edit("undo", "--tx", outer.said.tx_id);

  // From now on it cannot take a level with `no_thanks` in it, and traps at one with `boom`.
  const spine = "game/src/spine.blood";
  game.change(spine, (t) => replaced(t, "try { s.take(read_level()?)?;", `try { let l = read_level()?; if l.by_key(scene.InstanceKey.of("no_thanks")).is_some() { fail core.Diagnostic { code: "game.no_thanks", message: "not this one" } }; if l.by_key(scene.InstanceKey.of("boom")).is_some() { let none: Vec<u64> = []; let _ = none[s.tick] }; s.take(l)?;`));
  const shown = picture("refused_by_the_game");
  const no = await place("no_thanks", "--look", shown);
  check("what the game cannot take is told in its words, and is neither applied nor captured", no.code === 4 && steps(no) === "1100" && no.said.receipt.game_problems[0]?.code === "game.no_thanks" && codes(no) === "edit.game_problems" && house().includes("no_thanks"), no.said);
  const yes = await edit("undo", "--tx", no.said.tx_id, "--wait");
  check("and without it, all is well again", yes.code === 0 && steps(yes) === "1110" && house() === first, yes.said);
  const boom = await place("boom", "--look", shown, "--frame", "affected");
  check("a level at which the game traps is not applied, and stays in the file", boom.code === 4 && steps(boom) === "1100" && codes(boom) === "edit.game_stopped" && house().includes("[placements.boom]"), boom.said);
  await edit("undo", "--tx", boom.said.tx_id);
  check("which undo takes back", house() === first, house().slice(0, 300));

  await dev.stop();
  const none = await place("nobody", "--look", shown);
  check("without a game nothing is written, and it says so at once", none.code === 1 && none.said.remaining[0].code === "edit.no_game" && none.ms < 3000 && house() === first, none.said);
  const bare = await place("nobody");
  check("and without --look it needs none", bare.code === 0 && steps(bare) === "1100", bare.said);
}

await prove(async () => {
  await game.must("sync");
  const dev = new Dev(game);
  try {
    await dev.wait("started");
    await agent();
    await together();
    await refused(dev);
  } finally { await dev.stop(); }
});
