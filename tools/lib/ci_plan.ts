/** What ci.yml has to do for a change (ADR 0111, section 3): the files that changed go in, and which jobs run comes out. */
import { posix } from "node:path";
import { COST, OTHER } from "../test_shard";
import { CI, IMAGES, RELEASE } from "./images";

export type Shard = { name: string; packages: string };
/** On Windows and macOS: the packages to test, and whether voice, the installers and the tests of tools/ come too. */
export type Native = { packages: string; voice: boolean; installers: boolean; tools: boolean };
export type Plan = {
  /** The jobs of ci.yml that have to run. `ci-ok` fails when one of them did not pass, unless it is `macos`. */
  jobs: string[];
  shards: Shard[];
  native: Native;
  /** Parts of the job `checks`, beside those that it always has. */
  tools: boolean;
  site: boolean;
  guides: boolean;
  ragball: boolean;
};
export type Change = {
  event: "pull" | "main" | "all";
  changed: string[];
  /** All packages that the change reaches, and those of them that have a test. */
  reached: string[];
  tested: string[];
  /** Whether workspace.blood pins another Blood than before. */
  newBlood: boolean;
};

/** Seconds of COST that one runner of GitHub's gets through in about three minutes: run 52234688473 did all 2,200 in six parts of 140 to 244 s. */
const PER_SHARD = 330;
const MOST = 5;
/** It takes a runner's four processors for itself, as Mesa draws on them. */
const ALONE = "examples/render_proof";

const costOf = (pkg: string) => COST[posix.basename(pkg)] ?? OTHER;

/** The packages dealt out, so that every part has at least one. */
export function shardsOf(tested: string[]): Shard[] {
  const rest = tested.filter((p) => p !== ALONE).sort((a, b) => costOf(b) - costOf(a) || (a < b ? -1 : 1));
  const count = Math.min(MOST, rest.length, Math.ceil(rest.reduce((sum, p) => sum + costOf(p), 0) / PER_SHARD));
  const all = Array.from({ length: count }, () => ({ cost: 0, packages: [] as string[] }));
  for (const pkg of rest) {
    const least = all.reduce((a, b) => (b.cost < a.cost ? b : a));
    least.cost += costOf(pkg);
    least.packages.push(pkg);
  }
  const shards = all.map(({ packages }) => ({
    name: packages.length > 3 ? `${packages.slice(0, 2).map((p) => posix.basename(p)).join(", ")} and ${packages.length - 2} more` : packages.map((p) => posix.basename(p)).join(", "),
    packages: packages.join(" "),
  }));
  return tested.includes(ALONE) ? [{ name: "render_proof", packages: ALONE }, ...shards] : shards;
}

/** Packages with native tests on Windows and macOS. */
const nativeNames = [
  "jolt", "sdl3", "audio", "net", "net_dev", "steam", "runner", "runner_core", "runner_sdl", "runner_bgpu",
  "runner_sdl_bgpu", "runner_jolt", "runner_box3d", "runner_audio", "runner_baudio", "runner_blood", "box3d_dev",
];
export const NATIVE = nativeNames.map((name) => `packages/${name}`);
const RING2 = new RegExp(`^packages/(${nativeNames.join("|")}|voice_native|openxr|host|guest|voice_dev|xr_dev)/`);
/** What every platform is built, packed or installed with. */
const SHARED = /^(workspace\.blood|package\.lock|tools\/(build_deps|mac|release)\.ts|tools\/lib\/.*|tools\/licenses\/gcc-runtime\.txt|\.github\/actions\/(windows|mac)-setup\/.*|\.github\/workflows\/ci\.yml)$/;
const INSTALL = /^tools\/install\//;
const DOCS = /^docs\/|^[^/]+\.md$/;

export function planOf({ event, changed, reached, tested, newBlood }: Change): Plan {
  const all = event === "all";
  const any = (what: RegExp) => all || changed.some((f) => what.test(f));
  const nothing: Plan = { jobs: [], shards: [], native: { packages: "", voice: false, installers: false, tools: false }, tools: false, site: false, guides: false, ragball: false };
  if (!all && changed.every((f) => DOCS.test(f))) return nothing;

  const shared = any(SHARED);
  const native: Native = {
    packages: NATIVE.filter((p) => shared || reached.includes(p)).join(" "),
    voice: shared || ["packages/voice_native", "packages/voice_dev"].some((p) => reached.includes(p)),
    installers: shared || any(INSTALL),
    tools: shared,
  };
  const ragball = reached.length > 0 || any(/^games\//);
  const plan: Plan = {
    jobs: [],
    shards: shardsOf(tested),
    native,
    tools: any(/^(tools|\.github)\/|^\.dockerignore$|^packages\/cli\//),
    site: any(/^site\/|^games\/ragball\/assets\/|^VERSION$/),
    // The guides name numbers of the engine, so they are looked at whenever the command is built for Ragball.
    guides: ragball || any(/^skills\//),
    ragball,
  };
  // An image of another Dockerfile is on ghcr.io only after it is on main, so a pull request builds its own and does all in it.
  const otherImage = !all && (newBlood || changed.includes(CI));
  if (event === "pull" && otherImage) plan.jobs.push("image-check");
  else plan.jobs.push("checks", ...(plan.shards.length ? ["test"] : []));
  if (event === "main") plan.jobs.push("images", ...(otherImage || changed.includes(RELEASE) ? ["smoke"] : []));
  if (all || changed.includes(RELEASE)) plan.jobs.push("release-container");
  if (shared || any(RING2) || any(INSTALL)) plan.jobs.push("windows", "macos");
  return plan;
}

/** The newest sausage-ci with the same tools. A change to the native libraries or the packages starts from what it has. */
export const NEWEST = (blood: string) => `ghcr.io/precogg/${IMAGES.ci.name}:blood-${blood}`;
