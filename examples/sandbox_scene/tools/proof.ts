/**
 * Edits the level while `sausage dev` plays it with no window, and checks what came of it. Prints JSON, leaves pictures in
 * build/sandbox_scene, and exits with 1 when a check fails.
 *
 *     bun examples/sandbox_scene/tools/proof.ts      # after `blood build packages/cli -o build/sausage`
 */
import { readFileSync, readdirSync, renameSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ROOT, program } from "../../../tools/lib/run";
import { Copy, Dev, type Json, SAUSAGE, check, numbers, pictures, prove, replaced } from "./play";

const OUT = join(ROOT, "build/sandbox_scene");
/** A copy is edited, never the example. */
const GAME = join(OUT, "game");
const HOUSE = "levels/house.scene.toml";
const game = new Copy(GAME);
const file = (name: string): string => game.asset(name);
const read = (name: string): string => game.read(name);
const sausage = (...args: string[]) => game.sausage(...args);
const must = (...args: string[]) => game.must(...args);
const ask = (...words: string[]) => game.ask(...words);

const where = (told: Json): number[] => ["x", "y", "z"].map((k) => told.reply.at.pos[k]);
const data = (told: Json): Json => JSON.parse(told.reply.data);
const near = (a: number[], b: number[], by = 0.005): boolean => a.every((x, i) => Math.abs(x - b[i]) <= by);
async function picture(name: string): Promise<string> {
  const path = join(OUT, `${name}.png`);
  await must("look", path);
  return path;
}

