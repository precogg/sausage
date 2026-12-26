#!/usr/bin/env bun
/**
 * List the caches that Blood keeps of checkouts that are gone, and delete them when told to.
 *
 *     bun tools/clean_caches.ts                 list them, and delete nothing
 *     bun tools/clean_caches.ts --delete        delete those that the list says it would
 *     bun tools/clean_caches.ts --cache DIR     look at this cache, not at the one that Blood uses in this shell
 *
 * Since 0.0.23 Blood keeps what it makes of a checkout in <cache>/v1/ws/KEY, and not in the checkout's .blood. `git worktree
 * remove` leaves it there, and `blood cache prune` does not count it. Blood wants to clear these folders itself from 0.0.24
 * on: when it does, delete this script, its test and the check `clean-caches`.
 *
 * Only folders in v1/ws are ever deleted, and only when it is certain that nobody can want them: see `judge`. Everything in
 * doubt is listed as unknown and stays. The .blood folders that older versions left in the checkouts are listed too, for
 * information: this script cannot delete them.
 */
import { dlopen } from "bun:ffi";
import { type Stats, closeSync, constants, lstatSync, openSync, readFileSync, readdirSync, readlinkSync, realpathSync, rmSync, statSync } from "node:fs";
import { homedir } from "node:os";
import { dirname, isAbsolute, join, normalize, resolve } from "node:path";
import { parseArgs } from "node:util";
import { ROOT, WINDOWS, capture, fail } from "./lib/run";

/** What Blood 0.0.23 writes into the file `origin` of each cache. KEY follows from the path and the slot. */
type Origin = { slot: string | null; physical_path: string; file_id: { dev: number } };
/** What else has a say: what is mounted, what /etc/fstab would mount, and what the running processes use. */
export type Machine = { mounts: string[]; planned: string[]; used: Map<string, string>; hidden: string[] };
export type Entry = { key: string; path: string; checkout?: string; slot?: string; bytes: number; verdict: "delete" | "keep" | "unknown"; why: string };

/** Drives come and go below these. */
const DRIVES = ["/media", "/mnt", "/run/media", "/Volumes"];

const inside = (path: string, folder: string) => path === folder || path.startsWith(folder === "/" ? "/" : `${folder}/`);
const codeOf = (e: unknown) => (e as NodeJS.ErrnoException).code;

/** What `f` gives, or undefined when there is no such file. Other errors are the caller's. */
function there<T>(f: () => T): T | undefined {
  try {
    return f();
  } catch (e) {
    if (codeOf(e) !== "ENOENT") throw e;
  }
}

// ---------- which caches can go

/** The origin of a cache, or why it cannot be told. Anything that 0.0.23 would not have written is not taken for an origin. */
function originOf(folder: string): Origin | string {
  const file = join(folder, "origin");
  const stat = there(() => lstatSync(file));
  if (!stat) return "it has no file `origin`";
  if (!stat.isFile()) return "its `origin` is no plain file";
  let o: any;
  try {
    o = JSON.parse(readFileSync(file, "utf8"));
  } catch {
    return "its `origin` cannot be read";
  }
  if (o?.version !== 1) return `its \`origin\` has version ${o?.version}, and this script knows version 1`;
  const known = Object.keys(o).sort().join() === "birth,file_id,kind,physical_path,slot,version" && o.kind === 0
    && (o.slot === null || typeof o.slot === "string") && Number.isSafeInteger(o.file_id?.dev);
  if (!known) return "its `origin` is not as Blood 0.0.23 writes it";
  const path = o.physical_path;
  if (typeof path !== "string" || !isAbsolute(path) || normalize(path) !== path || /[\0-\x1f]|.\/$/.test(path)) return "its `origin` names no usable path";
  return o;
}

