#!/usr/bin/env bun
/**
 * What works on which platform, and since when nobody has looked. The checks are in compat/checks.toml, the results in
 * compat/results/. Results count for the files they were made with: when those change, a result is stale.
 *
 *     bun tools/compat.ts [status]                 the matrix, as Markdown
 *     bun tools/compat.ts next                     what this machine should look at: never seen, stale or failed
 *     bun tools/compat.ts run [ID...] [--all]      run that, or these, or everything, and record the results
 *     bun tools/compat.ts pass|fail ID --by NAME [--note TEXT]      record a manual check
 *
 * Results are only recorded for a commit: with uncommitted changes, `run` tests but records nothing.
 */
import { spawn } from "node:child_process";
import { closeSync, existsSync, mkdirSync, openSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { arch, constants } from "node:os";
import { join, posix } from "node:path";
import { parseArgs } from "node:util";
import { ROOT, WINDOWS, capture, fail, program } from "./lib/run";

type Check = {
  id: string; about: string; covers: string[]; run?: string; manual?: string; cwd?: string; minutes?: number;
  env?: Record<string, string>; not_on?: Record<string, string>;
};
type Result = { ok: boolean; commit: string; key: string; date: string; tools: Record<string, string>; by?: string; note?: string };
type Results = Record<string, Result>;
type State = "pass" | "fail" | "stale" | "never" | "n/a";

const RESULTS = "compat/results";
const LOGS = join(ROOT, ".local/compat");
const OS = { win32: "windows", darwin: "macos" }[process.platform as string] ?? process.platform;
const HERE = `${OS}-${arch()}`;

const read = (path: string) => readFileSync(join(ROOT, path), "utf8");
const git = (...args: string[]) => capture(["git", ...args], ROOT) ?? fail(`git ${args.join(" ")} failed`);

// ---------- the checks

/** Blood tests a package with its own tests and those of the packages that use it, and refuses one that has neither. */
function testedPackages(): Set<string> {
  const tested = new Set<string>();
  for (const [, member] of read("workspace.blood").matchAll(/^\s*"([^"]+)"/gm)) if (capture(["git", "grep", "-lE", '^test "', "--", member], ROOT)) closure(member, tested);
  return tested;
}

const { platforms, check: listed } = Bun.TOML.parse(read("compat/checks.toml")) as { platforms: string[]; check: Check[] };
const checks: Check[] = [
  ...listed,
  ...[...testedPackages()].flatMap((path) => /^packages\/([^/]+)$/.exec(path)?.[1] ?? []).sort().map((name) => ({
    id: `test:${name}`, about: `Tests of packages/${name}`, run: `blood test packages/${name}`, covers: [`packages/${name}`],
  })),
];
const byId = new Map(checks.map((c) => [c.id, c]));
if (byId.size !== checks.length) fail("compat/checks.toml: two checks have the same id");
for (const c of checks) {
  if (!c.id || !c.covers?.length || !c.run === !c.manual) fail(`compat/checks.toml: ${c.id ?? "a check"} needs an id, covers, and either run or manual`);
}

/** The folder of a package and those of all the packages it depends on, and what builds their native parts. */
function closure(folder: string, seen = new Set<string>()): Set<string> {
  if (seen.has(folder)) return seen;
  seen.add(folder);
  const manifest = `${folder}/package.blood`;
  if (!existsSync(join(ROOT, manifest))) return seen;
  const text = read(manifest);
  if (text.includes('"vendor/')) seen.add("tools/build_deps.ts");
  seen.add("package.lock");
  for (const [, path] of text.matchAll(/\.Path\s*\{\s*path:\s*"([^"]+)"/g)) closure(posix.join(folder, path), seen);
  return seen;
}

/** Names the committed content that a result is about. It survives a rebase, which a commit does not. */
const keys = new Map<string, string>();
function keyOf(check: Check): string {
  let key = keys.get(check.id);
  if (key) return key;
  const all = [...check.covers.reduce((seen, path) => closure(path, seen), new Set<string>())].sort();
  // Of a folder and something in it, only the folder: for both, git would tell about the inner one alone.
  const paths = all.filter((path) => !all.some((other) => path.startsWith(`${other}/`)));
  const entries = git("ls-tree", "HEAD", "--", ...paths).split("\n");
  const found = new Set(entries.map((line) => line.split("\t")[1]));
  const missing = paths.filter((p) => !found.has(p));
  const env = Object.entries(check.env ?? {}).map(([name, value]) => `${name}=${value}`).sort();
  // A new file or package that is not committed yet has no content to compare with.
  key = missing.length ? `uncommitted: ${missing.join(", ")}` : new Bun.CryptoHasher("sha256").update([check.run ?? check.manual, ...env, ...entries].join("\n")).digest("hex").slice(0, 16);
  keys.set(check.id, key);
  return key;
}

// ---------- the results

const fileOf = (platform: string) => `${RESULTS}/${platform}.json`;
const load = (platform: string): Results => (existsSync(join(ROOT, fileOf(platform))) ? JSON.parse(read(fileOf(platform))) : {});

function stateOf(check: Check, platform: string, result?: Result): State {
  if (check.not_on?.[platform.split("-")[0]]) return "n/a";
  if (!result) return "never";
  if (result.key !== keyOf(check)) return "stale";
  return result.ok ? "pass" : "fail";
}

/** Why nothing can be recorded now, if so. Results of other checks do not count as changes. */
function unclean(commit: string): string | undefined {
  if (git("rev-parse", "HEAD") !== commit) return "another commit was checked out meanwhile";
  const changed = git("status", "--porcelain", "--untracked-files=all", "--", ".", `:!${RESULTS}`);
  return changed ? `there are uncommitted changes:\n${changed}` : undefined;
}

let versions: Record<string, string> | undefined;
function record(check: Check, commit: string, result: { ok: boolean; by?: string; note?: string }): void {
  if (keyOf(check).startsWith("uncommitted")) fail(`${check.id} was not recorded: what it covers is not all in the commit (${keyOf(check)})`);
  versions ??= Object.fromEntries(["blood", "clang"].map((t) => [t, capture([t, "--version"], ROOT)?.split("\n")[0].trim() ?? "missing"]));
  const all = load(HERE); // read again, so that two runs at a time do not undo each other's
  all[check.id] = { ...result, commit: commit.slice(0, 12), key: keyOf(check), date: new Date().toISOString().slice(0, 10), tools: { ...versions, bun: Bun.version } };
  mkdirSync(join(ROOT, RESULTS), { recursive: true });
  const sorted = Object.fromEntries(Object.entries(all).filter(([id]) => byId.has(id)).sort(([a], [b]) => (a < b ? -1 : 1)));
  writeFileSync(join(ROOT, fileOf(HERE)), JSON.stringify(sorted, null, 2) + "\n");
}

// ---------- the verbs

function status(): void {
  const others = existsSync(join(ROOT, RESULTS)) ? readdirSync(join(ROOT, RESULTS)).map((f) => f.replace(/\.json$/, "")) : [];
  const columns = [...new Set([...platforms, ...others])];
  const results = columns.map(load);
  console.log(`| Check | ${columns.join(" | ")} |\n|---|${columns.map(() => "---|").join("")}`);
  for (const check of checks) {
    const cells = columns.map((platform, i) => {
      const result = results[i][check.id];
      const state = stateOf(check, platform, result);
      if (state === "n/a" || state === "never") return state;
      const was = `${result.ok ? "passed" : "failed"} ${result.date} at ${result.commit.slice(0, 7)}`;
      return state === "pass" ? `pass, ${result.date}` : state === "fail" ? `**FAIL**, ${result.date}` : `**stale**, ${was}`;
    });
    console.log(`| \`${check.id}\`: ${check.about} | ${cells.join(" | ")} |`);
  }
  console.log();
  columns.forEach((platform, i) => {
    const count: Partial<Record<State, number>> = {};
    for (const c of checks) {
      const state = stateOf(c, platform, results[i][c.id]);
      count[state] = (count[state] ?? 0) + 1;
    }
    console.log(`- ${platform}: ${Object.entries(count).map(([state, n]) => `${n} ${state}`).join(", ")}`);
  });
  for (const c of checks) for (const [os, why] of Object.entries(c.not_on ?? {})) console.log(`- \`${c.id}\` is not for ${os}: ${why}`);
}

function due(): { check: Check; state: State }[] {
  const results = load(HERE);
  return checks.map((check) => ({ check, state: stateOf(check, HERE, results[check.id]) })).filter(({ state }) => state !== "pass" && state !== "n/a");
}

/** Its output goes to a file. True when it ended with 0 in time. */
function execute(check: Check, log: string): Promise<boolean> {
  const [name, ...words] = check.run!.split(" ");
  // `blood build` calls the program what it is told, also on Windows, where one without .exe cannot be started.
  const args = words.map((word, i) => (words[i - 1] === "-o" ? program(word) : word));
  const cwd = join(ROOT, check.cwd ?? ".");
  const out = openSync(log, "w");
  // Blood builds slower on Windows: the parts of dev_proof, which build many times, took up to four times as long there.
  const minutes = (check.minutes ?? 10) * (WINDOWS ? 4 : 1);
  // Of a program in a folder, the file; anything else is looked up in PATH.
  const command = name.includes("/") ? join(cwd, program(name)) : name;
  return new Promise((done) => {
    const child = spawn(command, args, {
      cwd, stdio: ["ignore", out, out], windowsHide: true,
      detached: !WINDOWS, // its own process group, to end all of it
      env: {
        ...process.env, SDL_AUDIO_DRIVER: "dummy", BLOOD_NO_VERDICT_CACHE: "1", SAUSAGE_HOME: ROOT,
        ...(WINDOWS && { BLOOD_TEST_TIMEOUT_MS: "300000" }), // of one test: those with a disk in memory (std.sim) took 30 times as long there
        ...check.env,
      },
    });
    let late = false;
    const timer = setTimeout(() => {
      late = true;
      if (WINDOWS) Bun.spawnSync(["taskkill", "/PID", `${child.pid}`, "/T", "/F"], { stdout: "ignore", stderr: "ignore" });
      else process.kill(-child.pid!, constants.signals.SIGKILL);
    }, minutes * 60_000);
    const end = (ok: boolean, why?: string) => {
      clearTimeout(timer);
      if (why) writeFileSync(out, `\ncompat: ${why}\n`);
      closeSync(out);
      done(ok);
    };
    child.on("error", (e) => end(false, `cannot run ${command}: ${e.message}`));
    child.on("exit", (code) => end(code === 0 && !late, late ? `stopped after ${minutes} minutes` : undefined));
  });
}

function find(id: string): Check {
  const check = byId.get(id);
  if (check) return check;
  const near = checks.filter((c) => c.id.includes(id)).map((c) => c.id);
  fail(`there is no check ${id}${near.length ? `; did you mean ${near.join(", ")}?` : ""}`, 2);
}

async function runChecks(ids: string[], all: boolean): Promise<void> {
  const wanted = ids.length ? ids.map(find) : all ? checks : due().map((d) => d.check);
  const possible = wanted.filter((c) => !c.not_on?.[OS]);
  const commit = git("rev-parse", "HEAD");
  const dirty = unclean(commit);
  if (dirty) console.log(`Nothing will be recorded: ${dirty}\n`);
  mkdirSync(LOGS, { recursive: true });
  const failed: string[] = [];
  for (const check of possible.filter((c) => c.run)) {
    const log = join(LOGS, `${check.id.replace(":", "-")}.log`);
    const start = performance.now();
    const ok = await execute(check, log);
    console.log(`${ok ? "pass" : "FAIL"}  ${check.id}  ${((performance.now() - start) / 1000).toFixed(1)} s`);
    if (!ok) {
      failed.push(check.id);
      console.log(`${readFileSync(log, "utf8").trimEnd().split("\n").slice(-15).map((l) => `      ${l.length > 300 ? `${l.slice(0, 300)}...` : l}`).join("\n")}\n      all of it: ${log}`);
    }
    if (dirty) continue;
    const now = unclean(commit);
    if (now) fail(`\n${check.id} was not recorded, and the rest did not run: ${now}`);
    record(check, commit, { ok });
  }
  for (const c of possible.filter((c) => c.manual)) console.log(`look  ${c.id}: ${c.manual}\n      then: bun tools/compat.ts pass ${c.id} --by NAME`);
  if (!dirty) console.log(`\nresults are in ${fileOf(HERE)}; commit them`);
  if (failed.length) fail(`${failed.length} failed: ${failed.join(", ")}`);
}

const { values, positionals } = parseArgs({
  options: { all: { type: "boolean" }, by: { type: "string" }, note: { type: "string" } },
  allowPositionals: true,
});
const [verb = "status", ...ids] = positionals;
if (verb === "status") status();
else if (verb === "next") for (const { check, state } of due()) console.log(`${state.padEnd(5)}  ${check.id}${check.manual ? "  (by hand)" : ""}`);
else if (verb === "run") await runChecks(ids, values.all ?? false);
else if (verb === "pass" || verb === "fail") {
  if (ids.length !== 1 || !values.by) fail(`usage: compat.ts ${verb} ID --by NAME [--note TEXT]`, 2);
  const check = find(ids[0]);
  if (!check.manual) fail(`${check.id} is not checked by hand: use compat.ts run ${check.id}`, 2);
  if (check.not_on?.[OS]) fail(`${check.id} is not for ${OS}: ${check.not_on[OS]}`, 2);
  const commit = git("rev-parse", "HEAD");
  const dirty = unclean(commit);
  if (dirty) fail(`not recorded: ${dirty}`);
  record(check, commit, { ok: verb === "pass", by: values.by, note: values.note });
} else fail("usage: compat.ts [status | next | run [ID...] [--all] | pass ID --by NAME | fail ID --by NAME]", 2);
