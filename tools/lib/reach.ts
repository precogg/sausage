/** Which packages a change can reach (ADR 0056). `tools/test_changed.ts` tests them here, and `tools/ci_plan.ts` on GitHub. */
import { existsSync, readFileSync } from "node:fs";
import { join, posix } from "node:path";
import { ROOT, capture, fail } from "./run";

const read = (path: string) => readFileSync(join(ROOT, path), "utf8");
const git = (...args: string[]) => capture(["git", ...args], ROOT) ?? fail(`git ${args.join(" ")} failed`);
const lines = (text: string) => text.split("\n").filter(Boolean);

/**
 * No test of a package reads these. Of everything else outside of the packages, nobody knows who does, so it reaches all of them. What
 * of tools/ is left builds the native libraries that the tests link.
 */
const REACHES_NOTHING = /^(docs|compat|games|site|skills|\.github)\/|^tools\/(?!build_deps\.ts$|lib\/(dep_stamps|sources|licenses|run)\.ts$)|^[^/]*\.md$|^\.(git|docker)ignore$/;
const SOURCE = /\.(blood|c|cpp|h|ts|toml)$/;

export const members = [...read("workspace.blood").matchAll(/^\s*"([^"]+)"/gm)].map((m) => m[1]);

/**
 * What each package uses: the dependencies in its manifest, and every package whose folder its files name. Tests read fonts
 * and templates of packages that they do not depend on, and C files include each other's headers. Lines of comments do not count.
 */
function usesOf(): Map<string, Set<string>> {
  // Vendored workspace members depend on one another by package name.
  const byName = new Map<string, string>();
  for (const member of members) {
    const name = read(`${member}/package.blood`).match(/\bPackage\s*\{\s*name:\s*"([^"]+)"/)?.[1];
    if (name) byName.set(name, member);
  }
  const uses = new Map(members.map((m) => [m, new Set<string>()]));
  for (const file of lines(git("ls-files", "--cached", "--others", "--exclude-standard", "--", ...members))) {
    const owner = memberOf(file);
    if (!owner || !SOURCE.test(file) || !existsSync(join(ROOT, file))) continue;
    // A line that is only a comment names a file for people.
    const text = read(file).replace(/^\s*\/\/.*$/gm, "");
    if (file === `${owner}/package.blood`) {
      for (const [, path] of text.matchAll(/path:\s*"([^"]+)"/g)) uses.get(owner)!.add(posix.join(owner, path));
      for (const [, name] of text.matchAll(/\bDep\s*\{\s*name:\s*"([^"]+)"/g)) {
        const member = byName.get(name);
        if (member) uses.get(owner)!.add(member);
      }
    }
    for (const m of members) if (m !== owner && (text.includes(`${m}/`) || text.includes(`../${posix.basename(m)}/`))) uses.get(owner)!.add(m);
  }
  return uses;
}

/** The package a file is in: the innermost, should one be inside another. */
export function memberOf(file: string): string | undefined {
  return members.filter((m) => file.startsWith(`${m}/`)).sort((a, b) => b.length - a.length)[0];
}

/** A test in packages/cli compares this game with the template. */
const SPINE_EXAMPLE = "examples/fireflies/";

/** The packages with a changed file, and all that use one of those, however indirectly. */
export function reachedBy(changed: string[], say: (line: string) => void = console.log): string[] {
  const reached = new Set<string>();
  for (const file of changed) {
    const member = file.startsWith(SPINE_EXAMPLE) ? "packages/cli" : memberOf(file);
    if (member) reached.add(member);
    else if (!REACHES_NOTHING.test(file)) {
      say(`${file} is in no package, so all of them are tested`);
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

/** Those of `packages` that have a test. Blood refuses to test packages of which none has one. */
export function withTests(packages: string[]): string[] {
  if (!packages.length) return [];
  const files = lines(capture(["git", "grep", "--untracked", "-lE", '^test "', "--", ...packages], ROOT) ?? "");
  const have = new Set(files.map(memberOf));
  return packages.filter((m) => have.has(m));
}

/** The files that differ from the last commit in common with `base`, also those in no commit; undefined when there is none in common. */
export function changedSince(base: string): string[] | undefined {
  const common = capture(["git", "merge-base", "HEAD", base], ROOT);
  if (!common) return undefined;
  // Without renames, a moved file counts in both places.
  return [...new Set([...lines(git("diff", "--name-only", "--no-renames", common)), ...lines(git("ls-files", "--others", "--exclude-standard"))])];
}