/** Why it is not certain that a checkout which is not to be found was removed. Undefined when it is certain. */
function doubtOf({ physical_path: path, file_id }: Origin, machine: Machine): string | undefined {
  // The last folder on the way that is there. The path had no links when Blood wrote it down.
  let last = lstatSync("/");
  let at = "";
  for (const part of path.split("/").slice(1)) {
    at += `/${part}`;
    const stat = there(() => lstatSync(at));
    if (!stat) break;
    if (stat.isSymbolicLink()) return `${at} is a link now`;
    if (!stat.isDirectory()) return `${at} is a file now`;
    last = stat;
  }
  const missing = machine.planned.find((mount) => mount !== "/" && inside(path, mount) && !machine.mounts.includes(mount));
  if (missing) return `${missing} is not mounted`;
  const drives = DRIVES.find((root) => inside(path, root));
  if (drives && !machine.mounts.some((mount) => mount !== drives && inside(mount, drives) && inside(path, mount))) return `it was below ${drives}, on a drive that is not mounted`;
  if (last.dev !== file_id.dev) return "it was on another drive than the one that is there now";
}

/** The size of a folder on the disk, and what in it leads out of the cache, if anything. */
export function measure(folder: string, cache: string): { bytes: number; leads?: string } {
  const { dev } = lstatSync(folder);
  const seen = new Set<number>();
  let bytes = 0;
  let leads: string | undefined;
  const visit = (path: string, stat: Stats) => {
    if (stat.dev !== dev) return void (leads ??= `${path} is another drive`);
    if (stat.nlink > 1 && !stat.isDirectory()) {
      if (seen.has(stat.ino)) return;
      seen.add(stat.ino);
    }
    bytes += (stat.blocks ?? 0) * 512;
    if (stat.isSymbolicLink()) {
      const target = there(() => readlinkSync(path));
      if (target === undefined) return;
      const to = resolve(dirname(path), target);
      if (!inside(to, cache) || !inside(there(() => realpathSync(to)) ?? to, cache)) leads ??= `${path} is a link out of the cache, to ${target}`;
    } else if (stat.isDirectory()) {
      // A cache in use changes while it is measured.
      for (const name of there(() => readdirSync(path)) ?? []) {
        const inner = there(() => lstatSync(join(path, name)));
        if (inner) visit(join(path, name), inner);
      }
    }
  };
  visit(folder, lstatSync(folder));
  return { bytes, leads };
}

/** What to do with <cache>/v1/ws/KEY, and why. `cache` has no links in it. Without a machine, nothing can be deleted. */
export function judge(cache: string, key: string, machine?: Machine): Entry {
  const path = join(cache, "v1/ws", key);
  const entry: Entry = { key, path, bytes: 0, verdict: "unknown", why: "" };
  const unknown = (why: string): Entry => ({ ...entry, why });
  const keep = (why: string): Entry => ({ ...entry, verdict: "keep", why });
  try {
    const stat = lstatSync(path);
    if (stat.isSymbolicLink()) return unknown(`it is a link, to ${readlinkSync(path)}`);
    if (!stat.isDirectory() || !/^[0-9a-f]{32}$/.test(key)) return unknown("Blood 0.0.23 makes nothing of that name or kind here");
    const { bytes, leads } = measure(path, cache);
    entry.bytes = bytes;
    const origin = originOf(path);
    if (typeof origin === "string") return unknown(origin);
    entry.checkout = origin.physical_path;
    entry.slot = origin.slot ?? undefined;
    if (there(() => statSync(origin.physical_path))?.isDirectory()) return keep("the checkout is there");
    if (!machine) return unknown("the checkout is not there, but only on Linux can this script see who still uses the cache");
    for (const [used, by] of machine.used) if (inside(used, path) || inside(used, origin.physical_path)) return keep(`in use by ${by}`);
    const doubt = doubtOf(origin, machine);
    if (doubt) return unknown(doubt);
    if (leads) return unknown(leads);
    if (machine.hidden.length) return unknown(`${machine.hidden[0]} runs, and this script may not see what it uses`);
    return { ...entry, verdict: "delete", why: "the checkout is gone" };
  } catch (e) {
    return unknown(`it cannot be looked at (${codeOf(e) ?? e})`);
  }
}

/** The caches in <cache>/v1/ws, the largest first. */
export function look(cache: string, machine?: Machine): Entry[] {
  return readdirSync(join(cache, "v1/ws")).map((key) => judge(cache, key, machine)).sort((a, b) => b.bytes - a.bytes);
}