async function play(): Promise<void> {
  const dev = new Dev(game);
  try {
    await dev.wait("started");
    const count = (await ask("count")).reply;
    check("the level stands", count.things === 109 && count.dummies === 1 && count.links === 2 && count.markers === 3 && count.batches === 6 && count.kept === 61, count);
    const inside = (await ask("inspect")).reply;
    const words = JSON.stringify(inside);
    check("ResolvedScene.inspect() of the running level", ["west.crate_1", "watcher.lantern", "hall.alcove.lamp", "spawn_point", "batches"].every((w) => words.includes(w)), words.slice(0, 1200));
    numbers.things = count.things;

    // Somebody plays: a crate goes elsewhere and is hit, a lamp goes out, and the watcher walks through a door.
    await must("request", "--step", "30", "--hold");
    await picture("1_start");
    await ask("put", "west.crate_1", "-5.2", "0.0", "0.4");
    await ask("hit", "west.crate_1", "12");
    await ask("flip", "west.lamp.flame");
    await must("pad", "plug", "1");
    await must("request", "--resume");
    await must("pad", "hold", "1", "move-up");
    await Bun.sleep(250);
    await must("pad", "hold", "1", "move-left");
    await Bun.sleep(1250);
    await must("pad", "hold", "1");
    await Bun.sleep(400);
    await must("dvr", "export", "--last", "2.5", "--name", "walk");
    const again = await sausage("loop", "run", ".sausage/dev/takes/walk");
    check("a take plays again to the same state", again.code === 0, again.out + again.err);

    await must("request", "--hold");
    const walker = await ask("tell", "watcher");
    check("the watcher walked", where(walker)[0] < -1.5, where(walker));
    const pushed = await ask("tell", "west.crate_1");
    const calm = await ask("tell", "east.crate_1");
    check("the crate that was played with has another place and number", !near(where(pushed), [-7, 0, -1.8], 0.5) && data(pushed).hp === 18, pushed.reply);
    await picture("2_played");

    // The edit: both crates get another place and other numbers, and a lamp another color. It moves a third thing, and one is new.
    const house = read(HOUSE);
    let edit = replaced(house, "[subscenes.west.overrides.crate_2]", '[subscenes.west.overrides.crate_1]\nat = [-1.6, 0.0, -1.0]\ndata = { hp = 50 }\ncollider = { mass = 40.0 }\n\n[subscenes.west.overrides.crate_2]');
    edit = replaced(edit, '[subscenes.east.overrides.crate_1.data]\nloot = "rope"', '[subscenes.east.overrides.crate_1]\nat = [-1.6, 0.0, -1.0]\ndata = { loot = "rope", hp = 50 }\ncollider = { mass = 40.0 }');
    edit = replaced(edit, 'params = { glow = "#8ec5ff" }', 'params = { glow = "#ff5a5a" }');
    edit = replaced(edit, "at = [1.6, 0.0, 1.4]\nturn = 20", "at = [-1.4, 0.0, 1.9]\nturn = 45");
    edit += '\n[placements.late]\nbp = "props/barrel"\nat = [0.6, 0.0, 1.8]\n';
    dev.forget();
    const swap = await dev.give({ [HOUSE]: edit });
    const [mine, theirs, moved, late] = [await ask("tell", "west.crate_1"), await ask("tell", "east.crate_1"), await ask("tell", "strongbox"), await ask("tell", "late")];
    check("an edit gets into the running game", swap.swap?.ok === true, swap);
    check("what was played with keeps its place, and its hp, which is .Init", near(where(mine), where(pushed)) && data(mine).hp === 18, mine.reply);
    check("and takes its mass, which only the file says", mine.reply.mass === 40, mine.reply);
    check("what nobody touched takes both", near(where(theirs), [4.5, 0, -1]) && data(theirs).hp === 50 && theirs.reply.mass === 40, theirs.reply);
    check("the same bodies go on in physics", mine.reply.body === pushed.reply.body && theirs.reply.body === calm.reply.body, [mine.reply.body, theirs.reply.body]);
    check("something moved in the file moves, and something new is there", near(where(moved), [-1.4, 0, 1.9]) && late.reply.body !== 0, [moved.reply, late.reply]);
    const lamp = await ask("tell", "west.lamp.flame");
    check("a lamp that was switched off stays off, with another color", data(lamp).lit === false, lamp.reply);
    await ask("flip", "west.lamp.flame");
    await must("request", "--step", "30");
    await picture("3_edited");

    // The files behind it: a base, a trait and a variant, which a hundred things are made of.
    await dev.give({
      "kit/fixed.bp.toml": replaced(read("kit/fixed.bp.toml"), "#c9c0b0", "#a7c4a0"),
      "traits/heavy.bp.toml": replaced(read("traits/heavy.bp.toml"), "hp = 90", "hp = 95"),
      "traits/glowing.bp.toml": replaced(read("traits/glowing.bp.toml"), "range = 6.0", "range = 9.0"),
      "props/crate.bp.toml": replaced(read("props/crate.bp.toml"), 'default = "#c08a50"', 'default = "#d8b060"'),
      "rooms/hall.scene.toml": replaced(read("rooms/hall.scene.toml"), 'bp = "props/dummy"\nat = [1.4, 0.0, -1.7]', 'bp = "props/dummy"\nat = [1.9, 0.0, -0.6]'),
    });
    await must("request", "--step", "30");
    await picture("4_kit");
    check("an edit of a base, a trait and a room keeps what was played", near(where(await ask("tell", "west.crate_1")), where(pushed)), "");

    // Mistakes.
    const good = read("props/crate.bp.toml");
    dev.forget();
    writeFileSync(file("props/crate.bp.toml"), good.replace("loot = \"$loot\"", "lott = \"$loot\""));
    const wrong = (await dev.wait("cook_failed")).diagnostic;
    await dev.wait("assets");
    check("a wrong word in [data] is told with its place, and the level stays", wrong.did_you_mean === "loot" && (await ask("count")).reply.things === 109 + 1, wrong);
    await dev.give({ "props/crate.bp.toml": good });
    const layer = replaced(edit, "[placements.ball]", '[placements.ball.collider]\nlayer = "prob"\n\n[placements.ball]');
    await dev.give({ [HOUSE]: layer });
    check("what only the game can refuse leaves the level too", (await ask("count")).reply.things === 109 + 1 && near(where(await ask("tell", "strongbox")), [-1.4, 0, 1.9], 0.03), "");
    await dev.give({ [HOUSE]: edit });

    // A repeated moment begins with the state from before an edit, and gets the edit.
    await must("request", "--resume");
    await must("loop", "record");
    await Bun.sleep(500);
    await must("loop", "play");
    await dev.give({ [HOUSE]: replaced(edit, "at = [0.6, 0.0, 1.8]", "at = [1.6, 0.0, 1.8]") });
    await Bun.sleep(1200);
    await must("loop", "stop");
    const inLoop = await ask("tell", "late");
    check("a repeated moment has the edit in it", near(where(inLoop), [1.6, 0, 1.8], 0.03), inLoop.reply);

    await must("pad", "tap", "1", "north");
    await Bun.sleep(150);
    pictures["5_lines"] = await picture("5_lines");

    // New code: the show is new, and the level goes on.
    const before = await ask("tell", "west.crate_1");
    dev.forget();
    const spine = join(GAME, "game/src/spine.blood");
    writeFileSync(spine, replaced(readFileSync(spine, "utf8"), "BLOW: i64 = 10i64", "BLOW: i64 = 11i64"));
    await dev.wait("reloaded");
    const after = await ask("tell", "west.crate_1");
    check("the level crosses new code", JSON.stringify(after.reply.at) === JSON.stringify(before.reply.at) && after.reply.data === before.reply.data && after.reply.body === before.reply.body, after.reply);
    const state = JSON.parse(await must("--json", "dvr", "state"));
    numbers.state_bytes_per_thing = Math.round(JSON.stringify(state).length / 108);
  } finally {
    await dev.stop();
  }
}

