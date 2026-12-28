/**
 * The two commands of a maintainer for a release (ADR 0111): `candidate` starts release.yml, and `ship` starts publish.yml for one green run of it.
 * They look first at what would fail later. What counts is still checked by `release.ts publish`, on GitHub.
 */
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { type RunInfo, assertValidRun } from "./publish";
import { capture } from "./run";
import { PLAIN } from "./versions";

export type StartedRun = { id: number; head_sha: string; html_url: string };
export type ShipDeps = {
  /** What git prints. Throws when it fails. */
  git: (...args: string[]) => string;
  getRun: (id: string) => RunInfo;
  /** The runs of a workflow that somebody started by hand on main, the newest first. */
  runsOf: (workflow: string) => StartedRun[];
  start: (workflow: string, inputs: Record<string, string>) => void;
  /** Shows a run until it ends, and says whether it passed. */
  watch: (id: number) => boolean;
  wait: () => void;
  log: (line: string) => void;
};

const LOOKS = 30;

/** Starts a workflow on main and finds its run, as GitHub does not say which one it is. */
function startAndFind(deps: ShipDeps, workflow: string, inputs: Record<string, string>): StartedRun {
  const before = Math.max(0, ...deps.runsOf(workflow).map((r) => r.id));
  deps.start(workflow, inputs);
  for (let i = 0; i < LOOKS; i++) {
    const now = deps.runsOf(workflow).filter((r) => r.id > before);
    if (now.length > 1) throw new Error(`${workflow} was started more than once just now: ${now.map((r) => r.html_url).join(", ")}. Look which one is yours`);
    if (now.length) return now[0];
    deps.wait();
  }
  throw new Error(`${workflow} was started, but its run does not show up. Look at \`gh run list --workflow ${workflow}\` before you start it again`);
}

/** Starts a candidate of what is on main. `errors` are those of `release.ts check`. */
export function candidate(root: string, errors: string[], deps: ShipDeps): StartedRun {
  if (deps.git("status", "--porcelain")) throw new Error("there are changes that are not committed. Commit them, or put them away with `git stash`");
  const branch = deps.git("rev-parse", "--abbrev-ref", "HEAD");
  if (branch !== "main") throw new Error(`this is ${branch === "HEAD" ? "no branch" : `the branch ${branch}`}, and candidates are made of main`);
  deps.git("fetch", "--quiet", "--tags", "origin", "main");
  const [here, there] = [deps.git("rev-parse", "HEAD"), deps.git("rev-parse", "FETCH_HEAD")];
  if (here !== there) throw new Error(`main is ${here.slice(0, 12)} here and ${there.slice(0, 12)} on GitHub. Pull or push first`);
  if (errors.length) throw new Error(`the versions do not agree:\n${errors.join("\n")}`);
  const version = readFileSync(join(root, "VERSION"), "utf8").trim();
  const upgrade = join(root, "docs/UPGRADE.md");
  const sections = existsSync(upgrade) ? readFileSync(upgrade, "utf8").split(/\r?\n/) : [];
  if (!sections.some((line) => line.trimEnd() === `## ${version}`)) throw new Error(`docs/UPGRADE.md has no section "## ${version}". Say there what a game has to change`);

  const run = startAndFind(deps, "release.yml", {});
  deps.log(`the candidate of ${version} from ${here.slice(0, 12)}: ${run.html_url}`);
  if (run.head_sha !== here) throw new Error(`main moved while it was started: the run is of ${run.head_sha.slice(0, 12)}. Cancel it, or ship it if that is what you want`);
  deps.log(`when it is green: bun tools/release.ts ship ${run.id} ${version}`);
  return run;
}

/** The version that main gets after this one. */
export const nextOf = (version: string): string => version.replace(/\d+$/, (n) => String(Number(n) + 1));

/** Publishes a green candidate. After a failure the same command goes on where it stopped. */
export function ship(runId: string, version: string, deps: ShipDeps): StartedRun {
  if (!/^[1-9]\d*$/.test(runId)) throw new Error(`"${runId}" is no number of a run. \`release.ts candidate\` tells it`);
  if (!PLAIN.test(version)) throw new Error(`this is no version: "${version}". Write three numbers, as 0.0.2`);
  const of = deps.getRun(runId);
  assertValidRun(of, runId);
  deps.git("fetch", "--quiet", "origin", of.head_sha);
  const made = deps.git("show", `${of.head_sha}:VERSION`).trim();
  if (made !== version) throw new Error(`run ${runId} made ${made}, not ${version}`);

  deps.log(`publishing ${version} from ${of.head_sha.slice(0, 12)}. The run's summary has the table of compat.ts for that commit. Look at it, and at the last dev_proof`);
  const run = startAndFind(deps, "publish.yml", { run: runId, version });
  deps.log(run.html_url);
  if (!deps.watch(run.id)) throw new Error(`publishing failed: ${run.html_url}. When its cause is gone, run the same command again: it goes on where it stopped`);
  deps.log(`${version} is out. Now, on main: bun tools/release.ts bump ${nextOf(version)}, and a section "## ${nextOf(version)}" in docs/UPGRADE.md`);
  return run;
}

export function realShipDeps(root: string): ShipDeps {
  const must = (cmd: string[]): string => {
    const out = capture(cmd, root);
    if (out === undefined) throw new Error(`failed: ${cmd.join(" ")}`);
    return out;
  };
  // `gh` fills in the repository of this checkout.
  const api = (path: string) => JSON.parse(must(["gh", "api", `repos/{owner}/{repo}/actions/${path}`]));
  return {
    git: (...args) => must(["git", ...args]),
    getRun: (id) => api(`runs/${id}`),
    runsOf: (workflow) => api(`workflows/${workflow}/runs?event=workflow_dispatch&branch=main&per_page=20`).workflow_runs,
    start: (workflow, inputs) => void must(["gh", "workflow", "run", workflow, "--ref", "main", ...Object.entries(inputs).flatMap(([k, v]) => ["-f", `${k}=${v}`])]),
    watch: (id) => Bun.spawnSync(["gh", "run", "watch", String(id), "--exit-status", "--compact"], { cwd: root, stdin: "ignore", stdout: "inherit", stderr: "inherit" }).exitCode === 0,
    wait: () => Bun.sleepSync(2000),
    log: (line) => console.log(line),
  };
}
