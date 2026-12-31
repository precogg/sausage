#!/usr/bin/env bun
/**
 * The releases of the engine: keep its version the same in all files that name it, and pack it.
 *
 *     bun tools/release.ts check            whether they agree, and whether this version is still free
 *     bun tools/release.ts bump 0.0.2       write a new version into all of them
 *     bun tools/release.ts package          the archive of this version for this system, in build/release or --out DIR
 *                                           --container builds it in Debian 11, as for a real release on Linux, and tries it there without playing;
 *                                           with --untried it only builds, and `verify ARCHIVE --container` does the rest.
 *                                           --pull takes the images from ghcr.io (ADR 0111) and builds none
 *     bun tools/release.ts verify ARCHIVE   install it into an empty folder, and make, test, build and play games with it
 *     bun tools/release.ts site FOLDER      add the archives in build/release, or --out DIR, to the files of sausage-engine.org in FOLDER
 *     bun tools/release.ts candidate        have GitHub build and test a candidate of what is on main, and publish nothing
 *     bun tools/release.ts ship RUN 0.0.2   publish that candidate when its run is green, and wait until it is out
 *     bun tools/release.ts publish --run ID --version X.Y.Z
 *                                           what publish.yml runs for `ship`: verify the candidate and publish it (tag last, idempotent)
 *
 * VERSION is the source. Right after the tag vX.Y.Z, main gets the next version, so that no checkout passes for a release.
 * See docs/decisions/0104-releases-versioning-and-installation.md.
 */
import { existsSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { basename, dirname, join, resolve } from "node:path";
import { parseArgs } from "node:util";
import { inContainer } from "./lib/container";
import { TARGET, archiveName, packageRelease, verifyThirdParty } from "./lib/package";
import { publishRelease, realPublishDeps } from "./lib/publish";
import { ROOT, capture, fail } from "./lib/run";
import { candidate, realShipDeps, ship } from "./lib/ship";
import { addToSite } from "./lib/site";
import { verifyRelease } from "./lib/verify";
import { PLAIN } from "./lib/versions";

const VERSION = "VERSION";
const CLI = "packages/cli/src/version.blood";
const WORKSPACE = "workspace.blood";
const LOCK = "package.lock";
const LICENSE = "packages/core/licenses/blood.txt";

/** Files with a version of Blood and its SHA-256. */
const FETCHED = [["tools/release/Dockerfile", /^ARG BLOOD=(.*)$/m], ["tools/ci/Dockerfile", /^ARG BLOOD=(.*)$/m], [".github/actions/windows-setup/action.yml", /^ {8}BLOOD: (.*)$/m], ["tools/mac.ts", /^const BLOOD = "(.*)";$/m]] as const;

const ENGINE_LINE = /^(pub const ENGINE_VERSION: str = ")([^"]*)(")/m;
const BLOOD_LINE = /^(pub const BLOOD_TOOLCHAIN: str = ")([^"]*)(")/m;
const TOOLCHAIN_LINE = /^(\s*toolchain: ")([^"]*)(")/m;
/** The package's own version: those of its dependencies are further in. */
const PACKAGE_LINE = /^( {4}version: ")([^"]*)(")/m;

const manifestsOf = (root: string): string[] =>
  readdirSync(join(root, "packages")).sort().map((name) => `packages/${name}/package.blood`).filter((path) => existsSync(join(root, path)));

/** Everything that does not agree in the repository in `root`. */
export function check(root: string): string[] {
  const errors: string[] = [];
  const read = (path: string) => (existsSync(join(root, path)) ? readFileSync(join(root, path), "utf8").replaceAll("\r\n", "\n") : "");
  const version = read(VERSION).trim();
  if (!PLAIN.test(version)) return [`${VERSION}: this is no version: "${version}". Write three numbers, as 0.0.1`];
  const expect = (path: string, line: RegExp, wanted: string, fix: string) => {
    const found = read(path).match(line)?.[2];
    if (found !== wanted) errors.push(`${path}: ${found === undefined ? "it names no version" : `it says ${found}`}, not ${wanted}. ${fix}`);
  };
  const again = `Run \`bun tools/release.ts bump ${version}\``;
  expect(CLI, ENGINE_LINE, version, again);
  for (const path of manifestsOf(root)) expect(path, PACKAGE_LINE, version, again);

  const blood = read(WORKSPACE).match(TOOLCHAIN_LINE)?.[2];
  if (!blood) errors.push(`${WORKSPACE}: it pins no version of Blood`);
  else {
    expect(CLI, BLOOD_LINE, blood, again);
    const field = (entry: string, key: string) => entry.match(new RegExp(`^\\s*${key}: "([^"]*)"`, "m"))?.[1];
    const own = [...read(LOCK).matchAll(/^ {4}LockedDep \{\n[^]*?^ {4}\}/gm)].map((m) => m[0]).filter((entry) => field(entry, "url") === "https://github.com/anomalyco/blood.git");
    const wanted = `refs/tags/v${blood}`;
    const commit = own.filter((entry) => field(entry, "ref") === wanted).map((entry) => field(entry, "commit"))[0];
    for (const entry of own) {
      // What only another package of Blood's needs has no ref, and is of the same commit.
      const ref = field(entry, "ref");
      if (ref === undefined ? commit === undefined || field(entry, "commit") !== commit : ref !== wanted) {
        errors.push(`${LOCK}: Blood's package ${field(entry, "name")} is of ${ref ?? `commit ${field(entry, "commit")}`}, not ${wanted}. Run \`blood pkg update\``);
      }
    }
    const told = read(LICENSE).match(/^Blood (\S+)/)?.[1];
    if (told !== blood) errors.push(`${LICENSE}: it is of Blood ${told ?? "(no version)"}, not ${blood}. Write it again (docs/ARCHITECTURE.md, 3.1)`);
  }

  for (const [path, line] of FETCHED) {
    const found = read(path).match(line)?.[1];
    if (blood && existsSync(join(root, path)) && found !== blood) errors.push(`${path}: it fetches Blood ${found ?? "(no version)"}, not ${blood}. Change the version and its SHA-256`);
  }

  const tagged = capture(["git", "rev-parse", "--verify", "--quiet", `refs/tags/v${version}^{commit}`], root);
  if (tagged && tagged !== capture(["git", "rev-parse", "HEAD"], root)) errors.push(`${VERSION}: v${version} is released already, from ${tagged.slice(0, 12)}. Run \`bun tools/release.ts bump\` with the next version`);
  return errors;
}

/** Writes the version into each file, and the pin of workspace.blood into the CLI. Returns the files that changed. */
export function bump(root: string, version: string): string[] {
  if (!PLAIN.test(version)) throw new Error(`this is no version: "${version}". Write three numbers, as 0.0.2`);
  const blood = readFileSync(join(root, WORKSPACE), "utf8").match(TOOLCHAIN_LINE)?.[2];
  if (!blood) throw new Error(`${WORKSPACE} pins no version of Blood`);
  // All of them are worked out before the first is written.
  const next = new Map([[VERSION, `${version}\n`]]);
  const put = (path: string, line: RegExp, value: string) => {
    const text = next.get(path) ?? readFileSync(join(root, path), "utf8");
    if (!line.test(text)) throw new Error(`${path} has no line for its version`);
    next.set(path, text.replace(line, (_, before, _old, after) => `${before}${value}${after}`));
  };
  put(CLI, ENGINE_LINE, version);
  put(CLI, BLOOD_LINE, blood);
  for (const path of manifestsOf(root)) put(path, PACKAGE_LINE, version);
  const changed = [...next].filter(([path, text]) => !existsSync(join(root, path)) || readFileSync(join(root, path), "utf8") !== text);
  for (const [path, text] of changed) writeFileSync(join(root, path), text);
  return changed.map(([path]) => path);
}

const USAGE = `usage: bun tools/release.ts check | bump X.Y.Z
       bun tools/release.ts package [--out DIR] [--dirty] [--container [--untried] [--pull] | --verify [--any-glibc] [--no-gpu]]
       bun tools/release.ts verify ARCHIVE [--container [--pull] | [--any-glibc] [--no-gpu] [--keep]]
       bun tools/release.ts site SITE_FOLDER [--out DIR]
       bun tools/release.ts candidate | ship RUN_ID X.Y.Z
       bun tools/release.ts publish --run RUN_ID --version X.Y.Z [--repo OWNER/REPO]`;

function versions(): void {
  verifyThirdParty(ROOT);
  const errors = check(ROOT);
  for (const e of errors) console.error(`error: ${e}`);
  if (errors.length) fail(`${errors.length} error${errors.length > 1 ? "s" : ""} in the versions`);
}

/** The words after the verb. Exits when there are others than `allowed`, or more than `most` without a name. */
function wordsOf(args: string[], allowed: Record<string, { type: "string" | "boolean" }>, most: number) {
  try {
    const { values, positionals } = parseArgs({ args, options: allowed, allowPositionals: true });
    if (positionals.length === most) return { values: values as Record<string, string | boolean | undefined>, given: positionals };
  } catch (e) {
    console.error(`error: ${(e as Error).message}`);
  }
  return fail(USAGE, 2);
}

const TRY = { "any-glibc": { type: "boolean" }, "no-gpu": { type: "boolean" }, keep: { type: "boolean" } } as const;

async function tryOut(archive: string, values: Record<string, string | boolean | undefined>): Promise<void> {
  const failed = await verifyRelease(archive, { anyGlibc: values["any-glibc"] === true, keep: values.keep === true, gpu: values["no-gpu"] !== true });
  if (failed.length) fail(`${failed.length} of the checks failed`);
  console.log("the archive is good");
}

async function main(verb: string | undefined, args: string[]): Promise<void> {
  switch (verb) {
    case "check":
      wordsOf(args, {}, 0);
      versions();
      return console.log(`all files say ${readFileSync(join(ROOT, VERSION), "utf8").trim()}`);
    case "bump": {
      const { given } = wordsOf(args, {}, 1);
      console.log(`${bump(ROOT, given[0].replace(/^v/, "")).length} files changed`);
      return main("check", []);
    }
    case "package": {
      const { values } = wordsOf(args, { out: { type: "string" }, dirty: { type: "boolean" }, container: { type: "boolean" }, untried: { type: "boolean" }, pull: { type: "boolean" }, verify: { type: "boolean" }, ...TRY }, 0);
      versions();
      const out = resolve(String(values.out ?? join(ROOT, "build/release")));
      if ((values.untried || values.pull) && !values.container) fail(USAGE, 2);
      if (values.container) return inContainer(ROOT, out, { only: values.untried ? "make" : undefined, pull: values.pull === true });
      const made = packageRelease(ROOT, out, values.dirty === true);
      console.log(`${made.path}\n${made.files} files, ${(made.size / 1e6).toFixed(1)} MB, sha256 ${made.sha256}`);
      return values.verify ? tryOut(made.path, values) : undefined;
    }
    case "verify": {
      const { values, given } = wordsOf(args, { ...TRY, container: { type: "boolean" }, pull: { type: "boolean" } }, 1);
      const archive = resolve(given[0]);
      if (values.pull && !values.container) fail(USAGE, 2);
      if (!values.container) return tryOut(archive, values);
      // The container looks for the archive of the commit in the folder.
      const name = archiveName(readFileSync(join(ROOT, VERSION), "utf8").trim(), TARGET);
      if (!existsSync(archive) || basename(archive) !== name) fail(`error: ${archive} is not the ${name} of this commit`, 2);
      return inContainer(ROOT, dirname(archive), { only: "try", pull: values.pull === true });
    }
    case "site": {
      const { values, given } = wordsOf(args, { out: { type: "string" } }, 1);
      versions();
      const now = addToSite(ROOT, resolve(String(values.out ?? join(ROOT, "build/release"))), resolve(given[0]));
      return console.log(`the latest release is ${now.version}, and the list has number ${now.sequence}`);
    }
    case "candidate":
      wordsOf(args, {}, 0);
      return void candidate(ROOT, check(ROOT), realShipDeps(ROOT));
    case "ship": {
      const { given } = wordsOf(args, {}, 2);
      return void ship(given[0], given[1], realShipDeps(ROOT));
    }
    case "publish": {
      const { values } = wordsOf(args, { run: { type: "string" }, version: { type: "string" }, repo: { type: "string" } }, 0);
      const runId = String(values.run ?? "").trim();
      const version = String(values.version ?? "").trim();
      const repo = String(values.repo ?? process.env.GITHUB_REPOSITORY ?? "").trim();
      const ref = String(process.env.GITHUB_REF ?? "").trim();
      if (!runId || !version || !repo) fail(USAGE, 2);
      const res = publishRelease(
        {
          runId,
          version,
          repo,
          ref,
          root: ROOT,
          githubOutput: process.env.GITHUB_OUTPUT,
          stepSummary: process.env.GITHUB_STEP_SUMMARY,
          checkVersions: check,
        },
        realPublishDeps(repo),
      );
      return console.log(`published ${res.tag} from ${res.headSha.slice(0, 12)} (state=${res.resumedState}, site_sha=${res.siteSha.slice(0, 12)})`);
    }
    default:
      fail(USAGE, 2);
  }
}

if (import.meta.main) {
  const [verb, ...args] = process.argv.slice(2);
  await main(verb, args).catch((e) => fail(`error: ${(e as Error).message}`, 2));
}
