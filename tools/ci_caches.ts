/**
 * Keep GitHub's caches of this repository below the 10 GB that it has for all branches together. Past that, GitHub drops what was
 * used least recently, which may be what the next run needs.
 *
 *     bun tools/ci_caches.ts newest PREFIX [--dry-run]    of this branch's caches, keep the newest of each PREFIX<part>-…
 *     bun tools/ci_caches.ts merged [--dry-run]           drop those of branches that are in main or gone, and of closed pull requests
 *
 * It needs `gh`, and in a workflow GH_TOKEN with `actions: write`. `newest` takes the branch from GITHUB_REF.
 */
import { parseArgs } from "node:util";
import { ROOT, capture, fail } from "./lib/run";

export type Cache = { id: number; key: string; ref: string; createdAt: string; sizeInBytes: number };

/** The caches of `ref` that a newer one replaces. What stands between the prefix and the next dash is the part, such as a shard. */
export function superseded(caches: Cache[], ref: string, prefix: string): Cache[] {
  const ours = caches.filter((c) => c.ref === ref && c.key.startsWith(prefix));
  const parts = Map.groupBy(ours, (c) => c.key.slice(prefix.length).split("-", 1)[0]);
  return [...parts.values()].flatMap((all) => all.sort((a, b) => Date.parse(b.createdAt) - Date.parse(a.createdAt)).slice(1));
}

/** The branch or pull request that a cache belongs to; undefined for main, which all others read, and for tags. */
export function owner(ref: string): { branch: string } | { pull: string } | undefined {
  const pull = /^refs\/pull\/(\d+)\//.exec(ref);
  if (pull) return { pull: pull[1] };
  const branch = /^refs\/heads\/(.+)$/.exec(ref)?.[1];
  return branch && branch !== "main" ? { branch } : undefined;
}

/** What `gh` prints. It stops the script when gh fails, so that no failed question passes for "gone". */
function gh(...args: string[]): string {
  const out = capture(["gh", ...args], ROOT);
  return out ?? fail(`failed: gh ${args.join(" ")}`);
}

const list = (): Cache[] => JSON.parse(gh("cache", "list", "--limit", "1000", "--json", "id,key,ref,createdAt,sizeInBytes"));

/** Whether nothing will read the caches of `ref` again. A branch with a run under way keeps them: a new one is "in main" too. */
function finished(ref: string, branches: Set<string>): boolean {
  const of = owner(ref);
  if (!of) return false;
  if ("pull" in of) return gh("api", `repos/{owner}/{repo}/pulls/${of.pull}`, "--jq", ".state") === "closed";
  if (!branches.has(of.branch)) return true;
  if (gh("api", `repos/{owner}/{repo}/compare/main...${encodeURIComponent(of.branch)}`, "--jq", ".ahead_by") !== "0") return false;
  const runs: { status: string }[] = JSON.parse(gh("run", "list", "--branch", of.branch, "--limit", "20", "--json", "status"));
  return runs.every((r) => r.status === "completed");
}

function drop(caches: Cache[], dryRun: boolean): void {
  const failed = new Set<number>();
  for (const c of caches) {
    console.log(`${dryRun ? "would drop" : "drop"} ${Math.round(c.sizeInBytes / 1e6)} MB  ${c.ref}  ${c.key}`);
    if (!dryRun && capture(["gh", "cache", "delete", String(c.id)], ROOT) === undefined) failed.add(c.id);
  }
  // Another run, or GitHub, may have dropped it first.
  const left = failed.size ? list().filter((c) => failed.has(c.id)) : [];
  if (left.length) fail(`could not drop: ${left.map((c) => c.key).join(", ")}`);
  console.log(`${caches.length} caches, ${Math.round(caches.reduce((sum, c) => sum + c.sizeInBytes, 0) / 1e6)} MB`);
}

if (import.meta.main) {
  const { positionals: [command, prefix, ...extra], values } = parseArgs({
    allowPositionals: true,
    options: { "dry-run": { type: "boolean", default: false } },
  });
  const ref = process.env.GITHUB_REF;
  if (command === "newest" && prefix && !extra.length) {
    if (!ref) fail("GITHUB_REF is not set. It names the branch, such as refs/heads/main.", 2);
    drop(superseded(list(), ref, prefix), values["dry-run"]);
  } else if (command === "merged" && !prefix) {
    const branches = new Set(gh("api", "--paginate", "repos/{owner}/{repo}/branches?per_page=100", "--jq", ".[].name").split("\n"));
    const caches = list();
    const done = new Set([...new Set(caches.map((c) => c.ref))].filter((r) => finished(r, branches)));
    drop(caches.filter((c) => done.has(c.ref)), values["dry-run"]);
  } else {
    fail("usage: bun tools/ci_caches.ts newest PREFIX | merged [--dry-run]", 2);
  }
}
