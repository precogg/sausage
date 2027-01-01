/**
 * Tries an archive as somebody would who has only that (ADR 0104): installs it into an empty folder, makes games with it, and
 * checks, tests, builds, plays and reloads them. Nothing of this checkout is in reach but what an archive is compared with.
 */
import { cpSync, existsSync, lstatSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, realpathSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { basename, dirname, join, relative, sep } from "node:path";
import { mirror } from "./mirror";
import { TARGET, archiveName, sha256 } from "./package";
import { ROOT, WINDOWS, program } from "./run";

type Said = { code: number | null; out: string; err: string };

/** The oldest glibc that a release runs and links with: that of Debian 11. */
export const GLIBC = "2.31";
/** Names that came with a later one. A static library that asks for them links into no game on such a system. */
const NEWER = /^(__isoc23_\w+|_dl_find_object|__libc_single_threaded|arc4random\w*|strlcpy|strlcat|wcslcpy|wcslcat|closefrom)$/;

/** Whether glibc `a` came after `b`. */
export const isLater = (a: string, b: string): boolean => {
  const [x, y] = [a.split(".").map(Number), b.split(".").map(Number)];
  return x[0] - y[0] || x[1] - y[1] ? (x[0] - y[0] || x[1] - y[1]) > 0 : false;
};

/** What `nm` says of each file that asks for more than the oldest glibc has. */
export function tooNew(file: string, nm: string): string[] {
  const words = nm.split("\n").filter((l) => / U /.test(` ${l}`)).map((l) => l.trim().split(/\s+/).at(-1)!);
  const names = words.filter((w) => {
    const [name, version] = w.split(/@+GLIBC_/);
    return version ? isLater(version, GLIBC) : NEWER.test(name);
  });
  return names.length ? [`${file} needs a glibc after ${GLIBC}: ${[...new Set(names)].slice(0, 5).join(", ")}`] : [];
}

/** All files below `dir`, by their paths from there, with what is behind a link in place of the link. */
function tree(dir: string, at = ""): Map<string, string> {
  const out = new Map<string, string>();
  for (const e of readdirSync(join(dir, at), { withFileTypes: true })) {
    const name = `${at}${e.name}`;
    if (e.isDirectory()) for (const [k, v] of tree(dir, `${name}/`)) out.set(k, v);
    else out.set(name, sha256(readFileSync(join(dir, name))));
  }
  return out;
}

class Clean {
  readonly base = realpathSync(mkdtempSync(join(tmpdir(), "sausage verify ")));
  readonly root = join(this.base, "root");
  readonly env: Record<string, string> = {};
  failed: string[] = [];

  constructor() {
    for (const [k, v] of Object.entries(process.env)) if (v !== undefined && !/^(SAUSAGE_.*|BLOOD_TOOLCHAIN)$/.test(k)) this.env[k] = v;
    Object.assign(this.env, { SAUSAGE_DIR: this.root, XDG_CACHE_HOME: process.env.XDG_CACHE_HOME ?? join(process.env.HOME ?? this.base, ".cache"), SDL_AUDIO_DRIVER: "dummy" });
    mkdirSync(join(this.base, "games"));
  }

  async run(cmd: string[], cwd: string, more: Record<string, string> = {}, seconds = 300): Promise<Said> {
    const child = Bun.spawn(cmd, { cwd, env: { ...this.env, ...more }, stdin: "ignore", stdout: "pipe", stderr: "pipe", timeout: seconds * 1000 });
    const [out, err, code] = await Promise.all([new Response(child.stdout).text(), new Response(child.stderr).text(), child.exited]);
    return { code, out, err };
  }

  /** What the installed `sausage` prints, or an error with all that it said. */
  async sausage(game: string, ...args: string[]): Promise<string> {
    return this.must([join(this.root, "bin", program("sausage")), ...args], join(this.base, "games", game));
  }

  async must(cmd: string[], cwd: string, more: Record<string, string> = {}): Promise<string> {
    const r = await this.run(cmd, cwd, more);
    if (r.code !== 0) throw new Error(`\`${basename(cmd[0])} ${cmd.slice(1).join(" ")}\` ended with ${r.code ?? "a signal"}:\n${`${r.out}${r.err}`.trim().slice(-3000)}`);
    return r.out;
  }

  async step(what: string, body: () => Promise<void>): Promise<boolean> {
    const start = performance.now();
    const time = () => `${((performance.now() - start) / 1000).toFixed(1)} s`;
    try {
      await body();
      console.log(`ok      ${what} (${time()})`);
      return true;
    } catch (e) {
      console.log(`FAILED  ${what} (${time()})\n${(e as Error).message.replace(/^/gm, "        ")}`);
      this.failed.push(what);
      return false;
    }
  }
}

function expect(right: boolean, message: string): void {
  if (!right) throw new Error(message);
}

/** Blood prints Windows paths with forward slashes and may report a short directory name. */
function isEngineRoot(reported: unknown, expected: string): boolean {
  if (!WINDOWS) return reported === expected;
  return typeof reported === "string" && existsSync(reported) &&
    relative(realpathSync(reported), realpathSync(expected)) === "";
}

/** Installs the archive with the command that is in it, from a site on this machine, as `sausage toolchain install` does from ours. */
async function install(c: Clean, archive: string, version: string): Promise<void> {
  if (WINDOWS) {
    // Its curl trusts no certificate of ours.
    const shell = join(process.env.SystemRoot!, "System32/WindowsPowerShell/v1.0/powershell.exe");
    await c.must([shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", join(ROOT, "tools/install/install.ps1"), "-Archive", archive, "-Checksums", join(dirname(archive), "SHA256SUMS.txt"), "-NoPathUpdate"], c.base);
    return;
  }
  const first = join(c.base, "first");
  mkdirSync(first);
  await c.must(["tar", "-xf", archive, "-C", first], c.base);
  const [name, bytes] = [basename(archive), readFileSync(archive)];
  const manifest = readFileSync(join(dirname(archive), `v${version}.json`), "utf8");
  const files: Record<string, Uint8Array | string> = {
    "stable.json": manifest, [`versions/v${version}.json`]: manifest, [`v${version}/${name}`]: bytes,
    [`v${version}/SHA256SUMS.txt`]: readFileSync(join(dirname(archive), "SHA256SUMS.txt"), "utf8"),
  };
  const site = mirror(c.base, (path) => files[path]);
  try {
    await c.must([join(first, program("sausage")), "toolchain", "install", version], c.base, { SAUSAGE_RELEASE_URL: `${site.url}/stable.json`, CURL_CA_BUNDLE: site.ca, XDG_CACHE_HOME: join(c.base, "cache") });
  } finally {
    site.stop();
  }
  rmSync(first, { recursive: true });
}

/** It says who it is, and a new game has all that one of a checkout has, with the engine's files from the release alone. */
async function same(c: Clean, version: string): Promise<void> {
  const home = join(c.root, "toolchains", `v${version}`);
  const who = JSON.parse(await c.sausage("", "--version", "--json"));
  expect(who.version === version && who.dev === false && who.target === TARGET && isEngineRoot(who.toolchain_root, home), `it says of itself: ${JSON.stringify(who)}`);
  // The same program in a folder of its own is no release, and takes a checkout for its engine.
  const alone = join(c.base, "alone", program("sausage"));
  cpSync(join(home, program("sausage")), alone);
  await Promise.all([
    c.sausage("", "new", "smoke", "--preset", "sdl-jolt"),
    c.must([alone, "new", "smoke", "--preset", "sdl-jolt", "--engine", ROOT], join(c.base, "alone")),
    c.sausage("", "new", "pure", "--web"),
    c.must([alone, "new", "pure", "--web", "--engine", ROOT], join(c.base, "alone")),
  ]);
  const synced = JSON.parse(await c.sausage("smoke", "--json", "sync"));
  expect(isEngineRoot(synced.engine_root, home), `the game has the engine of ${synced.engine_root}`);
  const [a, b] = ["games/smoke", "alone/smoke"].map((g) => tree(join(c.base, g)));
  // A checkout that nothing was built in, as on the machine that only tries an archive.
  const bare = !existsSync(join(ROOT, "packages/sdl3/vendor/lib"));
  if (bare) console.log("SKIPPED whether the native libraries are those of this checkout, which has none");
  // What the two are about, and what only tests the engine.
  // The browser runtime is made by the first web build, so such a checkout has none of that either.
  const js = ".sausage/packages/web_host/dist/sausage.js";
  const unmade = (f: string) => f === js && !existsSync(join(ROOT, "packages/web_host/dist/sausage.js"));
  const other = (f: string) => (bare && f.includes("/vendor/")) || unmade(f) || /^\.sausage\/(staged-engine\.json|sync\.lock)$|^\.sausage\/packages\/[^/]+\/tests\//.test(f);
  // An archive of the container has libraries that another compiler made.
  const built = (f: string) => /^\.sausage\/packages\/[^/]+\/vendor\/lib\//.test(f);
  const differ = [...new Set([...a.keys(), ...b.keys()])].filter((f) => !other(f) && (!a.has(f) || !b.has(f) || (a.get(f) !== b.get(f) && f !== "sausage.toml" && !built(f)))).sort();
  expect(differ.length === 0, `these files differ from those of a checkout's game: ${differ.slice(0, 20).join(", ")}`);
  const [pa, pb] = ["games/pure", "alone/pure"].map((g) => tree(join(c.base, g)));
  const pureDiffer = [...new Set([...pa.keys(), ...pb.keys()])].filter((f) => !other(f) && (!pa.has(f) || !pb.has(f) || (pa.get(f) !== pb.get(f) && f !== "sausage.toml" && !built(f)))).sort();
  expect(pureDiffer.length === 0, `these default pure-Blood files differ from those of a checkout's game: ${pureDiffer.slice(0, 20).join(", ")}`);
  expect([...a.keys()].some((f) => f.startsWith(".sausage/packages/runner_core/font/") && /licen[sc]e|ofl/i.test(f)), "the runner's font came without its licence");
  // The links to the native libraries lead into the release.
  const strays: string[] = [];
  const look = (dir: string) => {
    for (const e of readdirSync(dir, { withFileTypes: true })) {
      const path = join(dir, e.name);
      if (lstatSync(path).isSymbolicLink() && !realpathSync(path).startsWith(home + sep)) strays.push(path);
      else if (e.isDirectory()) look(path);
    }
  };
  look(join(c.base, "games/smoke"));
  expect(strays.length === 0, `these lead out of the release: ${strays.slice(0, 5).join(", ")}`);
}

async function smoke(c: Clean, gpu: boolean, name: "smoke" | "pure"): Promise<void> {
  await c.sausage(name, "test");
  const licenses: string[] = JSON.parse(await c.sausage(name, "pack", "plan", "--json")).licenses;
  const required = name === "pure" ? ["bgpu-LICENSE", "bbox3d-LICENSE", "baudio-LICENSE"] : ["SDL3.txt", "Jolt.txt"];
  expect(required.every((file) => licenses.includes(file)), `wrong licenses for ${name}: ${licenses}`);
  await c.sausage(name, "build", "--release");
  const folder = join(c.base, "games", name, "build");
  const game = [join(folder, program(name)), "--smoke", "30"];
  if (!gpu) {
    // It starts, and gets as far as asking for a graphics card.
    const r = await c.run(game, folder);
    return expect(/"ok":\s*true/.test(r.out) || r.err.includes("gpu.no_d"), `the built game did not start: ${r.code} ${r.out}${r.err}`);
  }
  const report = JSON.parse(await c.must(game, folder));
  expect(report.ok && report.restarted && report.frames === 30 && report.phase === "Play", "the game did not play, save, restart and quit");
  expect(existsSync(join(folder, "smoke.png")), "no picture of the last frame");
}

async function bloodStarter(c: Clean, gpu: boolean): Promise<void> {
  const root = join(c.base, "games/pure");
  if (!existsSync(root)) await c.sausage("", "new", "pure", "--web");
  const staged = readFileSync(join(root, ".sausage/staged"), "utf8").split(/\s+/);
  for (const name of ["sdl3", "jolt", "audio", "runner_sdl", "runner_jolt", "runner_audio"]) {
    expect(!staged.includes(name), "unexpected native dependency " + name);
  }
  await c.sausage("pure", "check");
  await c.sausage("pure", "check", "--target", "web");
  await smoke(c, gpu, "pure");
  await c.sausage("pure", "build", "--web");
  const web = join(root, "build/web");
  for (const file of ["index.html", "sausage.js", "game.json", "packs/boot.patty", "licenses/bgpu-LICENSE"]) {
    expect(readFileSync(join(web, file)).length > 0, "empty web output " + file);
  }
  const module = await WebAssembly.compile(readFileSync(join(web, "game.wasm")));
  const exports = WebAssembly.Module.exports(module).map((e) => e.name);
  for (const name of ["memory", "sausage_start", "sausage_frame", "sausage_tick", "sausage_stop"]) {
    expect(exports.includes(name), "missing web export " + name);
  }
}

/** Exercise the installed-release checks against a checkout with no native build products. */
export async function verifyBareStarter(engine: string, cli: string): Promise<void> {
  const c = new Clean();
  try {
    c.env.SAUSAGE_HOME = engine;
    cpSync(cli, join(c.root, "bin", program("sausage")));
    await bloodStarter(c, true);
  } finally {
    rmSync(c.base, { recursive: true, force: true });
  }
}

/** Jolt, ENet and Opus, in a program that belongs to a game. */
async function natives(c: Clean): Promise<void> {
  await c.sausage("", "new", "natives", "--preset", "sdl-jolt");
  const game = join(c.base, "games/natives");
  cpSync(join(ROOT, "tools/fixtures/natives"), join(game, "probe"), { recursive: true });
  const workspace = readFileSync(join(game, "workspace.blood"), "utf8");
  writeFileSync(join(game, "workspace.blood"), workspace.replace('"tests"]', '"tests", "probe"]'));
  await c.sausage("natives", "sync");
  await c.must(["blood", "build", "probe", "-o", program("probe.out")], game);
  await c.must([join(game, program("probe.out"))], game);
}

/** Plays without a window, edits the rules under the running game, keeps what was played, and plays that again. */
async function live(c: Clean): Promise<void> {
  await c.sausage("", "new", "live");
  const game = join(c.base, "games/live");
  const [bin, rules] = [join(c.root, "bin", program("sausage")), join(game, "sim/src/round.blood")];
  const dev = Bun.spawn([bin, "dev", "--headless", "--jsonl"], { cwd: game, env: c.env, stdin: "ignore", stdout: "pipe", stderr: "pipe" });
  let said = "";
  const reading = Promise.all([dev.stdout, dev.stderr].map(async (stream) => {
    const decoder = new TextDecoder();
    for await (const part of stream) said += decoder.decode(part, { stream: true });
  }));
  const wait = async (event: string, timeoutMs: number) => {
    const deadline = performance.now() + timeoutMs;
    while (performance.now() < deadline) {
      if (said.includes(`"event":"${event}"`)) return;
      if (dev.exitCode !== null || said.includes('"event":"build_failed"')) break;
      await Bun.sleep(100);
    }
    throw new Error(`\`sausage dev\` never said "${event}":\n${said.slice(-3000)}`);
  };
  try {
    await wait("started", 300_000);
    await c.sausage("live", "pad", "plug", "1");
    await c.sausage("live", "pad", "tap", "1", "south");
    const before = readFileSync(rules, "utf8");
    const after = before.replace("SPEED: f32 = 7.0f32", "SPEED: f32 = 9.0f32");
    expect(after !== before, "the starter game has no SPEED of 7.0 to edit any more: change this check");
    writeFileSync(rules, after);
    await wait("reloaded", 120_000);
    await Bun.sleep(1500);
    await c.sausage("live", "dvr", "export", "--last", "1", "--name", "one");
    await c.sausage("live", "look");
    await c.sausage("live", "dev", "--stop");
    expect((await dev.exited) === 0, `\`sausage dev\` ended with ${dev.exitCode}:\n${said.slice(-2000)}`);
    await c.sausage("live", "loop", "run", "one");
  } finally {
    if (dev.exitCode === null) dev.kill();
    await reading;
  }
}

/** On Linux: neither the command, a built game nor a library may need a later glibc than `GLIBC`. */
async function old(c: Clean, version: string): Promise<void> {
  const home = join(c.root, "toolchains", `v${version}`);
  const libs = join(home, "vendor/files/lib");
  const wrong: string[] = [];
  for (const file of [join(home, "sausage"), join(c.base, "games/pure/build/pure"), join(c.base, "games/smoke/build/smoke")]) wrong.push(...tooNew(basename(file), await c.must(["nm", "-D", file], c.base)));
  for (const lib of readdirSync(libs)) wrong.push(...tooNew(lib, await c.must(["nm", "-u", join(libs, lib)], c.base)));
  expect(wrong.length === 0, `${wrong.join("\n")}\nBuild it in the container for releases. For an archive to try out on this machine, pass --any-glibc`);
}

/** Runs all steps, and returns those that failed. The folder stays when `keep` is set. */
export async function verifyRelease(archive: string, { anyGlibc = false, keep = false, gpu = true } = {}): Promise<string[]> {
  const version = basename(archive).match(/^sausage-(.*?)-[a-z]+-(?:x86_64|arm64)\./)?.[1] ?? "";
  if (!existsSync(archive) || basename(archive) !== archiveName(version, TARGET)) throw new Error(`${archive} is no archive of the engine for ${TARGET}`);
  const c = new Clean();
  try {
    if (!(await c.step("it installs into an empty folder", () => install(c, archive, version)))) return c.failed;
    if (!(await c.step("a new game is the same as from a checkout, and uses only the release", () => same(c, version)))) return c.failed;
    // The first command in a game gets what Blood needs from elsewhere, where the machine has none of it. From then on nothing may ask the network.
    if (!(await c.step("the first command in a new game works", async () => {
      await c.sausage("smoke", "check");
      await c.sausage("pure", "check");
    }))) return c.failed;
    Object.assign(c.env, { SAUSAGE_OFFLINE: "1", SAUSAGE_TOOLCHAIN_AUTO: "0" });
    // Give the cold dev build the runner before starting the other compiler-heavy checks.
    if (gpu) await c.step("`sausage dev` reloads an edit, and a take plays again", () => live(c));
    await Promise.all([
      c.step("sdl-jolt is tested, packed, built and played", () => smoke(c, gpu, "smoke")),
      c.step("Jolt, ENet and Opus link and work", () => natives(c)),
    ]);
    await c.step("blood plays without native archives and also builds for the web", () => bloodStarter(c, gpu));
    if (!gpu) console.log("SKIPPED playing, which needs a graphics card or a software driver for Vulkan");
    if (process.platform !== "linux") return c.failed;
    if (anyGlibc) console.log(`SKIPPED whether glibc ${GLIBC} is enough`);
    else if (!c.failed.length) await c.step(`glibc ${GLIBC} is enough`, () => old(c, version));
    return c.failed;
  } finally {
    if (keep) console.log(`kept ${c.base}`);
    else rmSync(c.base, { recursive: true, force: true });
  }
}
