/**
 * tools/install/install.ps1 (ADR 0104). On Windows with its own PowerShell 5.1, and elsewhere with `pwsh`, where a folder with `curl` and
 * bsdtar stands for System32, and the releases are scripts that only tell their version. What needs those, or a site of our own, is
 * left out on Windows, whose curl takes no certificate of ours. Without them the tests are left out, but fail on GitHub's Linux. Run with `bun test ./tools/install_ps1.test.ts`. With SAUSAGE_ARCHIVE set
 * to a real archive for Windows, that one is installed too, there.
 */
import { afterAll, beforeAll, beforeEach, expect, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, realpathSync, rmSync, symlinkSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { type Entry, zip } from "./lib/archive";
import { type Mirror, mirror } from "./lib/mirror";
import { sha256 } from "./lib/package";
import { ROOT, WINDOWS } from "./lib/run";

const TARGET = "windows-x86_64";
const base = realpathSync(mkdtempSync(join(tmpdir(), "sausage é ")));
const script = join(ROOT, "tools/install/install.ps1");
const shell = WINDOWS ? join(process.env.SystemRoot!, "System32/WindowsPowerShell/v1.0/powershell.exe") : (Bun.which("pwsh") ?? "");
const [here, played] = [test.skipIf(!shell), test.skipIf(!shell || WINDOWS || !Bun.which("bsdtar"))];
// On our own runners nothing may be left out unseen (ADR 0111).
if (process.env.CI === "true" && process.platform === "linux" && (!shell || !Bun.which("bsdtar"))) throw new Error("these tests need `pwsh` and `bsdtar`, which the image sausage-ci has");
const site = new Map<string, Uint8Array | string>();
let server: Mirror | undefined;
let count = 0;
let root = "";
let home = "";

const text = (name: string, content: string, run = false): Entry => ({ name, bytes: Buffer.from(content), run });
const tree = (version: string): Entry[] => [text("sausage.exe", `#!/bin/sh\necho "sausage ${version}: $*"\n`, true), text(".sausage-version", `${version}\n`), text("share/a b.md", "x"), text("packages/core/package.blood", "")];
const nameOf = (version: string) => `sausage-${version}-${TARGET}.zip`;
function publish(version: string, latest?: { sequence: number; revoked?: string[] }, bytes: Uint8Array = zip(tree(version)), change: (m: any) => void = () => {}): void {
  const file = nameOf(version);
  const m = {
    schema_version: 1, sequence: latest?.sequence ?? 1, version, blood_toolchain: "0.0.24", tag: `v${version}`, revoked_versions: latest?.revoked ?? [],
    targets: { "linux-x86_64": { file: "x", sha256: "", size: 0 }, [TARGET]: { file, sha256: sha256(bytes), size: bytes.length } },
  };
  change(m);
  site.set(`v${version}/${file}`, bytes);
  site.set(`v${version}/SHA256SUMS.txt`, `${sha256(bytes)}  ${file}\n`);
  site.set(`versions/v${version}.json`, JSON.stringify(m));
  if (latest) site.set("stable.json", JSON.stringify(m, null, 2));
}
function env(more: Record<string, string>): Record<string, string> {
  const out = Object.fromEntries(Object.entries(process.env).filter(([k]) => !/^SAUSAGE_|_proxy$|_PROXY$/.test(k))) as Record<string, string>;
  if (!WINDOWS) out.SystemRoot = join(base, "windows");
  return { ...out, LOCALAPPDATA: home, SAUSAGE_RELEASE_URL: `${server?.url}/stable.json`, CURL_CA_BUNDLE: server?.ca ?? "", ...more };
}
async function install(args: string[] = [], more: Record<string, string> = {}) {
  const child = Bun.spawn([shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script, "-Root", root, "-NoPathUpdate", ...args], { cwd: base, env: env(more), stdin: "ignore", stdout: "pipe", stderr: "pipe" });
  const [out, err, code] = await Promise.all([new Response(child.stdout).text(), new Response(child.stderr).text(), child.exited]);
  return { code, out, err };
}
const inside = () => (existsSync(join(root, "toolchains")) ? readdirSync(join(root, "toolchains")).sort() : []);
const started = () => Bun.spawnSync(["sh", join(root, "bin/sausage.exe"), "hi"]).stdout.toString().trim();
/** An archive in `home`, with its checksums. */
function local(version: string, bytes: Uint8Array): string[] {
  const [archive, sums] = [join(home, nameOf(version)), join(home, "SHA256SUMS.txt")];
  writeFileSync(archive, bytes);
  writeFileSync(sums, `${sha256(bytes)}  ${nameOf(version)}\n`);
  return ["-Archive", archive, "-Checksums", sums];
}
/** Changes bytes in every place where they are, as names in a zip are there twice. */
function changed(bytes: Buffer, from: string, to: string): Buffer {
  const out = Buffer.from(bytes);
  for (let at = out.indexOf(from); at >= 0; at = out.indexOf(from, at + 1)) out.write(to, at, "latin1");
  return out;
}
/** The same archive with other rights for its first file. */
function withRights(bytes: Buffer, rights: number): Buffer {
  const out = Buffer.from(bytes);
  out.writeUInt32LE(rights >>> 0, out.indexOf("PK\x01\x02", 0, "latin1") + 38);
  return out;
}

beforeAll(() => {
  if (WINDOWS || !shell) return;
  const system = join(base, "windows/System32");
  mkdirSync(system, { recursive: true });
  for (const [name, real] of [["curl.exe", Bun.which("curl")], ["tar.exe", Bun.which("bsdtar")]]) if (real) symlinkSync(real, join(system, name!));
  server = mirror(base, (path) => site.get(path));
});
afterAll(() => { server?.stop(); rmSync(base, { recursive: true, force: true }); });
beforeEach(() => {
  root = join(base, `root ${++count}`);
  home = join(base, `home ${count}`);
  mkdirSync(home);
  site.clear();
});

played("the latest release is installed and starts, and an older one does not become the default", async () => {
  publish("0.0.9");
  publish("0.0.10", { sequence: 1 });
  expect(await install()).toMatchObject({ code: 0, err: "" });
  expect([started(), inside(), readFileSync(join(root, "default.txt"), "utf8"), readdirSync(join(root, "bin"))]).toEqual(["sausage 0.0.10: hi", ["v0.0.10"], "0.0.10\n", ["sausage.exe"]]);
  const there = join(root, "toolchains/v0.0.10");
  expect([readFileSync(join(there, ".source-repo"), "utf8"), readFileSync(join(there, ".archive-sha256"), "utf8")]).toEqual([`${server!.url}\n`, `${sha256(zip(tree("0.0.10")))}\n`]);
  expect((await install()).out).toContain("is there already");
  expect((await install(["-Version", "v0.0.9"])).out).toContain("stays at 0.0.10");
  expect([started(), inside()]).toEqual(["sausage 0.0.10: hi", ["v0.0.10", "v0.0.9"]]);
  publish("0.0.11", { sequence: 2 });
  expect((await install()).code).toBe(0);
  expect([started(), readFileSync(join(root, "default.txt"), "utf8")]).toEqual(["sausage 0.0.11: hi", "0.0.11\n"]);
}, 60_000);

played("an archive from a file needs its checksums, and no network", async () => {
  const args = local("0.0.3", zip(tree("0.0.3")));
  const offline = { SAUSAGE_RELEASE_URL: "https://localhost:1/stable.json", SAUSAGE_OFFLINE: "1" };
  expect((await install(args.slice(0, 2), offline)).err).toContain("go together");
  expect((await install([...args, "-Version", "0.0.4"], offline)).err).toContain("and not of 0.0.4");
  const r = await install([...args, "-NoDefault"], offline);
  expect(r).toMatchObject({ code: 0, err: "" });
  expect([inside(), existsSync(join(root, "bin"))]).toEqual([["v0.0.3"], false]);
  expect((await install([], offline)).err).toContain("SAUSAGE_OFFLINE");
}, 60_000);

played("what the two sides say has to be the same, and right", async () => {
  const refused = async (why: string, args: string[] = []) => {
    const r = await install(args);
    expect(r.err).toContain(why);
    expect([r.code, inside()]).toEqual([1, []]);
  };
  await refused("the server answers 404");
  for (const [why, change] of [
    ["do not say the same", (m: any) => { m.targets[TARGET].sha256 = "a".repeat(64); }], ["another format", (m: any) => { m.schema_version = 2; }], ["no number", (m: any) => { m.sequence = 0; }],
    ["no version", (m: any) => { m.version = "../0.0.1"; }], ["tag of another", (m: any) => { m.tag = "v0.0.2"; }], ["another name", (m: any) => { m.targets[TARGET].file = "../x"; }],
    ["no SHA-256", (m: any) => { m.targets[TARGET].sha256 = "x"; }], ["a size that cannot be", (m: any) => { m.targets[TARGET].size = 1e9; }], ["for this system", (m: any) => { delete m.targets[TARGET]; }],
  ] as [string, (m: any) => void][]) {
    publish("0.0.1", { sequence: 3 }, undefined, change);
    await refused(why);
  }
  publish("0.0.1", { sequence: 3 });
  site.set(`v0.0.1/${nameOf("0.0.1")}`, zip(tree("0.0.1")).map((b, i, all) => (i === all.length - 1 ? b ^ 1 : b)));
  await refused("not the one that was published");
  publish("0.0.1", { sequence: 3 });
  site.set("v0.0.1/SHA256SUMS.txt", `${site.get("v0.0.1/SHA256SUMS.txt")}nonsense\n`);
  await refused("SHA256SUMS.txt cannot be read");
  site.set("stable.json", `{"version":"0.0.1","version":"0.0.2"}`);
  await refused("stable.json");
  publish("0.0.1", { sequence: 3, revoked: ["0.0.7", "0.0.1"] });
  await refused("taken back");
  await refused("taken back", ["-Version", "0.0.1"]);
  mkdirSync(join(home, "sausage/cache"), { recursive: true });
  writeFileSync(join(home, "sausage/cache/releases.json"), JSON.stringify({ known: [{ url: `${server!.url}/stable.json`, etag: "", sequence: 4, text: "{}" }] }));
  publish("0.0.1", { sequence: 3 });
  await refused("older than what this machine has seen");
}, 120_000);

here("an archive that writes elsewhere, or is not what it says, is refused", async () => {
  const good = zip([text("..x.txt", "x"), ...tree("0.0.1")]);
  const refused = async (why: string, bytes: Uint8Array) => {
    const r = await install(local("0.0.1", bytes));
    expect(r.err).toContain(why);
    expect([r.code, inside()]).toEqual([1, []]);
  };
  await refused("a name is not allowed", changed(good, "..x.txt", "../.txt"));
  await refused("a name is not allowed", changed(good, "..x.txt", "/ab.txt"));
  await refused("a name is not allowed", changed(good, "..x.txt", "a\\b.txt"));
  await refused("a name is not allowed", changed(good, "..x.txt", "aux.txt"));
  await refused("a name is not allowed", changed(good, "..x.txt", "c:b.txt"));
  await refused("one place", changed(zip([text("share/A B.mx", "x"), ...tree("0.0.1")]), "share/A B.mx", "share/A B.md"));
  await refused("no file and no folder", withRights(good, 0o120777 << 16));
  await refused("no file and no folder", withRights(good, 0x400));
  await refused("rights that it may not have", withRights(good, 0o104755 << 16));
  await refused("cannot be read", Buffer.from("no archive"));
  await refused("is not of Sausage 0.0.1", zip(tree("0.0.2")));
  await refused("no program", zip(tree("0.0.1").slice(1)));
}, 120_000);

played("several at once leave one whole release, and what was cut off is brought back", async () => {
  publish("0.0.1", { sequence: 1 });
  const all = await Promise.all(Array.from({ length: 5 }, () => install()));
  expect(all.map((r) => [r.code, r.err])).toEqual(all.map(() => [0, ""]));
  expect([inside(), started(), existsSync(join(root, ".default.lock.d"))]).toEqual([["v0.0.1"], "sausage 0.0.1: hi", false]);

  root = join(base, `mended ${count}`);
  const chains = join(root, "toolchains");
  const dead = Bun.spawnSync(["sh", "-c", "echo $$"]).stdout.toString().trim();
  for (const e of tree("0.0.1")) { const to = join(chains, `.trash-0.0.1-${dead}`, e.name); mkdirSync(dirname(to), { recursive: true }); writeFileSync(to, e.name === "share/a b.md" ? "mine" : e.bytes); }
  for (const lock of [join(chains, ".install-0.0.1.lock.d"), join(root, ".default.lock.d")]) { mkdirSync(lock, { recursive: true }); writeFileSync(join(lock, "pid"), `${dead}\n`); }
  for (const s of [`.staging-0.0.1-${dead}`, `.staging-latest-${dead}`, `.removed-0.0.1-${dead}`, `.staging-0.0.1-${process.pid}`, `.staging-0.0.2-${dead}`]) mkdirSync(join(chains, s, "x"), { recursive: true });
  expect(await install()).toMatchObject({ code: 0, err: "" });
  expect(readFileSync(join(chains, "v0.0.1/share/a b.md"), "utf8")).toBe("mine");
  expect(inside()).toEqual([`.staging-0.0.1-${process.pid}`, `.staging-0.0.2-${dead}`, "v0.0.1"]);
}, 120_000);

here("wrong words change nothing, and neither does half of the script", async () => {
  for (const args of [["-Version", "1.0"], ["-Version", "1.0.0/.."], ["-Archive", "x.zip", "-Checksums", "y"]]) expect((await install(args)).code).toBe(1);
  const whole = readFileSync(script, "utf8");
  for (const part of [0.3, 0.6, 0.97]) {
    writeFileSync(join(home, "half.ps1"), whole.slice(0, Math.floor(whole.length * part)));
    Bun.spawnSync([shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", join(home, "half.ps1"), "-Root", root], { env: env({}) });
  }
  expect(existsSync(root)).toBe(false);
}, 60_000);

test.skipIf(!WINDOWS || !process.env.SAUSAGE_ARCHIVE)("a real archive is installed, and replaces a program that runs", async () => {
  const archive = process.env.SAUSAGE_ARCHIVE!;
  const args = ["-Archive", archive, "-Checksums", join(dirname(archive), "SHA256SUMS.txt")];
  expect(await install(args)).toMatchObject({ code: 0, err: "" });
  const exe = join(root, "bin/sausage.exe");
  const told = JSON.parse(Bun.spawnSync([exe, "--version", "--json"], { env: env({}) }).stdout.toString());
  expect(told).toMatchObject({ ok: true, dev: false });
  expect(await install(args)).toMatchObject({ code: 0, err: "" });
}, 120_000);
