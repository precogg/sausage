/**
 * Changes the level the way an agent does, with `sausage edit` and no game that runs (ADR 0093): four commands, then several
 * programs at once, programs that are killed in the middle of it, and a disk that lets nobody write. Prints JSON and exits with 1
 * when a check fails.
 *
 *     bun examples/sandbox_scene/tools/edit_proof.ts      # after `blood build packages/cli -o build/sausage`
 */
import { chmodSync, cpSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { ROOT, WINDOWS, program } from "../../../tools/lib/run";

const HERE = resolve(import.meta.dir, "..");
/** A copy is edited, never the example. */
const GAME = join(ROOT, "build/sandbox_scene/edit_game");
const SAUSAGE = join(ROOT, "build", program("sausage"));
const HOUSE = join(GAME, "assets/levels/house.scene.toml");
const EDITS = join(GAME, ".sausage/edit");

type Json = any;
const checks: { ok: boolean; what: string; seen: unknown }[] = [];
const numbers: Record<string, number> = {};
function check(what: string, ok: boolean, seen: unknown = ""): void {
  checks.push({ ok, what, seen: ok ? "" : seen });
  console.error(`${ok ? "ok  " : "FAIL"} ${what}${ok ? "" : `: ${typeof seen === "string" ? seen : JSON.stringify(seen)}`}`);
}

function start(args: string[], input = "", cmd: string[] = [SAUSAGE]) {
  return Bun.spawn([...cmd, ...args], { cwd: GAME, stdin: new Blob([input]), stdout: "pipe", stderr: "pipe" });
}
type Told = { code: number; said: Json };
async function edit(args: string[], input = "", cmd?: string[]): Promise<Told> {
  const p = start(["--json", "edit", ...args], input, cmd);
  const [out, err] = await Promise.all([new Response(p.stdout).text(), new Response(p.stderr).text()]);
  const code = await p.exited;
  try { return { code, said: JSON.parse(out) }; } catch { return { code, said: { ok: false, remaining: [{ code: "no_json", message: out + err }] } }; }
}
const why = (t: Told): string => t.said.remaining?.[0]?.code ?? "";
const revision = async (): Promise<string> => (await edit(["query", "house", "--limit", "1"])).said.doc_rev;
const house = (): string => readFileSync(HOUSE, "utf8");
const history = (): Json[] => (existsSync(join(EDITS, "history.jsonl")) ? readFileSync(join(EDITS, "history.jsonl"), "utf8").trim().split("\n").filter(Boolean).map((l) => JSON.parse(l)) : []);
/** Files that a stopped program left in assets/levels. */
const left = (): string[] => readdirSync(join(GAME, "assets/levels")).filter((n) => n !== "house.scene.toml");

/** An agent with four commands: what there is, twenty things at once, one of them corrected, and all taken back. */
async function agent(): Promise<void> {
  const first = house();
  const found = await edit(["discover", "house"]);
  const crate = found.said.data.blueprints.find((b: Json) => b.name.startsWith("props/crate"));
  check("discover: what there is to build with, how large it is, and the state of the scene", found.code === 0 && crate !== undefined && crate.bounds !== null && /^[0-9a-f]{16}$/.test(found.said.doc_rev), found.said);

  const ops: Json[] = [];
  for (let i = 0; i < 20; i++) ops.push({ op: "place", key: `row_${i}`, bp: i % 2 ? "props/barrel" : "props/crate", at: [i % 5, 0, 6 + Math.floor(i / 5)], turn: i * 10 });
  ops[19] = { op: "place", key: "row_19", bp: "props/mug", stand_on: "row_0" };
  const batch = await edit(["batch", "house", "--file", "-", "--base-rev", found.said.doc_rev, "--author", "agent", "--id", "rows"], JSON.stringify(ops));
  const at = (path: string): number[] | undefined => { const w = batch.said.affected?.find((m: Json) => m.path === path)?.world.pos; return w && [w.x, w.y, w.z]; };
  check("batch: twenty things with one command, their paths in order, where each is, and a name to take it back", batch.code === 0 && batch.said.placed_keys.join() === ops.map((o) => o.key).join() && !!batch.said.tx_id && batch.said.receipt.committed && batch.said.receipt.cooked && ops.slice(0, 19).every((o) => JSON.stringify(at(o.key)) === JSON.stringify(o.at)), batch.said);
  check("a mug stands on a crate without anybody knowing how high that is", (at("row_19")?.[1] ?? 0) > 0.1, at("row_19"));
  check("nothing else in the file is another byte", house().startsWith(first) && house().slice(first.length).split("[placements.").length === 21, house().slice(first.length, first.length + 300));

  const better = await edit(["move", "house", "row_3", "--at", "0,0,-0.5", "--relative", "--base-rev", batch.said.doc_rev, "--author", "agent"]);
  check("a correction goes by the doc_rev of the answer before, with no question in between", better.code === 0 && better.said.affected.length === 1 && better.said.affected[0].world.pos.z === 5.5, better.said);

  const early = await edit(["undo", "--tx", batch.said.tx_id]);
  check("the batch is not taken back over the correction", early.code === 1 && why(early) === "edit.undo_conflict" && house().includes("[placements.row_3]"), early.said);
  await edit(["undo", "--tx", better.said.tx_id]);
  // Somebody else changes something else in between, and that stays.
  const other = "# Somebody was here.\n";
  writeFileSync(HOUSE, other + house());
  const back = await edit(["undo", "--tx", batch.said.tx_id]);
  check("undo --tx takes all twenty back, and leaves what somebody else wrote", back.code === 0 && back.said.removed.length >= 20 && house() === other + first, back.said);
  writeFileSync(HOUSE, first);
}

/** Whoever comes at the same time waits, and goes by what is there then. */
async function together(): Promise<void> {
  const first = house();
  const before = history().length;
  const rev = await revision();
  const same = await Promise.all(Array.from({ length: 8 }, (_, i) => edit(["place", "house", "props/barrel", "--key", `one_${i}`, "--at", `${i},0,8`, "--base-rev", rev])));
  const made = same.filter((r) => r.code === 0).length;
  check("of eight programs that go by one state, one makes its change, and seven hear that it is another state now", made === 1 && same.filter((r) => why(r) === "edit.stale_revision").length === 7, same.map((r) => r.said.remaining?.[0] ?? r.code));
  const all = await Promise.all(Array.from({ length: 8 }, async (_, i) => {
    for (let n = 0; n < 60; n++) {
      const r = await edit(["place", "house", "props/barrel", "--key", `two_${i}`, "--at", `${i},0,9`, "--base-rev", await revision(), "--id", `two_${i}`]);
      if (r.code === 0 || why(r) !== "edit.stale_revision") return r;
    }
    return { code: 1, said: "too many tries" };
  }));
  check("and when each asks again, all eight are there, each once", all.every((r) => r.code === 0) && Array.from({ length: 8 }, (_, i) => house().split(`[placements.two_${i}]`).length).every((n) => n === 2) && history().length === before + 9, all.filter((r) => r.code !== 0));
  for (const t of history().slice(before).reverse()) await edit(["undo", "--tx", t.id]);
  check("each is taken back, and the file is what it was", house() === first, house().slice(0, 400));
}

/** A program that is killed leaves the old scene or the new one, and the next one goes on. */
async function killed(): Promise<void> {
  const first = house();
  const outcomes = { before: 0, after: 0 };
  const bad: string[] = [];
  const from = performance.now();
  const one = await edit(["place", "house", "props/crate", "--key", "timed", "--base-rev", await revision()]);
  const long = performance.now() - from;
  await edit(["undo", "--tx", one.said.tx_id]);
  const rev = await revision();
  for (let n = 0; n < 60; n++) {
    const args = ["place", "house", "props/crate", "--key", `gone_${n}`, "--at", "0,0,7", "--base-rev", rev, "--id", `gone_${n}`];
    const p = start(["--json", "edit", ...args]);
    await Bun.sleep((long * 1.2 * n) / 60);
    p.kill("SIGKILL");
    await p.exited;
    const now = house();
    const there = now.includes(`[placements.gone_${n}]`);
    // With the line ends that the file has: Git on Windows gives it CRLF.
    const added = `\n[placements.gone_${n}]\nbp = "props/crate"\nat = [0.0, 0.0, 7.0]\n`;
    if (now !== first && now !== first + (first.includes("\r\n") ? added.replaceAll("\n", "\r\n") : added)) bad.push(`${n}: ${now.length} bytes`);
    outcomes[there ? "after" : "before"]++;
    // The same request again: whatever came of the first, there is one change afterwards.
    const again = await edit(args);
    if (again.code !== 0 || house().split(`gone_${n}]`).length !== 2 || history().filter((t) => t.request === `gone_${n}`).length !== 1) bad.push(`${n}: ${JSON.stringify(again.said).slice(0, 300)}`);
    const back = await edit(["undo", "--tx", again.said.tx_id]);
    if (back.code !== 0 || house() !== first || left().length > 0 || existsSync(join(EDITS, "pending.json"))) bad.push(`${n}: ${JSON.stringify(back.said).slice(0, 300)} ${left()}`);
  }
  numbers.killed_before_the_write = outcomes.before;
  numbers.killed_after_the_write = outcomes.after;
  check("sixty programs that are killed at any moment leave a whole file, a free lock and a history that is right", bad.length === 0 && outcomes.before > 0 && outcomes.after > 0, { bad, outcomes });
}

/** Files and folders that cannot be written to, and no room for a file. */
async function refused(): Promise<void> {
  const first = house();
  const place = async (cmd?: string[]): Promise<Told> => edit(["place", "house", "props/crate", "--key", "no", "--at", "0,0,7", "--base-rev", await revision()], "", cmd);
  chmodSync(HOUSE, 0o444);
  const file = await place();
  chmodSync(HOUSE, 0o644);
  check("a file that is only for reading stays", why(file) === "edit.read_only" && house() === first, file.said);
  if (WINDOWS) return;
  chmodSync(join(GAME, "assets/levels"), 0o555);
  const folder = await place();
  chmodSync(join(GAME, "assets/levels"), 0o755);
  check("and so does one in such a folder", why(folder) === "edit.not_written" && house() === first && history().every((t) => !t.placed_keys?.includes("no")), folder.said);
  // Nobody may write a file larger than so many kilobytes: as on a full disk, a write ends in the middle.
  const codes: string[] = [];
  for (const kb of [0, 1, 2, 4]) {
    const r = await place(["bash", "-c", `trap '' XFSZ; ulimit -f ${kb}; exec "$0" "$@"`, SAUSAGE]);
    codes.push(why(r));
    if (r.code === 0 || house() !== first || left().length > 0) check(`with room for ${kb} KB nothing is lost`, false, r.said);
  }
  const fine = await place();
  check("without room nothing is written, and with room it goes on", codes.includes("edit.no_history") && fine.code === 0, { codes, fine: fine.said });
  await edit(["undo", "--tx", fine.said.tx_id]);
  check("the file is what it was", house() === first);
}

async function times(): Promise<void> {
  const all: number[] = [];
  for (let i = 0; i < 21; i++) {
    const rev = await revision();
    const from = performance.now();
    const r = await edit(["place", "house", "props/crate", "--key", "timed", "--at", "0,0,7", "--base-rev", rev]);
    all.push(performance.now() - from);
    await edit(["undo", "--tx", r.said.tx_id]);
  }
  numbers.place_ms = Math.round(all.sort((a, b) => a - b)[10]! * 10) / 10;
}

async function main(): Promise<void> {
  if (!existsSync(SAUSAGE)) throw new Error("build it first: blood build packages/cli -o build/sausage");
  const from = performance.now();
  rmSync(GAME, { recursive: true, force: true });
  mkdirSync(GAME, { recursive: true });
  for (const name of readdirSync(HERE)) if (![".sausage", ".blood", "build", "tools"].includes(name)) cpSync(join(HERE, name), join(GAME, name), { recursive: true });
  const toml = join(GAME, "sausage.toml");
  writeFileSync(toml, readFileSync(toml, "utf8").replace('path = "../.."', `path = ${JSON.stringify(ROOT.replaceAll("\\", "/"))}`));
  await agent();
  await together();
  await killed();
  await refused();
  await times();
  numbers.seconds = Math.round((performance.now() - from) / 1000);
}

try { await main(); } catch (e) { check("the proof runs to its end", false, (e as Error).stack); }
const ok = checks.every((c) => c.ok);
console.log(JSON.stringify({ ok, passed: checks.filter((c) => c.ok).length, failed: checks.filter((c) => !c.ok).length, numbers, checks }, null, 1));
process.exit(ok ? 0 : 1);
