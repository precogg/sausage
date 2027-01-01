/** What `release.ts candidate` and `ship` refuse, start and say (ADR 0111). Nothing here talks to GitHub. Run with `bun test ./tools/ship.test.ts`. */
import { afterAll, expect, test } from "bun:test";
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import type { RunInfo } from "./lib/publish";
import { type ShipDeps, type StartedRun, candidate, nextOf, ship } from "./lib/ship";

const root = mkdtempSync(join(tmpdir(), "ship-"));
afterAll(() => rmSync(root, { recursive: true, force: true }));
mkdirSync(join(root, "docs"));
const files = (version: string, upgrade: string) => {
  writeFileSync(join(root, "VERSION"), `${version}\n`);
  writeFileSync(join(root, "docs/UPGRADE.md"), upgrade);
};
const NOTES = "# Upgrading\n\n## 0.0.2\n\nNothing.\n\n## 0.0.1\n";
const [A, B] = ["a".repeat(40), "b".repeat(40)];

type World = { status: string; branch: string; here: string; there: string; run: Partial<RunInfo>; made: string; runs: StartedRun[]; shows: StartedRun[]; passes: boolean };
function world(change: Partial<World> = {}) {
  const w: World = { status: "", branch: "main", here: A, there: A, run: {}, made: "0.0.2\n", runs: [{ id: 5, head_sha: B, html_url: "u5" }], shows: [{ id: 9, head_sha: A, html_url: "u9" }], passes: true, ...change };
  const [started, said]: [unknown[], string[]] = [[], []];
  let waits = 0;
  const deps: ShipDeps = {
    git: (...args) => {
      const all = args.join(" ");
      if (args[0] === "fetch") return "";
      if (args[0] === "status") return w.status;
      if (all === "rev-parse --abbrev-ref HEAD") return w.branch;
      if (all === "rev-parse HEAD") return w.here;
      if (all === "rev-parse FETCH_HEAD") return w.there;
      if (all === `show ${A}:VERSION`) return w.made;
      throw new Error(`git ${all}`);
    },
    getRun: (id) => ({ id: Number(id), path: ".github/workflows/release.yml", event: "workflow_dispatch", head_branch: "main", head_sha: A, status: "completed", conclusion: "success", run_attempt: 1, ...w.run }),
    // The new run shows up only after a while.
    runsOf: () => (started.length && waits >= 2 ? [...w.shows, ...w.runs] : w.runs),
    start: (workflow, inputs) => void started.push([workflow, inputs]),
    watch: () => w.passes,
    wait: () => void waits++,
    log: (line) => void said.push(line),
  };
  return { deps, started, said };
}

test("a candidate is started from main as it is on GitHub, and tells how to ship it", () => {
  files("0.0.2", NOTES);
  const w = world();
  expect(candidate(root, [], w.deps).id).toBe(9);
  expect(w.started).toEqual([["release.yml", {}]]);
  expect(w.said.join("\n")).toContain("bun tools/release.ts ship 9 0.0.2");
});

test("what is not on main, does not agree or has no notes starts no candidate", () => {
  const refused = (change: Partial<World>, why: string, errors: string[] = []) => {
    const w = world(change);
    expect(() => candidate(root, errors, w.deps)).toThrow(why);
    expect(w.started).toEqual([]);
  };
  files("0.0.2", NOTES);
  refused({ status: " M VERSION" }, "not committed");
  refused({ branch: "fix/x" }, "the branch fix/x");
  refused({ branch: "HEAD" }, "no branch");
  refused({ there: B }, "Pull or push first");
  refused({}, "package.lock: old", ["package.lock: old"]);
  files("0.0.2", NOTES.replace("## 0.0.2", "## 0.0.20"));
  refused({}, 'no section "## 0.0.2"');
});

test("a candidate of another commit, two at once and one that never shows up are told", () => {
  files("0.0.2", NOTES);
  expect(() => candidate(root, [], world({ shows: [{ id: 9, head_sha: B, html_url: "u9" }] }).deps)).toThrow("main moved");
  expect(() => candidate(root, [], world({ shows: [{ id: 9, head_sha: A, html_url: "u9" }, { id: 8, head_sha: A, html_url: "u8" }] }).deps)).toThrow("more than once");
  expect(() => candidate(root, [], world({ shows: [] }).deps)).toThrow("does not show up");
});

test("a green candidate is shipped, and the next version is named", () => {
  const w = world();
  ship("7", "0.0.2", w.deps);
  expect(w.started).toEqual([["publish.yml", { run: "7", version: "0.0.2" }]]);
  expect(w.said.join("\n")).toContain("release.ts bump 0.0.3");
  expect([nextOf("0.0.9"), nextOf("1.2.10")]).toEqual(["0.0.10", "1.2.11"]);
});

test("nothing is published for a wrong number or version, or a run that is not a green candidate", () => {
  const refused = (id: string, version: string, change: Partial<World>, why: string) => {
    const w = world(change);
    expect(() => ship(id, version, w.deps)).toThrow(why);
    expect(w.started).toEqual([]);
  };
  refused("x", "0.0.2", {}, "no number of a run");
  refused("7", "v0.0.2", {}, "no version");
  refused("7", "0.0.3", {}, "made 0.0.2, not 0.0.3");
  refused("7", "0.0.2", { run: { conclusion: "failure" } }, "not green");
  refused("7", "0.0.2", { run: { status: "in_progress", conclusion: null } }, "not green");
  refused("7", "0.0.2", { run: { path: ".github/workflows/ci.yml" } }, "not .github/workflows/release.yml");
  refused("7", "0.0.2", { run: { head_branch: "x" } }, "not main");
});

test("publishing that fails says that the same command goes on", () => {
  const w = world({ passes: false });
  expect(() => ship("7", "0.0.2", w.deps)).toThrow("run the same command again");
  expect(w.said.join("\n")).not.toContain("is out");
});