/** Deletes a cache, if it still can go. Blood's own lock on it is held meanwhile. Gives the reason when it stays. */
export function remove(cache: string, key: string, machine = readMachine): string | undefined {
  // Not made when it is missing: Blood makes one for each cache, and this script leaves v1/locks alone.
  const lock = there(() => openSync(join(cache, "v1/locks", `${key}.lock`), constants.O_RDWR | constants.O_NOFOLLOW));
  if (lock === undefined) return "it has no lock file, which Blood always makes";
  try {
    if (!tryLock(lock)) return "Blood is opening it now";
    const { path, verdict, why } = judge(cache, key, machine());
    if (verdict !== "delete") return why;
    // The origin goes last: what an interrupted run leaves behind still says whose it was.
    for (const name of readdirSync(path)) if (name !== "origin") rmSync(join(path, name), { recursive: true });
    rmSync(path, { recursive: true });
  } finally {
    closeSync(lock); // and with it the lock
  }
}

/** Takes the kind of lock that Blood takes on the file. False when somebody has it. */
function tryLock(fd: number): boolean {
  const LOCK_EX = 2, LOCK_NB = 4;
  const libc = dlopen("libc.so.6", { flock: { args: ["int", "int"], returns: "int" } });
  try {
    return libc.symbols.flock(fd, LOCK_EX | LOCK_NB) === 0;
  } finally {
    libc.close();
  }
}

// ---------- this machine

/** Undefined where the processes cannot be seen this way, which is everywhere but on Linux. */
export function readMachine(): Machine | undefined {
  if (process.platform !== "linux") return undefined;
  const fields = (file: string, nth: number) => (there(() => readFileSync(file, "utf8")) ?? "").split("\n").filter((line) => line && !line.startsWith("#"))
    .map((line) => (line.trim().split(/\s+/)[nth] ?? "").replace(/\\([0-7]{3})/g, (_, code) => String.fromCharCode(parseInt(code, 8)))).filter((path) => path.startsWith("/"));
  const used = new Map<string, string>();
  const hidden: string[] = [];
  for (const pid of readdirSync("/proc").filter((name) => /^\d+$/.test(name))) {
    let name = "";
    const by = () => `${name} (process ${pid})`;
    // A file that was deleted has this behind its name.
    const note = (path: string) => path.startsWith("/") && used.set(path.replace(/ \(deleted\)$/, ""), by());
    try {
      name = readFileSync(`/proc/${pid}/comm`, "utf8").trim();
      for (const link of ["cwd", "exe"]) note(readlinkSync(`/proc/${pid}/${link}`));
      for (const fd of readdirSync(`/proc/${pid}/fd`)) {
        const path = there(() => readlinkSync(`/proc/${pid}/fd/${fd}`));
        if (path) note(path);
      }
      for (const line of readFileSync(`/proc/${pid}/maps`, "utf8").split("\n")) if (line.includes("/")) note(line.slice(line.indexOf("/")));
    } catch (e) {
      // It has ended, or is a part of the kernel or somebody else's. Only a Blood that hides matters.
      if (/^blood/.test(name) && !["ENOENT", "ESRCH"].includes(codeOf(e)!)) hidden.push(by());
    }
  }
  return { mounts: fields("/proc/self/mountinfo", 4), planned: fields("/etc/fstab", 1), used, hidden };
}

/** Where Blood 0.0.23 keeps its cache, by the environment. */
export function cacheFolder(env: Record<string, string | undefined> = process.env): string {
  if (env.BLOOD_CACHE_DIR) return env.BLOOD_CACHE_DIR;
  if (WINDOWS) return join(env.LOCALAPPDATA ?? fail("LOCALAPPDATA is not set; name the cache with --cache"), "blood/cache");
  return join(env.XDG_CACHE_HOME || join(env.HOME ?? homedir(), ".cache"), "blood");
}

