/**
 * Whether a game opens a window on this machine and draws into it, for the part `window` of tools/mac.ts: plays Ragball for a few
 * seconds as `sausage dev` does, and keeps what the game drew and what the desktop shows.
 *
 *     bun tools/mac_window.ts FOLDER [--headless]     --headless tries only this script, on any system
 */
import { existsSync, mkdirSync, statSync } from "node:fs";
import { join, resolve } from "node:path";
import { ROOT, capture, fail, program } from "./lib/run";

const [folder, ...more] = process.argv.slice(2);
if (!folder) fail("usage: bun tools/mac_window.ts FOLDER [--headless]", 2);
const out = resolve(folder);
mkdirSync(out, { recursive: true });
const game = join(ROOT, "games/ragball");
const sausage = join(ROOT, "build", program("sausage"));

const dev = Bun.spawn([sausage, "dev", "--jsonl", "--size", "1280x720", ...more], { cwd: game, stdin: "ignore", stdout: "pipe", stderr: "pipe" });
let said = "";
const reading = Promise.all([dev.stdout, dev.stderr].map(async (stream) => {
  const decoder = new TextDecoder();
  for await (const part of stream) said += decoder.decode(part, { stream: true });
}));
const ask = (...args: string[]) => {
  const r = Bun.spawnSync([sausage, ...args], { cwd: game, timeout: 60_000 });
  if (r.exitCode !== 0) throw new Error(`sausage ${args.join(" ")} ended with ${r.exitCode}:\n${r.stdout}${r.stderr}`);
  return `${r.stdout}`;
};
try {
  const deadline = performance.now() + 300_000;
  while (!said.includes('"event":"started"')) {
    if (dev.exitCode !== null || said.includes('"event":"build_failed"') || performance.now() > deadline) throw new Error("the game did not start");
    await Bun.sleep(200);
  }
  await Bun.sleep(3000);
  const drawn = join(out, "window_game.png");
  console.log(ask("look", "--window", drawn));
  if (!existsSync(drawn) || statSync(drawn).size < 20_000) throw new Error("the picture of the game is missing or empty");
  // What a person would see. It may need a right that a runner does not give, and then it is only missing.
  if (process.platform === "darwin") console.log(capture(["screencapture", "-x", join(out, "window_desktop.png")]) === undefined ? "no picture of the desktop" : "kept the desktop");
  ask("dev", "--stop");
  if ((await dev.exited) !== 0) throw new Error(`the game ended with ${dev.exitCode}`);
  console.log("the game played and ended well");
} catch (e) {
  console.error((e as Error).message);
  process.exitCode = 1;
} finally {
  if (dev.exitCode === null) dev.kill();
  await reading;
  console.log(said.slice(-3000));
}