/** Words of the resolver, the TOML reader and the editor that a program with them has in it, and one of what reads a cooked level. */
const AUTHORS_ONLY = ["scene.trait_conflict", "scene.extends_cycle", "scene.dangling_override", "scene.bad_toml", "edit.unknown_field", "that can be drawn over a picture"];

async function files(): Promise<void> {
  // A new name for a blueprint. redirects.toml stands for the old one until every file has the new one.
  renameSync(file("props/mug.bp.toml"), file("props/cup.bp.toml"));
  writeFileSync(file("redirects.toml"), '[blueprints]\n"props/mug" = "props/cup"\n');
  const old = await must("cook", "--json");
  const fixed = await must("cook", "--fix");
  rmSync(file("redirects.toml"));
  const clean = await sausage("cook", "--json");
  check("a blueprint gets another name", old.includes("scene.redirected") && read("rooms/store.scene.toml").includes("props/cup") && clean.code === 0 && !clean.out.includes("scene.redirected"), fixed + clean.out);
  const shown = await must("cook", "--show", HOUSE);
  check("`sausage cook --show` has the whole level", ["west.crate_1.lid", "at top", "marker way_out"].every((w) => shown.includes(w)), shown.slice(0, 2000));
}

async function ship(): Promise<void> {
  await must("build");
  const app = join(GAME, "build", program("sandbox_scene"));
  const [bytes, tools] = [readFileSync(app), readFileSync(SAUSAGE)];
  const there = AUTHORS_ONLY.filter((w) => bytes.includes(w));
  check("what ships reads the cooked level, and has no resolver, no TOML reader and no editor", there.length === 0 && bytes.includes("scene.bad_cooked") && AUTHORS_ONLY.every((w) => tools.includes(w)), there);
  // The names of files stay, as keys. A table or a comment of one would be their text.
  const packs = join(GAME, "build/sandbox_scene.packs");
  const all = [bytes, ...readdirSync(packs).map((f) => readFileSync(join(packs, f)))];
  const texts = ["[placements.door_west]", "[subscenes.west]", "[variants.open", "# The whole level", "tags_add = ["].filter((w) => all.some((b) => b.includes(w)));
  check("and none of the text of assets/", texts.length === 0, texts);
  const p = Bun.spawnSync([app, "--smoke", "60"], { cwd: GAME, stdin: "ignore" });
  const report = p.exitCode === 0 ? JSON.parse(p.stdout.toString()) : {};
  check("the program that ships plays the level", report.ok === true && report.level.things === 109 && report.physics.rejected_bodies === 0, p.stdout.toString().slice(0, 600) + p.stderr.toString().slice(-600));
  numbers.program_mb = Math.round(bytes.length / 1e5) / 10;
}

async function strip(): Promise<void> {
  const tiles = [["1_start", "The files as they are"], ["2_played", "Played: a crate pushed and hit, a lamp out, the pad lit"], ["3_edited", "Scene edited: boxes moved, a barrel, red lamp (lit again)"], ["4_kit", "Base, trait and room edited: floors, light, wood, figure"]];
  const out = join(OUT, "filmstrip.png");
  await must("x", "film", out, "2", ...tiles.map(([f, words]) => `${words}=${join(OUT, `${f}.png`)}`));
  pictures.filmstrip = out;
  for (const [f] of tiles) pictures[f] = join(OUT, `${f}.png`);
}

await prove(async () => {
  rmSync(join(GAME, ".sausage/dev/takes"), { recursive: true, force: true });
  await must("sync");
  await play();
  // The take is of before the edits.
  game.fresh();
  const walk = await sausage("test", "--max-allocs", "0", "--take", ".sausage/dev/takes/walk", "--warmup", "10");
  check("the example's tests pass, and a tick of the walk takes no heap", walk.code === 0, walk.out.slice(-1500) + walk.err.slice(-1500));
  await strip();
  await files();
  await ship();
});
