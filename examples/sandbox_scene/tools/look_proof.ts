/**
 * Looks at the level with `sausage edit look` while `sausage dev` plays it with no window (ADR 0093). Prints JSON, leaves pictures
 * in build/sandbox_scene_look, and exits with 1 when a check fails.
 *
 *     bun examples/sandbox_scene/tools/look_proof.ts      # after `blood build packages/cli -o build/sausage`
 */
import { existsSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ROOT } from "../../../tools/lib/run";
import { Copy, Dev, type Json, check, differs, numbers, pictures, png, prove, replaced } from "./play";

const OUT = join(ROOT, "build/sandbox_scene_look");
const HOUSE = "levels/house.scene.toml";
const game = new Copy(join(OUT, "game"));

type Look = { code: number; reply: Json; path: string; ms: number };
/** One picture, called `name`. */
async function look(name: string, ...args: string[]): Promise<Look> {
  const path = join(OUT, `${name}.png`);
  const from = performance.now();
  const r = await game.sausage("--json", "edit", "look", path, ...args);
  const reply = JSON.parse(r.out);
  if (r.code === 0) pictures[name] = path;
  return { code: r.code, reply, path, ms: Math.round(performance.now() - from) };
}
const refusal = (l: Look): string => `${l.code} ${l.reply.ok} ${l.reply.remaining?.[0]?.code}`;

const flat = (p: Json): number[] => [p.x, p.y, p.z];
const far = (a: number[], b: number[]): number => Math.hypot(...a.map((x, i) => x - b[i]));
/** What `sausage edit pick` finds in the middle of a picture. It goes by the files, and knows of the picture only its camera. */
async function inMiddle(l: Look): Promise<string> {
  const d = l.reply.data;
  const six = [...flat(d.cam.eye), ...flat(d.cam.target)].join(",");
  const r = JSON.parse(await game.must("--json", "edit", "pick", "house", "--xy", `${d.view_w / 2},${d.view_h / 2}`, "--view", `${d.view_w},${d.view_h}`, "--cam", six, "--fov", `${d.cam.fov_deg}`));
  return r.data.hits[0]?.path ?? "";
}

