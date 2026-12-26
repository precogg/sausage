/** What clean_caches.ts would delete and what it leaves alone, on made-up caches in a folder of its own. Run with `bun test tools`. */
import { afterAll, beforeEach, expect, test } from "bun:test";
import { existsSync, lstatSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, realpathSync, renameSync, rmSync, statSync, symlinkSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { type Machine, cacheFolder, judge, look, readMachine, remove } from "./clean_caches";

// Only Linux says which process uses what, so only there is anything deleted.
const linux = test.skipIf(process.platform !== "linux");

const TOP = realpathSync(mkdtempSync(join(tmpdir(), "caches-")));
afterAll(() => rmSync(TOP, { recursive: true, force: true }));

const QUIET: Machine = { mounts: ["/"], planned: ["/"], used: new Map(), hidden: [] };
const KEY = "0123456789abcdef0123456789abcdef";
let root: string, cache: string, checkout: string, count = 0;
beforeEach(() => {
  root = join(TOP, `${count++}`);
  cache = join(root, "cache");
  checkout = join(root, "worktrees/one");
  mkdirSync(join(root, "worktrees"), { recursive: true });
  for (const folder of ["ws", "locks", "pkgs/some_package"]) mkdirSync(join(cache, "v1", folder), { recursive: true });
});

const entry = (key = KEY) => join(cache, "v1/ws", key);
/** A cache as Blood 0.0.23 makes it, of a checkout that is not there. */
function made(key = KEY, change: Record<string, unknown> = {}): void {
  mkdirSync(join(entry(key), "f36/k2"), { recursive: true });
  writeFileSync(join(entry(key), "f36/k2/objects"), "x".repeat(100_000));
  const origin = { version: 1, kind: 0, slot: null, physical_path: checkout, file_id: { dev: statSync(TOP).dev, low: 7, high: 0 }, birth: { sec: 1, nsec: 2 } };
  writeFileSync(join(entry(key), "origin"), JSON.stringify({ ...origin, ...change }));
  writeFileSync(join(cache, "v1/locks", `${key}.lock`), "");
}
const verdict = (machine: Machine | undefined = QUIET) => judge(cache, KEY, machine);
const quiet = () => QUIET;

linux("the cache of a checkout that is gone is deleted, and nothing else", () => {
  made();
  const other = "f".repeat(32);
  made(other, { physical_path: join(root, "worktrees"), slot: "two" });
  expect(verdict()).toMatchObject({ verdict: "delete", checkout, path: entry() });
  expect(verdict().bytes).toBeGreaterThanOrEqual(100_000);
  expect(look(cache, QUIET).find((e) => e.key === other)).toMatchObject({ verdict: "keep", slot: "two" });
  expect(remove(cache, other, quiet)).toBe("the checkout is there");
  expect(remove(cache, KEY, quiet)).toBeUndefined();
  expect(readdirSync(join(cache, "v1/ws"))).toEqual([other]);
  expect(readdirSync(join(cache, "v1/locks")).sort()).toEqual([`${KEY}.lock`, `${other}.lock`]);
  expect(existsSync(join(cache, "v1/pkgs/some_package"))).toBe(true);
});

linux("a checkout that comes back between the list and the deletion keeps its cache", () => {
  made();
  expect(verdict().verdict).toBe("delete");
  mkdirSync(checkout);
  expect(remove(cache, KEY, quiet)).toBe("the checkout is there");
  expect(existsSync(join(entry(), "f36/k2/objects"))).toBe(true);
});

linux("an origin that Blood 0.0.23 would not have written is unknown", () => {
  const origins: [string, RegExp][] = [
    ["", /cannot be read/], ["null", /version/], ["[]", /version/],
    ...([
      [{ version: 2 }, /version 2/], [{ kind: 1 }, /not as Blood/], [{ slot: 3 }, /not as Blood/], [{ file_id: {} }, /not as Blood/], [{ more: 1 }, /not as Blood/],
      [{ physical_path: "worktrees/one" }, /no usable path/], [{ physical_path: `${root}/x/../y` }, /no usable path/], [{ physical_path: `${root}/x/` }, /no usable path/],
      [{ physical_path: `${root}/a\nb` }, /no usable path/], [{ physical_path: null }, /no usable path/],
    ] as [object, RegExp][]).map(([change, why]): [string, RegExp] => {
      made(KEY, change as Record<string, unknown>);
      return [readFileSync(join(entry(), "origin"), "utf8"), why];
    }),
  ];
  for (const [text, why] of origins) {
    writeFileSync(join(entry(), "origin"), text);
    expect([text, verdict()]).toMatchObject([text, { verdict: "unknown", why: expect.stringMatching(why) }]);
    expect(remove(cache, KEY, quiet)).toMatch(why);
  }
  rmSync(join(entry(), "origin"));
  expect(verdict()).toMatchObject({ verdict: "unknown", why: "it has no file `origin`" });
  writeFileSync(join(root, "elsewhere"), "{}");
  symlinkSync(join(root, "elsewhere"), join(entry(), "origin"));
  expect(verdict()).toMatchObject({ verdict: "unknown", why: "its `origin` is no plain file" });
  expect(existsSync(join(entry(), "f36/k2/objects"))).toBe(true);
});

linux("a drive that is not mounted leaves its checkouts unknown", () => {
  made();
  const mount = join(root, "worktrees");
  expect(verdict({ ...QUIET, planned: ["/", mount] })).toMatchObject({ verdict: "unknown", why: `${mount} is not mounted` });
  expect(verdict({ ...QUIET, planned: ["/", mount], mounts: ["/", mount] }).verdict).toBe("delete");
  made(KEY, { file_id: { dev: statSync(TOP).dev + 1, low: 7, high: 0 } });
  expect(verdict()).toMatchObject({ verdict: "unknown", why: expect.stringContaining("another drive") });
  // The number of a drive can be that of another one after a restart, so below these folders a mount has to be there.
  for (const path of ["/mnt/no_such_drive/one", "/media/me/no_such_drive/one"]) {
    made(KEY, { physical_path: path, file_id: { dev: statSync("/").dev, low: 7, high: 0 } });
    expect(verdict()).toMatchObject({ verdict: "unknown", why: expect.stringContaining("not mounted") });
  }
});

linux("a link or a file in the place of the checkout, or of a folder above it, leaves it unknown", () => {
  made();
  symlinkSync(join(root, "nowhere"), checkout);
  expect(verdict()).toMatchObject({ verdict: "unknown", why: `${checkout} is a link now` });
  rmSync(checkout);
  writeFileSync(checkout, "");
  expect(verdict()).toMatchObject({ verdict: "unknown", why: `${checkout} is a file now` });
  rmSync(checkout);
  renameSync(join(root, "worktrees"), join(root, "moved"));
  symlinkSync(join(root, "moved"), join(root, "worktrees"));
  expect(verdict()).toMatchObject({ verdict: "unknown", why: `${join(root, "worktrees")} is a link now` });
  mkdirSync(join(root, "moved/one"));
  expect(verdict().verdict).toBe("keep");
});

linux("links that lead out of the cache are never followed or deleted", () => {
  const precious = join(root, "precious");
  mkdirSync(precious);
  writeFileSync(join(precious, "origin"), "mine");
  symlinkSync(precious, entry());
  writeFileSync(join(cache, "v1/locks", `${KEY}.lock`), "");
  expect(verdict()).toMatchObject({ verdict: "unknown", why: `it is a link, to ${precious}` });
  expect(remove(cache, KEY, quiet)).toContain("it is a link");
  rmSync(entry());

  const inner = join(entry(), "f36/link");
  for (const target of [precious, "../../../../../precious", join(root, "not_there")]) {
    made();
    symlinkSync(target, inner);
    expect(verdict()).toMatchObject({ verdict: "unknown", why: expect.stringContaining("a link out of the cache") });
    expect(remove(cache, KEY, quiet)).toContain("a link out of the cache");
    expect(lstatSync(inner).isSymbolicLink()).toBe(true);
    rmSync(inner);
  }
  // Through a second link that is itself in the cache.
  symlinkSync(precious, join(cache, "v1/out"));
  symlinkSync(join(cache, "v1/out"), inner);
  expect(verdict()).toMatchObject({ verdict: "unknown", why: expect.stringContaining("a link out of the cache") });
  rmSync(inner);
  // One that stays in the cache goes, and what it points to stays.
  symlinkSync(join(cache, "v1/pkgs/some_package"), inner);
  expect(remove(cache, KEY, quiet)).toBeUndefined();
  expect(existsSync(join(cache, "v1/pkgs/some_package"))).toBe(true);
  expect(readFileSync(join(precious, "origin"), "utf8")).toBe("mine");
});

linux("a cache that a process uses is kept, and so is that of a checkout somebody still stands in", async () => {
  made();
  const use = async (cwd: string, prepare = () => {}) => {
    const child = Bun.spawn(["sleep", "60"], { cwd });
    try {
      prepare();
      expect(judge(cache, KEY, readMachine())).toMatchObject({ verdict: "keep", why: `in use by sleep (process ${child.pid})` });
      expect(remove(cache, KEY)).toBe(`in use by sleep (process ${child.pid})`);
    } finally {
      child.kill();
      await child.exited;
    }
  };
  await use(join(entry(), "f36"));
  mkdirSync(checkout);
  await use(checkout, () => rmSync(checkout, { recursive: true }));
  expect(verdict({ ...QUIET, hidden: ["blood (process 1)"] })).toMatchObject({ verdict: "unknown", why: expect.stringContaining("blood (process 1) runs") });
  expect(existsSync(join(entry(), "f36/k2/objects"))).toBe(true);
});

linux("Blood's own lock is respected, and has to be there", async () => {
  made();
  const lock = join(cache, "v1/locks", `${KEY}.lock`);
  const holder = Bun.spawn(["flock", lock, "sh", "-c", "echo held; read _"], { stdin: "pipe", stdout: "pipe" });
  await holder.stdout.getReader().read();
  expect(remove(cache, KEY, quiet)).toBe("Blood is opening it now");
  holder.stdin.end();
  await holder.exited;
  rmSync(lock);
  expect(remove(cache, KEY, quiet)).toContain("no lock file");
  expect(existsSync(lock)).toBe(false);
  expect(existsSync(entry())).toBe(true);
});

test("without a look at the processes nothing can go, and other names in the folder are unknown", () => {
  made();
  if (process.platform !== "win32") expect(judge(cache, KEY)).toMatchObject({ verdict: "unknown", why: expect.stringContaining("only on Linux") });
  mkdirSync(entry("something"));
  writeFileSync(entry("a".repeat(32)), "");
  for (const key of ["something", "a".repeat(32)]) expect(judge(cache, key, QUIET)).toMatchObject({ verdict: "unknown", why: expect.stringContaining("of that name or kind") });
});

linux("the command deletes only when told to, and never goes through a link to v1 or v1/ws", () => {
  made();
  const run = (...args: string[]) => {
    const done = Bun.spawnSync(["bun", join(import.meta.dir, "clean_caches.ts"), "--cache", cache, ...args]);
    return { code: done.exitCode, text: done.stdout.toString() + done.stderr.toString() };
  };
  const listed = run();
  expect(listed.code).toBe(0);
  expect(listed.text).toContain("Would be deleted with --delete: 1");
  expect(listed.text).toContain("Nothing was deleted.");
  expect(existsSync(join(entry(), "f36/k2/objects"))).toBe(true);
  expect(run("--delete").text).toContain(`deleted  ${entry()}`);
  expect(existsSync(entry())).toBe(false);

  made();
  renameSync(join(cache, "v1/ws"), join(root, "real"));
  symlinkSync(join(root, "real"), join(cache, "v1/ws"));
  expect(run("--delete")).toMatchObject({ code: 1, text: expect.stringContaining("is a link") });
  expect(existsSync(join(root, "real", KEY, "origin"))).toBe(true);
}, 60_000);

test("the cache is where Blood 0.0.23 has it", () => {
  if (process.platform === "win32") return;
  expect(cacheFolder({ HOME: "/h" })).toBe("/h/.cache/blood");
  expect(cacheFolder({ HOME: "/h", XDG_CACHE_HOME: "/x" })).toBe("/x/blood");
  expect(cacheFolder({ HOME: "/h", XDG_CACHE_HOME: "/x", BLOOD_CACHE_DIR: "/b" })).toBe("/b");
});
