#!/usr/bin/env bun
/**
 * What ci.yml does for this commit (ADR 0111): writes the plan into the outputs of the job `plan`, and into its summary.
 *
 *     bun tools/ci_plan.ts                  as on GitHub, by GITHUB_EVENT_NAME and GITHUB_REF
 *     bun tools/ci_plan.ts --base COMMIT    as for a pull request onto that commit, to look at
 */
import { appendFileSync } from "node:fs";
import { parseArgs } from "node:util";
import { type Change, NEWEST, planOf } from "./lib/ci_plan";
import { bloodPin, refOf } from "./lib/images";
import { changedSince, members, reachedBy, withTests } from "./lib/reach";
import { ROOT, capture, fail } from "./lib/run";

const { base: asked } = parseArgs({ options: { base: { type: "string" } } }).values;
const event = asked ? "pull_request" : process.env.GITHUB_EVENT_NAME;
const onMain = process.env.GITHUB_REF === "refs/heads/main";

/** The newest commit that this workflow passed on main and that is in this one, so that a push that was skipped or failed is tested with the next. */
function lastGreen(): string | undefined {
  const out = capture(["gh", "api", `repos/${process.env.GITHUB_REPOSITORY}/actions/workflows/ci.yml/runs?branch=main&status=success&per_page=20`, "--jq", ".workflow_runs[].head_sha"], ROOT);
  if (out === undefined) console.log("cannot ask GitHub for the last run that passed");
  return out?.split("\n").filter(Boolean).find((sha) => capture(["git", "merge-base", "--is-ancestor", sha, "HEAD"], ROOT) !== undefined);
}

const base = asked ?? (event === "pull_request" ? process.env.BASE_SHA || fail("BASE_SHA is not set", 2) : event === "push" ? lastGreen() : undefined);
const changed = base ? (changedSince(base) ?? (asked || event === "pull_request" ? fail(`there is no common commit with ${base}`, 2) : undefined)) : undefined;
const reached = changed ? reachedBy(changed) : members;
const pinThen = base && capture(["git", "show", `${base}:workspace.blood`], ROOT)?.match(/^\s*toolchain: "([^"]*)"/m)?.[1];
const change: Change = {
  event: event === "pull_request" ? "pull" : "all", changed: changed ?? [], reached, tested: withTests(reached),
  newBlood: changed !== undefined && pinThen !== bloodPin(ROOT),
};
if (changed && event === "push") change.event = "main";
const plan = planOf(change);
// Whatever runs on main brings its images there first.
if (onMain && plan.jobs.length && !plan.jobs.includes("images")) plan.jobs.push("images");

/** The digest of sausage-ci for jobs that do not wait for `images`. */
function image(): string {
  if (!plan.jobs.includes("checks") || plan.jobs.includes("images")) return "";
  for (const ref of [refOf(ROOT, "ci"), NEWEST(bloodPin(ROOT))]) {
    const digest = capture(["docker", "buildx", "imagetools", "inspect", ref, "--format", "{{.Manifest.Digest}}"], ROOT);
    if (digest?.startsWith("sha256:")) return `${ref.slice(0, ref.lastIndexOf(":"))}@${digest}`;
    console.log(`${ref} is not there`);
  }
  // Such as on a branch with another Dockerfile that somebody runs by hand.
  if (asked) return "";
  return fail("ghcr.io has no image for this checkout: images.yml pushes it from main. Open a pull request, which builds its own");
}

const outputs = { jobs: plan.jobs, shards: plan.shards, native: plan.native, checks: { tools: plan.tools, site: plan.site, guides: plan.guides, ragball: plan.ragball }, image: image() };
const text = [
  changed ? `${changed.length} files changed since ${base!.slice(0, 12)}, and reach ${reached.length} of ${members.length} packages` : "Everything is tested",
  `jobs: ${plan.jobs.join(", ") || "none, as only documents changed"}`,
  ...plan.shards.map((s) => `test: ${s.packages}`),
  ...(plan.jobs.includes("windows") ? [`Windows and macOS: ${JSON.stringify(plan.native)}`] : []),
  ...(outputs.image ? [`image: ${outputs.image}`] : []),
];
console.log(text.join("\n"));
if (process.env.GITHUB_OUTPUT) appendFileSync(process.env.GITHUB_OUTPUT, Object.entries(outputs).map(([k, v]) => `${k}=${typeof v === "string" ? v : JSON.stringify(v)}\n`).join(""));
if (process.env.GITHUB_STEP_SUMMARY) appendFileSync(process.env.GITHUB_STEP_SUMMARY, `${text.map((l) => `- ${l}`).join("\n")}\n`);