await prove(async () => {
  // Without the line in sausage.toml, as every game of before.
  game.change("sausage.toml", (t) => replaced(t, 'editor = "editor"\n', ""));
  await game.must("sync");
  const none = await look("none");
  check("a game without the binding is told what it lacks", refusal(none) === "1 false edit.no_binding" && none.reply.remaining[0].did_you_mean === 'editor = "editor"' && none.ms < 3000, none.reply);
  const dev = new Dev(game);
  try {
    await dev.wait("started");
    check("and is built and played as before", (await game.ask("count")).reply.things === 109 && !readFileSync(join(game.dir, ".sausage/dev/glue/src/glue.blood"), "utf8").includes("sausage_game_edit"), "");
    // The line is written while it plays. The look waits for the new library by itself.
    game.change("sausage.toml", (t) => replaced(t, 'schema = "sim.schema"\n', 'schema = "sim.schema"\neditor = "editor"\n'));
    const first = await look("first");
    check("with the line, the game that plays is built anew and draws", first.code === 0 && first.reply.warnings.length === 0, first.reply);
    numbers.first_ms = first.ms;

    await game.must("request", "--hold");
    const before = await game.ask("tell", "west.crate_1");
    const own = join(OUT, "window.png");
    await game.must("look", own);
    const same = await look("own");
    check("without a camera it is the game's own picture", same.code === 0 && differs(png(own), png(same.path)) < 0.002, [differs(png(own), png(same.path)), same.reply]);

    const cam = await look("camera", "--cam", "3,5,7,0,0.5,0", "--fov", "50");
    const c = cam.reply.data.cam;
    check("with a camera it is from there", cam.code === 0 && far(flat(c.eye), [3, 5, 7]) < 1e-4 && far(flat(c.target), [0, 0.5, 0]) < 1e-4 && c.fov_deg === 50 && differs(png(own), png(cam.path)) > 0.3, cam.reply);

    const box = await look("strongbox", "--frame", "strongbox");
    const place = flat((await game.ask("tell", "strongbox")).reply.at.pos);
    check("a thing that is framed is in the middle, as picking has it", (await inMiddle(box)).startsWith("strongbox") && far(flat(box.reply.data.cam.target), place) < 1, [await inMiddle(box), box.reply.data]);
    const all = await look("overlays", "--frame", "west.crate_1", "strongbox", "--overlays", "all");
    const bare = await look("bare", "--frame", "west.crate_1", "strongbox");
    check("the overlays are over the same picture", all.reply.data.labels > 10 && JSON.stringify(all.reply.data.cam) === JSON.stringify(bare.reply.data.cam) && differs(png(all.path), png(bare.path)) > 0.02, [all.reply.data, differs(png(all.path), png(bare.path))]);
    check("both that were asked for are named", all.reply.data.framed.join() === "west.crate_1,strongbox" && bare.reply.data.labels === 0, all.reply.data);
    const west = await look("west", "--frame", "west", "--overlays", "labels");
    const house = await look("house", "house", "--frame", "--overlays", "bounds");
    check("a scene in the scene is framed, and all of the level", west.reply.data.framed.join() === "west" && house.code === 0 && house.reply.data.view_w === 1280, [west.reply, house.reply]);

    for (const [args, code] of [[["--frame", "strongbx"], "edit.unknown_path"], [["yard"], "edit.other_scene"]] as [string[], string][]) check(`the game refuses ${args.join(" ")}`, refusal(await look("refused", ...args)) === `1 false ${code}`, code);
    const typo = await look("refused", "--overlays", "lables");
    check("a wrong word is told without the game", refusal(typo) === "2 false edit.unknown_overlay" && typo.reply.remaining[0].did_you_mean === "labels", typo.reply);
    const after = await game.ask("tell", "west.crate_1");
    check("a look changes nothing in the game", after.tick === before.tick && JSON.stringify(after.reply) === JSON.stringify(before.reply), [before, after]);
    const window = join(OUT, "window_after.png");
    await game.must("look", window);
    check("and nothing in what the window shows", differs(png(own), png(window)) === 0, differs(png(own), png(window)));

    // Saved, and looked at at once: nobody waits for anything.
    const text = game.read(HOUSE);
    const moved = replaced(text, "at = [1.6, 0.0, 1.4]\nturn = 20", "at = [-1.4, 0.0, 1.9]\nturn = 45");
    writeFileSync(game.asset(HOUSE), moved);
    const edited = await look("edited", "--frame", "strongbox", "--overlays", "bounds,labels");
    const now = flat(edited.reply.data.cam.target);
    check("a look right after an edit shows the edit", edited.code === 0 && edited.reply.warnings.length === 0 && Math.hypot(now[0] + 1.4, now[2] - 1.9) < 0.2, edited.reply);
    numbers.edit_and_look_ms = edited.ms;
    writeFileSync(game.asset(HOUSE), `${moved}\n[placements.odd]\nbp = "props/no_such"\n`);
    const old = await look("old", "--frame", "strongbox");
    check("a look at a game that cannot take an edit says so", old.code === 0 && old.reply.warnings[0]?.code === "edit.old_game" && old.reply.warnings[0].message.includes("no_such"), old.reply);
    const both = await look("refused", "--frame", "odd");
    check("and a refusal says it too", refusal(both) === "1 false edit.unknown_path" && both.reply.remaining[0].message.includes("no_such"), both.reply);
    writeFileSync(game.asset(HOUSE), moved);
    game.change("editor/src/main.blood", (t) => replaced(t, "game.draw_scene(s,", "game.draw_scen(s,"));
    const broken = await look("broken", "--frame", "strongbox");
    check("the same for code that cannot be built", broken.code === 0 && broken.reply.warnings[0]?.code === "edit.old_game" && broken.reply.warnings[0].message.includes("draw_scen"), broken.reply);
    // A trap in the editor's own code.
    game.change("editor/src/main.blood", (t) => replaced(t, "game.draw_scen(s,", "let none: Vec<u64> = []; let _ = none[s.tick]; game.draw_scene(s,"));
    const trap = await look("trap");
    check("a trap in the editor is told, and the game goes on where it was", trap.code === 1 && (await game.ask("tell", "west.crate_1")).tick === before.tick, trap.reply);
    game.change("editor/src/main.blood", (t) => replaced(t, 'let none: Vec<u64> = []; let _ = none[s.tick]; ', ""));
    const again = await look("again", "--frame", "strongbox");
    check("and the next look after the mistakes has none", again.code === 0 && again.reply.warnings.length === 0, again.reply);
    const times: number[] = [];
    for (let i = 0; i < 9; i++) times.push((await look("again", "--frame", "strongbox", "--overlays", "all")).ms);
    numbers.look_ms = times.sort((a, b) => a - b)[4];
  } finally { await dev.stop(); }
  const gone = await look("gone");
  check("without a game, a look says so at once", refusal(gone) === "1 false edit.no_game" && gone.ms < 3000 && !existsSync(gone.path), gone.reply);
});