/** The .blood folders in this repository's checkouts, by checkout. */
function oldFolders(): { checkout: string; count: number; bytes: number }[] {
  const checkouts = (capture(["git", "worktree", "list", "--porcelain"], ROOT) ?? "").split("\n").flatMap((line) => /^worktree (.+)$/.exec(line)?.[1] ?? []);
  return checkouts.map((checkout) => {
    let count = 0, bytes = 0;
    const visit = (folder: string) => {
      let inner;
      try {
        inner = readdirSync(folder, { withFileTypes: true });
      } catch {
        return; // gone meanwhile, or not ours to read
      }
      for (const e of inner) {
        const path = join(folder, e.name);
        // A checkout inside another is in the list itself.
        if (!e.isDirectory() || [".git", "node_modules"].includes(e.name) || checkouts.includes(path)) continue;
        if (e.name !== ".blood") visit(path);
        else {
          count++;
          try {
            bytes += measure(path, path).bytes;
          } catch { /* the same */ }
        }
      }
    };
    visit(checkout);
    return { checkout, count, bytes };
  }).filter((c) => c.count).sort((a, b) => b.bytes - a.bytes);
}

// ---------- the command

const size = (bytes: number) => (bytes < 2 ** 30 ? `${(bytes / 2 ** 20).toFixed(1)} MiB` : `${(bytes / 2 ** 30).toFixed(2)} GiB`);
const row = (bytes: number) => size(bytes).padStart(11);
const sum = (of: { bytes: number }[]) => of.reduce((total, { bytes }) => total + bytes, 0);

function main(): void {
  const { values } = parseArgs({ options: { delete: { type: "boolean" }, cache: { type: "string" } } });
  const named = values.cache ?? cacheFolder();
  if (!isAbsolute(named)) fail(`the cache has to be an absolute path, and not ${named}`, 2);
  const cache = there(() => realpathSync(named)) ?? named;
  let kept = true;
  for (const folder of ["v1", "v1/ws"]) {
    const stat = there(() => lstatSync(join(cache, folder)));
    if (stat && !stat.isDirectory()) fail(`${join(cache, folder)} is a link or a file. Blood does not go through one, and neither does this script`);
    kept &&= stat !== undefined;
  }

  const entries = kept ? look(cache, readMachine()) : [];
  const doomed = entries.filter((e) => e.verdict === "delete");
  console.log(`${join(cache, "v1/ws")}${kept ? `: ${entries.length} caches, ${size(sum(entries))}` : " does not exist: Blood 0.0.23 has kept nothing here"}`);
  for (const [verdict, title] of [["delete", values.delete ? "To be deleted" : "Would be deleted with --delete"], ["unknown", "Unknown, and never deleted"], ["keep", "Kept"]]) {
    const some = entries.filter((e) => e.verdict === verdict);
    if (some.length) console.log(`\n${title}: ${some.length}, ${size(sum(some))}`);
    for (const e of some) console.log(`${row(e.bytes)}  ${e.path}\n             of ${e.checkout ?? "?"}${e.slot === undefined ? "" : `, slot ${e.slot}`}: ${e.why}`);
  }

  const old = oldFolders();
  if (old.length) console.log(`\n.blood folders in the checkouts of this repository, which Blood before 0.0.23 uses. For information: this script cannot delete them.`);
  for (const { checkout, count, bytes } of old) console.log(`${row(bytes)}  ${checkout}${count > 1 ? ` (${count} folders)` : ""}`);
  if (old.length) console.log(`${row(sum(old))}  together`);

  if (!values.delete) return console.log(`\nNothing was deleted.${doomed.length ? ` With --delete, ${size(sum(doomed))} would be.` : ""}`);
  console.log();
  let freed = 0, failed = 0;
  for (const e of doomed) {
    try {
      const stays = remove(cache, e.key);
      if (!stays) freed += e.bytes;
      console.log(stays ? `stays    ${e.path}: ${stays}` : `deleted  ${e.path}`);
    } catch (error) {
      failed++;
      console.error(`FAILED   ${e.path}: ${(error as Error).message}`);
    }
  }
  console.log(`Freed ${size(freed)}.`);
  if (failed) fail(`${failed} could not be deleted`);
}

if (import.meta.main) main();
