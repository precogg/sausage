/**
 * An installed `sausage` hands a game over to the release that it pins (ADR 0104): the real command, and a made-up release
 * that tells how it was started. Run with `bun test ./tools/dispatch.test.ts`. Not on Windows, which starts no scripts.
 */
import { afterAll, beforeAll, expect, test } from "bun:test";
import { chmodSync, copyFileSync, mkdirSync, mkdtempSync, readFileSync, realpathSync, rmSync, symlinkSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { ROOT, WINDOWS, run } from "./lib/run";

// A space and a letter beyond ASCII, as in people's own folders.
const base = realpathSync(mkdtempSync(join(tmpdir(), "sausage é ")));
afterAll(() => rmSync(base, { recursive: true, force: true }));

const root = join(base, "root");
const own = readFileSync(join(ROOT, "VERSION"), "utf8").trim();
const home = (version: string) => join(root, "toolchains", `v${version}`);
const bin = join(root, "bin/sausage");
const game = join(base, "game");

function install(version: string, script?: string): void {
  mkdirSync(home(version), { recursive: true });
  writeFileSync(join(home(version), ".sausage-version"), `${version}\n`);
  if (script === undefined) copyFileSync(join(ROOT, "build/sausage"), join(home(version), "sausage"));
  else writeFileSync(join(home(version), "sausage"), `#!${process.execPath}\n${script}`);
  chmodSync(join(home(version), "sausage"), 0o755);
}
const pin = (lines: string) => writeFileSync(join(game, "sausage.toml"), lines);

/** This environment without what would choose an engine. */
function clean(more: Record<string, string> = {}): Record<string, string> {
  const env = { ...process.env, ...more } as Record<string, string>;
  for (const key of ["SAUSAGE_HOME", "SAUSAGE_DIR", "SAUSAGE_TOOLCHAIN"]) if (!(key in more)) delete env[key];
  return env;
}
function sausage(args: string[], cwd = game, env: Record<string, string> = {}) {
  const done = Bun.spawnSync([bin, ...args], { cwd, env: clean(env), stdin: "ignore" });
  return { code: done.exitCode, out: done.stdout.toString(), err: done.stderr.toString() };
}

beforeAll(() => {
  if (WINDOWS) return;
  run(["blood", "build", "packages/cli", "-o", "build/sausage"], { cwd: ROOT });
  install(own);
  install("9.8.7", `
    if (process.argv[2] === "wait") {
      for (const s of ["SIGTERM", "SIGINT", "SIGHUP"]) process.on(s, () => { console.log(s); process.exit(43); });
      console.log("ready");
      setInterval(() => {}, 1000);
    } else {
      console.log(JSON.stringify({ args: process.argv.slice(2), cwd: process.cwd() }));
      process.exit(42);
    }
  `);
  mkdirSync(join(root, "bin"));
  symlinkSync(join("toolchains", `v${own}`), join(root, "default"));
  symlinkSync("../default/sausage", bin);
  mkdirSync(join(game, "sim"), { recursive: true });
}, 600_000); // Building the CLI from nothing takes over two minutes on a Mac of GitHub.

test.skipIf(WINDOWS)("the release gets the command line, the folder and the exit code as they are, whatever is new in the game's file", () => {
  pin('[engine]\nversion = "9.8.7"\nlater = 1\n[teleport]\nx = 1\n[dev.commands]\ndoctor = "dev"\n');
  for (const [args, cwd] of [[["run", "--later", "--", "a b", "", "--json"], game], [["teleport", "../x"], join(game, "sim")], [["x", "tool", "--", "--help"], game], [["guide", "é"], game]] as const) {
    const r = sausage([...args], cwd);
    expect(r).toEqual({ code: 42, out: `${JSON.stringify({ args, cwd })}\n`, err: "" });
  }
  expect(sausage(["sync", game], base).code).toBe(42);
});

test.skipIf(WINDOWS)("--version stays here, and tells what the game asks for", () => {
  const r = JSON.parse(sausage(["--version", "--json"]).out);
  expect(r).toMatchObject({ version: own, dev: false, toolchain_root: home(own), project_pin: { file: join(game, "sausage.toml"), version: "9.8.7" } });
});

test.skipIf(WINDOWS)("a release that is not there stops a command, and not the guide", () => {
  pin('[engine]\nversion = "5.0.0"\n');
  const r = sausage(["run", "--json"]);
  expect(r.code).toBe(3);
  expect(JSON.parse(r.out)).toMatchObject({ code: "toolchain.not_installed", expected: home("5.0.0") });
  const guide = sausage(["guide"]);
  expect(guide.code).toBe(0);
  expect(guide.err).toContain("5.0.0");
  expect(sausage(["run"], game, { SAUSAGE_TOOLCHAIN: "9.8.7" }).code).toBe(42);
});

test.skipIf(WINDOWS).each(["SIGTERM", "SIGINT", "SIGHUP"] as const)("a %s sent to this program ends the release", async (signal) => {
  pin('[engine]\nversion = "9.8.7"\n');
  const child = Bun.spawn([bin, "wait"], { cwd: game, env: clean(), stdin: "ignore", stdout: "pipe" });
  const reader = child.stdout.getReader();
  let heard = "";
  const until = async (word: string) => {
    while (!heard.includes(word)) {
      const { done, value } = await reader.read();
      if (done) break;
      heard += new TextDecoder().decode(value);
    }
  };
  await until("ready");
  child.kill(signal);
  await until(signal);
  expect(heard).toContain(signal);
  expect(await child.exited).toBe(43);
});

test.skipIf(WINDOWS)("a folder below the project's is as good as that, for this engine's own commands", () => {
  // It is an installed release, so it may not run with a checkout: what it says of that shows which paths it understood.
  pin("[project]\nname = \"x\"\n");
  const below = join(game, "sim");
  mkdirSync(join(below, "engine/packages/core"), { recursive: true });
  writeFileSync(join(below, "engine/packages/core/package.blood"), "");
  const r = sausage(["check", "--json", "--engine", "engine"], below);
  expect(r.code).toBe(2);
  expect(JSON.parse(r.out)).toMatchObject({ code: "toolchain.version_mismatch", path: join(below, "engine") });
  expect(JSON.parse(sausage(["check", "--json"], below, { SAUSAGE_HOME: "engine" }).out)).toMatchObject({ code: "toolchain.version_mismatch", path: join(below, "engine") });
  expect(sausage(["x"], below).out).toBe(sausage(["x"]).out);
  expect(JSON.parse(sausage(["dev", "--stop", "--json"], below).out)).toMatchObject({ ok: true, stopped: false });
});
