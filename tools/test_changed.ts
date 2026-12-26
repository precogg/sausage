#!/usr/bin/env bun
/**
 * Test the packages that a change can reach, and no others.
 *
 *     bun tools/test_changed.ts                    since this branch left origin/main, with what is not committed
 *     bun tools/test_changed.ts --base HEAD        only what is not committed
 *     bun tools/test_changed.ts --list             say which packages, and test nothing
 *     bun tools/test_changed.ts -- -k snapshot     the rest goes to `blood test`
 *
 * On a branch that someone else merges, this is enough. Whoever merges runs all of `blood test` once for a batch. See docs/decisions/0056-testing-what-changed.md.
 */
import { existsSync, readFileSync } from "node:fs";
import { join, posix } from "node:path";
import { parseArgs } from "node:util";
import { ROOT, capture, fail, run } from "./lib/run";

const read = (path: string) => readFileSync(join(ROOT, path), "utf8");
const git = (...args: string[]) => capture(["git", ...args], ROOT) ?? fail(`git ${args.join(" ")} failed`);
const lines = (text: string) => text.split("\n").filter(Boolean);

/** No test reads these. Of everything else outside of the packages, nobody knows who does, so it reaches all of them. */
const REACHES_NOTHING = /^(docs|compat|games)\/|^tools\/(?!build_deps|lib\/)|^[^/]*\.md$|^\.gitignore$/;
const SOURCE = /\.(blood|c|cpp|h|ts|toml)$/;

const members = [...read("workspace.blood").matchAll(/^\s*"([^"]+)"/gm)].map((m) => m[1]);

/**
 * What each package uses: the dependencies in its manifest, and every package whose folder its files name. Tests read fonts
 * and templates of packages that they do not depend on, and C files include each other's headers. Lines of comments do not count.
 */
function usesOf(): Map<string, Set<string>> {
  const uses = new Map(members.map((m) => [m, new Set<string>()]));
  for (const file of lines(git("ls-files", "--cached", "--others", "--exclude-standard", "--", ...members))) {
    const owner = memberOf(file);
    if (!owner || !SOURCE.test(file) || !existsSync(join(ROOT, file))) continue;
    // A line that is only a comment names a file for people.
    const text = read(file).replace(/^\s*\/\/.*$/gm, "");
    if (file === `${owner}/package.blood`) for (const [, path] of text.matchAll(/path:\s*"([^"]+)"/g)) uses.get(owner)!.add(posix.join(owner, path));
    for (const m of members) if (m !== owner && (text.includes(`${m}/`) || text.includes(`../${posix.basename(m)}/`))) uses.get(owner)!.add(m);
  }
  return uses;
}

/** The package a file is in: the innermost, should one be inside another. */
function memberOf(file: string): string | undefined {
  return members.filter((m) => file.startsWith(`${m}/`)).sort((a, b) => b.length - a.length)[0];
}

/** A test in packages/cli compares this game with the template. */
const SPINE_EXAMPLE = "examples/fireflies/";

/** The packages with a changed file, and all that use one of those, however indirectly. */
function reachedBy(changed: string[]): string[] {
  const reached = new Set<string>();
  for (const file of changed) {
    const member = file.startsWith(SPINE_EXAMPLE) ? "packages/cli" : memberOf(file);
    if (member) reached.add(member);
    else if (!REACHES_NOTHING.test(file)) {
      console.log(`${file} is in no package, so all of them are tested`);
      return members;
    }
  }
  const uses = usesOf();
  for (let before = -1; before !== reached.size; ) {
    before = reached.size;
    for (const [m, used] of uses) if ([...used].some((u) => reached.has(u))) reached.add(m);
  }
  return members.filter((m) => reached.has(m));
}

const { values, positionals } = parseArgs({
  options: { base: { type: "string", default: "origin/main" }, list: { type: "boolean" } },
  allowPositionals: true,
});
const base = capture(["git", "merge-base", "HEAD", values.base!], ROOT) ?? fail(`there is no common commit with ${values.base}; name another with --base`, 2);
// Without renames, a moved file counts in both places.
const changed = [...new Set([...lines(git("diff", "--name-only", "--no-renames", base)), ...lines(git("ls-files", "--others", "--exclude-standard"))])];
const reached = reachedBy(changed);
console.log(`${changed.length} changed files reach ${reached.length} of ${members.length} packages${reached.length ? `: ${reached.join(" ")}` : ""}`);
if (changed.some((f) => /^(games|examples\/fireflies)\//.test(f) || memberOf(f))) console.log("Games are not among them: run `sausage test` in the game's folder.");
// Blood refuses to test packages of which none has a test, such as those whose library not everybody builds.
const some = reached.some((m) => capture(["git", "grep", "--untracked", "-lE", '^test "', "--", m], ROOT));
if (reached.length && !some) console.log("None of them has a test.");
if (!values.list && some) run(["blood", "test", ...(reached.length === members.length ? [] : reached), ...positionals], { cwd: ROOT });
