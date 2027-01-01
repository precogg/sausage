/** What the images of our Linux jobs are named by, and what a build of them sees (ADR 0111). Run with `bun test ./tools/images.test.ts`. */
import { afterAll, expect, test } from "bun:test";
import { appendFileSync, cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { IMAGES, type ImageKey, recipeHash, refOf } from "./lib/images";
import { RECIPE_FILES } from "./lib/dep_stamps";
import { ROOT } from "./lib/run";

const KEYS = Object.keys(IMAGES) as ImageKey[];
const folders: string[] = [];
afterAll(() => folders.forEach((f) => rmSync(f, { recursive: true, force: true })));

/** Everything that some image is made of, in a folder of its own. */
function copy(): string {
  const root = mkdtempSync(join(tmpdir(), "images-"));
  folders.push(root);
  for (const path of new Set(["workspace.blood", ...KEYS.flatMap((k) => [IMAGES[k].dockerfile, ...IMAGES[k].files, ...IMAGES[k].folders])])) {
    mkdirSync(dirname(join(root, path)), { recursive: true });
    cpSync(join(ROOT, path), join(root, path), { recursive: true });
  }
  return root;
}

test("a build sees only what counts for its name", () => {
  const seen = readFileSync(join(ROOT, ".dockerignore"), "utf8").split(/\r?\n/).filter((l) => l && !l.startsWith("#"));
  expect(seen[0]).toBe("*");
  const wanted = new Set(KEYS.flatMap((k) => [...IMAGES[k].files, ...IMAGES[k].folders]));
  expect(seen.slice(1).sort()).toEqual([...wanted].map((p) => `!${p}`).sort());
  for (const path of RECIPE_FILES) expect(wanted.has(path)).toBe(true);
});

test("each change gives new names to the images that it goes into, and to no other", () => {
  const before = Object.fromEntries(KEYS.map((k) => [k, recipeHash(ROOT, k)]));
  const changed = (change: (root: string) => void): ImageKey[] => {
    const root = copy();
    change(root);
    return KEYS.filter((k) => recipeHash(root, k) !== before[k]);
  };
  const more = (path: string) => (root: string) => appendFileSync(join(root, path), "\n");
  const edit = (path: string, from: string | RegExp, to: string) => (root: string) => {
    const text = readFileSync(join(root, path), "utf8");
    expect(text.replace(from, to)).not.toBe(text);
    writeFileSync(join(root, path), text.replace(from, to));
  };
  expect(changed(() => {})).toEqual([]);
  expect(changed(more("tools/ci/Dockerfile"))).toEqual(["ci"]);
  expect(changed(more("tools/release/Dockerfile"))).toEqual(["maker", "player"]);
  expect(changed(more("tools/build_deps.ts"))).toEqual(["ci", "maker"]);
  expect(changed(more("package.lock"))).toEqual(["ci"]);
  expect(changed((root) => writeFileSync(join(root, "packages/jolt/csrc/new.h"), ""))).toEqual(["ci", "maker"]);
  expect(changed(edit("workspace.blood", /toolchain: "[^"]*"/, 'toolchain: "9.9.9"'))).toEqual(["ci"]);
  expect(changed(edit("workspace.blood", "members: [", 'members: [\n        "packages/new",'))).toEqual([]);
});

test("names are ones that a registry takes", () => {
  for (const key of KEYS) expect(refOf(ROOT, key)).toMatch(/^ghcr\.io\/precogg\/sausage-[a-z-]+:[0-9a-f]{16}$/);
});
