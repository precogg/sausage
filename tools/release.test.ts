/** What release.ts checks and writes, on small made-up repositories. Run with `bun test ./tools/release.test.ts`. */
import { afterAll, expect, test } from "bun:test";
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { bump, check } from "./release";

const folders: string[] = [];
afterAll(() => folders.forEach((f) => rmSync(f, { recursive: true, force: true })));

const dep = (name: string, url: string, ref: string, commit: string) =>
  `    LockedDep {\n      name: "${name}"\n      url: "${url}"\n      version: "0.1.0"\n${ref && `      ref: "${ref}"\n`}      commit: "${commit}"\n    }\n`;
const BLOOD = "https://github.com/anomalyco/blood.git";
const GOOD: Record<string, string> = {
  VERSION: "0.0.1\n",
  "workspace.blood": 'Workspace {\n    members: []\n    toolchain: "0.0.24"\n}\n',
  "package.lock": `Lock {\n  deps: [\n${dep("other", "https://example.org/other.git", "refs/tags/v7", "a1")}${dep("color", BLOOD, "", "b2")}${dep("toml", BLOOD, "refs/tags/v0.0.24", "b2")}  ]\n}\n`,
  "packages/core/licenses/blood.txt": "Blood 0.0.24 (https://example.org)\n",
  "packages/cli/src/version.blood": 'pub const ENGINE_VERSION: str = "0.0.1"\npub const BLOOD_TOOLCHAIN: str = "0.0.24"\n',
  "packages/core/package.blood": 'Package {\n    name: "core"\n    version: "0.0.1"\n}\n',
  "packages/cli/package.blood": 'Package {\n    name: "cli"\n    version: "0.0.1"\n    deps: [\n        Dep { name: "x", version: "3.0.0" }\n    ]\n}\n',
};

function repo(files: Record<string, string> = {}): string {
  const root = mkdtempSync(join(tmpdir(), "release-"));
  folders.push(root);
  for (const [path, text] of Object.entries({ ...GOOD, ...files })) {
    mkdirSync(dirname(join(root, path)), { recursive: true });
    writeFileSync(join(root, path), text);
  }
  git(root, "init", "-q");
  return root;
}
function git(root: string, ...args: string[]): void {
  const done = Bun.spawnSync(["git", "-c", "user.name=T", "-c", "user.email=t@example.org", "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false", ...args], { cwd: root });
  if (done.exitCode !== 0) throw new Error(done.stderr.toString());
}

test("files that agree have no errors", () => expect(check(repo())).toEqual([]));

test.each([
  ["VERSION", "v0.0.1\n", "no version"],
  ["VERSION", "0.01.0\n", "no version"],
  ["packages/core/package.blood", GOOD["packages/core/package.blood"].replace("0.0.1", "0.1.0"), "it says 0.1.0, not 0.0.1"],
  ["packages/core/package.blood", "Package {}\n", "it names no version"],
  ["packages/cli/src/version.blood", GOOD["packages/cli/src/version.blood"].replace("0.0.1", "0.0.2"), "it says 0.0.2"],
  ["packages/cli/src/version.blood", GOOD["packages/cli/src/version.blood"].replace("0.0.24", "0.0.23"), "it says 0.0.23, not 0.0.24"],
  ["package.lock", GOOD["package.lock"].replace(dep("color", BLOOD, "", "b2"), "").replace("v0.0.24", "v0.0.23"), "package toml is of refs/tags/v0.0.23"],
  ["package.lock", GOOD["package.lock"].replace('"b2"', '"c3"'), "package color is of commit c3"],
  ["packages/core/licenses/blood.txt", "Blood 0.0.23\n", "it is of Blood 0.0.23"],
  ["workspace.blood", "Workspace {}\n", "pins no version of Blood"],
  ["tools/release/Dockerfile", "FROM x\nARG BLOOD=0.0.23\n", "it fetches Blood 0.0.23, not 0.0.24"],
  ["tools/ci/Dockerfile", "FROM x\nARG BLOOD=0.0.23\n", "it fetches Blood 0.0.23, not 0.0.24"],
  [".github/actions/windows-setup/action.yml", "      env:\n        BLOOD: 0.0.23\n", "it fetches Blood 0.0.23, not 0.0.24"],
  ["tools/mac.ts", 'const BLOOD = "0.0.23";\n', "it fetches Blood 0.0.23, not 0.0.24"],
])("%s that is wrong is the one error", (path, text, words) => {
  const errors = check(repo({ [path]: text }));
  expect(errors).toHaveLength(1);
  expect(errors[0]).toStartWith(`${path}: `);
  expect(errors[0]).toContain(words);
});

test("a version is free until its tag is on another commit", () => {
  const root = repo();
  git(root, "add", "-A");
  git(root, "commit", "-qm", "one");
  expect(check(root)).toEqual([]);
  git(root, "tag", "-a", "v0.0.1", "-m", "release");
  expect(check(root)).toEqual([]);
  git(root, "commit", "-qm", "two", "--allow-empty");
  expect(check(root)).toHaveLength(1);
  expect(check(root)[0]).toContain("released already");
  bump(root, "0.0.2");
  expect(check(root)).toEqual([]);
});

test("a bump changes the engine's version, the CLI's pin of Blood, and nothing else", () => {
  const root = repo({ "packages/cli/src/version.blood": GOOD["packages/cli/src/version.blood"].replace("0.0.24", "0.0.1") });
  expect(bump(root, "1.2.3").sort()).toEqual(["VERSION", "packages/cli/package.blood", "packages/cli/src/version.blood", "packages/core/package.blood"]);
  expect(check(root)).toEqual([]);
  expect(readFileSync(join(root, "packages/cli/package.blood"), "utf8")).toBe(GOOD["packages/cli/package.blood"].replace("0.0.1", "1.2.3"));
  expect(bump(root, "1.2.3")).toEqual([]);
});

test("a bump that cannot be done writes nothing", () => {
  const root = repo({ "packages/core/package.blood": "Package {}\n" });
  expect(() => bump(root, "0.0.2")).toThrow("packages/core/package.blood");
  expect(() => bump(root, "0.0")).toThrow("no version");
  expect(readFileSync(join(root, "VERSION"), "utf8")).toBe("0.0.1\n");
});
