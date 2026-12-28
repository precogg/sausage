/**
 * tools/install/install.sh (ADR 0104), in each shell that is here, against a site on this machine that speaks HTTPS, and against files.
 * The releases are scripts that only tell their version. Run with `bun test ./tools/install_script.test.ts`. With SAUSAGE_ARCHIVE set to a
 * real archive, that one is installed too.
 */
import { afterAll, beforeAll, beforeEach, expect, test } from "bun:test";
import { chmodSync, existsSync, lstatSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, readlinkSync, realpathSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { basename, dirname, join } from "node:path";
import { type Entry, tarGz } from "./lib/archive";
import { type Mirror, mirror } from "./lib/mirror";
import { TARGET, archiveName, sha256 } from "./lib/package";
import { ROOT, WINDOWS, run } from "./lib/run";

const base = realpathSync(mkdtempSync(join(tmpdir(), "sausage é ")));
const script = join(ROOT, "tools/install/install.sh");
const program = join(ROOT, "build/sausage");
const SHELLS = [["sh"], ["bash", "--posix"], ["busybox", "sh"]].filter((s) => Bun.which(s[0]));
const site = new Map<string, Uint8Array | string>();
let server: Mirror;
let count = 0;
let root = "";
let home = "";

const text = (name: string, content: string, run = false): Entry => ({ name, bytes: Buffer.from(content), run });
const tree = (version: string): Entry[] => [
  text("sausage", `#!/bin/sh\necho "sausage ${version}: $*"\n`, true), text(".sausage-version", `${version}\n`), text("workspace.blood", `Workspace {\n    toolchain: "0.0.24"\n}\n`),
  text("share/a b.md", "x"), text("packages/core/package.blood", ""),
];
/** Puts a release onto the site; with `latest` as the one that stable.json names. */
function publish(version: string, latest?: { sequence: number; revoked?: string[] }, bytes: Uint8Array = tarGz(tree(version)), change: (m: any) => void = () => {}): void {
  const file = archiveName(version, TARGET);
  const m = {
    schema_version: 1, sequence: latest?.sequence ?? 1, version, blood_toolchain: "0.0.24", tag: `v${version}`, notes_url: "https://notes/\"\\u00e9", revoked_versions: latest?.revoked ?? [],
    targets: { "windows-x86_64": { file: "x", sha256: "", size: 0 }, [TARGET]: { file, sha256: sha256(bytes), size: bytes.length } },
  };
  change(m);
  site.set(`v${version}/${file}`, bytes);
  site.set(`v${version}/SHA256SUMS.txt`, `${sha256(bytes)}  ${file}\n`);
  site.set(`versions/v${version}.json`, JSON.stringify(m));
  if (latest) site.set("stable.json", JSON.stringify(m, null, 2));
}
function env(more: Record<string, string>): Record<string, string> {
  const out = Object.fromEntries(Object.entries(process.env).filter(([k]) => !/^SAUSAGE_|_proxy$|_PROXY$/.test(k))) as Record<string, string>;
  return { ...out, HOME: home, SHELL: "/bin/sh", XDG_CACHE_HOME: join(home, "cache"), SAUSAGE_RELEASE_URL: `${server.url}/stable.json`, CURL_CA_BUNDLE: server.ca, ...more };
}
async function start(cmd: string[], more: Record<string, string> = {}) {
  const child = Bun.spawn(cmd, { cwd: base, env: env(more), stdin: "ignore", stdout: "pipe", stderr: "pipe" });
  const [out, err, code] = await Promise.all([new Response(child.stdout).text(), new Response(child.stderr).text(), child.exited]);
  return { code, out, err };
}
const install = (args: string[] = [], more: Record<string, string> = {}, shell = SHELLS[0]) => start([...shell, script, "--root", root, ...args], more);
const inside = (dir = root) => (existsSync(join(dir, "toolchains")) ? readdirSync(join(dir, "toolchains")).sort() : []);
const started = () => Bun.spawnSync([join(root, "bin/sausage"), "hi"]).stdout.toString().trim();

beforeAll(() => {
  if (WINDOWS) return;
  run(["blood", "build", "packages/cli", "-o", "build/sausage"], { cwd: ROOT });
  server = mirror(base, (path) => site.get(path));
}, 600_000); // Building the CLI from nothing takes over two minutes on a Mac of GitHub.
afterAll(() => { server?.stop(); rmSync(base, { recursive: true, force: true }); });
beforeEach(() => {
  root = join(base, `root ${++count}`);
  home = join(base, `home ${count}`);
  mkdirSync(home);
  site.clear();
});
const posix = test.skipIf(WINDOWS);

posix("the latest release is installed, and starts, in every shell", async () => {
  publish("0.0.1");
  publish("0.0.10", { sequence: 1 });
  for (const [i, shell] of SHELLS.entries()) {
    root = join(base, `each ${i}`);
    const r = await install([], {}, shell);
    expect(r).toMatchObject({ code: 0, err: "" });
    expect(r.out).toContain(`export PATH='${root}/bin':"$PATH"`);
    expect(started()).toBe("sausage 0.0.10: hi");
    expect(inside()).toEqual(["v0.0.10"]);
    expect(readdirSync(root).sort()).toEqual(["bin", "default", "toolchains"]);
    const there = join(root, "toolchains/v0.0.10");
    expect([readFileSync(join(there, ".source-repo"), "utf8"), statSync(join(there, ".archive-sha256")).mode & 0o777, statSync(there).mode & 0o777]).toEqual([`${server.url}\n`, 0o600, 0o755]);
    expect(readFileSync(join(there, ".archive-sha256"), "utf8").trim()).toBe(sha256(tarGz(tree("0.0.10"))));
    expect((await install([], {}, shell)).out).toContain("is there already");
    // An older one, by its version, does not become the default.
    expect((await install(["--version", "v0.0.1"], {}, shell)).out).toContain("stays at 0.0.10");
    expect(started()).toBe("sausage 0.0.10: hi");
    // What the shell installed is a release to the command too.
    const list = await start([program, "toolchain", "list"], { SAUSAGE_DIR: root });
    expect(list.out).toBe("  0.0.1\n  0.0.10 (default)\n");
  }
}, 60_000);

posix("an archive from a file needs its checksums, and no network", async () => {
  const [archive, sums] = [join(home, archiveName("0.0.3", TARGET)), join(home, "SHA256SUMS.txt")];
  const bytes = tarGz(tree("0.0.3"));
  writeFileSync(archive, bytes);
  writeFileSync(sums, `${"0".repeat(64)}  ${basename(archive)}\n`);
  const offline = { SAUSAGE_RELEASE_URL: "https://localhost:1/stable.json", SAUSAGE_OFFLINE: "1" };
  expect((await install(["--archive", archive], offline)).err).toContain("go together");
  expect((await install(["--archive", archive, "--checksums", sums], offline)).err).toContain("is not the archive");
  writeFileSync(sums, `${sha256(bytes)}  another.tar.gz\n`);
  expect((await install(["--archive", archive, "--checksums", sums], offline)).err).toContain("does not have");
  expect(inside()).toEqual([]);
  writeFileSync(sums, `${sha256(bytes)}  ${basename(archive)}\n`);
  expect((await install(["--archive", archive, "--checksums", sums, "--version", "0.0.4"], offline)).code).toBe(1);
  const r = await install(["--archive", archive, "--checksums", sums, "--no-default"], offline);
  expect(r.code).toBe(0);
  expect(r.out).toContain("toolchain default 0.0.3");
  expect([inside(), existsSync(join(root, "default"))]).toEqual([["v0.0.3"], false]);
  expect((await install([], offline)).err).toContain("SAUSAGE_OFFLINE");
}, 30_000);

posix("what the two sides say has to be the same, and right", async () => {
  const refused = async (why: string, args: string[] = []) => {
    const r = await install(args);
    expect(r.err).toContain(why);
    expect([r.code, inside()]).toEqual([1, []]);
  };
  await refused("the server answers 404");
  publish("0.0.1", { sequence: 3 }, undefined, (m) => { m.targets[TARGET].sha256 = "a".repeat(64); });
  await refused("do not say the same");
  publish("0.0.1", { sequence: 3 });
  site.set(`v0.0.1/${archiveName("0.0.1", TARGET)}`, tarGz(tree("0.0.1")).map((b, i, all) => (i === all.length - 1 ? b ^ 1 : b)));
  await refused("not the one that was published");
  site.set(`v0.0.1/${archiveName("0.0.1", TARGET)}`, Buffer.alloc(100_000));
  await refused("cannot get");
  publish("0.0.1", { sequence: 3 });
  site.set("v0.0.1/SHA256SUMS.txt", `${site.get("v0.0.1/SHA256SUMS.txt")}nonsense\n`);
  await refused("SHA256SUMS.txt cannot be read");
  for (const [why, change] of [
    ["another format", (m: any) => { m.schema_version = 2; }], ["no number", (m: any) => { m.sequence = 0; }], ["no version", (m: any) => { m.version = "../0.0.1"; }], ["tag of another", (m: any) => { m.tag = "v0.0.2"; }],
    ["another name", (m: any) => { m.targets[TARGET].file = "../x"; }], ["no SHA-256", (m: any) => { m.targets[TARGET].sha256 = "x"; }], ["a size that cannot be", (m: any) => { m.targets[TARGET].size = 1e9; }],
    ["for this system", (m: any) => { delete m.targets[TARGET]; }],
  ] as [string, (m: any) => void][]) {
    publish("0.0.1", { sequence: 3 }, undefined, change);
    await refused(why);
  }
  site.set("stable.json", `{"version":"0.0.1","version":"0.0.2"}`);
  await refused("there twice");
  site.set("stable.json", `{"a":[1,2}`);
  await refused("no JSON");
  publish("0.0.1", { sequence: 3, revoked: ["0.0.1"] });
  await refused("taken back");
  await refused("taken back", ["--version", "0.0.1"]);
  // The command has seen a later list from there.
  publish("0.0.1", { sequence: 9 });
  expect((await start([program, "update", "--check"], { SAUSAGE_DIR: root })).code).toBe(1);
  publish("0.0.1", { sequence: 8 });
  await refused("older than what this machine has seen");
  publish("0.0.1", { sequence: 9 });
  expect((await install()).code).toBe(0);
  for (const url of ["http://localhost/stable.json", "https://a@b/stable.json", "https://localhost/x", "https://localhost/a b.json"]) expect((await install([], { SAUSAGE_RELEASE_URL: url })).err).toContain("SAUSAGE_RELEASE_URL");
  expect((await install([], { SAUSAGE_TOOLCHAIN_REPO: "a/../b" })).err).toContain("SAUSAGE_TOOLCHAIN_REPO");
}, 60_000);

posix("an archive that writes elsewhere, or is not what it says, is refused before or after it is unpacked", async () => {
  const work = join(home, "tree");
  const tar = (...args: string[]) => { const r = Bun.spawnSync(["tar", "-czf", join(home, "a.tar.gz"), ...args], { cwd: work, stderr: "pipe" }); if (r.exitCode !== 0) throw new Error(r.stderr.toString()); return readFileSync(join(home, "a.tar.gz")); };
  mkdirSync(join(work, "sub"), { recursive: true });
  for (const e of tree("0.0.1")) { mkdirSync(dirname(join(work, e.name)), { recursive: true }); writeFileSync(join(work, e.name), e.bytes); if (e.run) chmodSync(join(work, e.name), 0o755); }
  const all = readdirSync(work);
  const refused = async (why: string, bytes: Uint8Array) => {
    publish("0.0.1", { sequence: 1 }, bytes);
    const r = await install();
    expect(r.err).toContain(why);
    expect([r.code, inside()]).toEqual([1, []]);
  };
  writeFileSync(join(home, "outside"), "x");
  await refused("a name is not allowed", tar("-P", "../outside", ...all));
  await refused("a name is not allowed", tar(...all.map((n) => `./${n}`)));
  Bun.spawnSync(["ln", "-s", "/etc/passwd", "link"], { cwd: work });
  await refused("no file and no folder", tar(...all, "link"));
  Bun.spawnSync(["sh", "-c", "rm link; ln workspace.blood hard"], { cwd: work });
  await refused("no file and no folder", tar("workspace.blood", "hard", "sausage", ".sausage-version"));
  Bun.spawnSync(["rm", "hard"], { cwd: work });
  writeFileSync(join(work, "Sausage"), "");
  await refused("one place", tar(...all, "Sausage"));
  writeFileSync(join(work, "aux.txt"), "");
  await refused("a name is not allowed", tar(...all, "aux.txt"));
  chmodSync(join(work, "sausage"), 0o4755);
  await refused("rights that it may not have", tar(...all));
  await refused("is not of Sausage 0.0.1", tarGz(tree("0.0.2")));
  await refused("no program", tarGz(tree("0.0.1").map((e) => ({ ...e, run: false }))));
  await refused("does not run the engine", tarGz([text("sausage", "#!/nowhere/at/all\n", true), ...tree("0.0.1").slice(1)]));
  await refused("cannot be read", Buffer.from("no archive"));
}, 60_000);

posix("several at once, the command among them, leave one whole release", async () => {
  publish("0.0.1", { sequence: 1 });
  const all = await Promise.all([...SHELLS, ...SHELLS].map((s) => install([], {}, s)).concat(start([program, "toolchain", "install", "0.0.1"], { SAUSAGE_DIR: root })));
  expect(all.map((r) => [r.code, r.code && r.err])).toEqual(all.map(() => [0, 0]));
  expect(inside().filter((n) => n !== ".stale.lock")).toEqual(["v0.0.1"]);
  expect([started(), existsSync(join(root, ".default.lock.d"))]).toEqual(["sausage 0.0.1: hi", false]);
}, 60_000);

posix("what a command left that was cut off is cleared away or brought back", async () => {
  publish("0.0.1", { sequence: 1 });
  const chains = join(root, "toolchains");
  const dead = Bun.spawnSync(["sh", "-c", "echo $$"]).stdout.toString().trim();
  // A --force between its two renames, with both locks still there.
  for (const e of tree("0.0.1")) { const to = join(chains, `.trash-0.0.1-${dead}`, e.name); mkdirSync(dirname(to), { recursive: true }); writeFileSync(to, e.name === "share/a b.md" ? "mine" : e.bytes); if (e.run) chmodSync(to, 0o755); }
  for (const lock of [join(chains, ".install-0.0.1.lock.d"), join(root, ".default.lock.d")]) { mkdirSync(lock, { recursive: true }); writeFileSync(join(lock, "pid"), `${dead}\n`); }
  for (const s of [`.staging-0.0.1-${dead}`, `.staging-latest-${dead}`, `.removed-0.0.1-${dead}`, `.staging-0.0.1-${process.pid}`, `.staging-0.0.2-${dead}`]) mkdirSync(join(chains, s, "x"), { recursive: true });
  const r = await install();
  expect(r).toMatchObject({ code: 0, err: "" });
  expect(r.out).toContain("is there already");
  expect(readFileSync(join(chains, "v0.0.1/share/a b.md"), "utf8")).toBe("mine");
  // That of a process which runs, and that of another version, are not its own.
  expect(inside()).toEqual([`.staging-0.0.1-${process.pid}`, `.staging-0.0.2-${dead}`, "v0.0.1"]);
  rmSync(join(chains, "v0.0.1/.sausage-version"));
  expect((await install()).err).toContain("no whole release");
}, 30_000);

posix("one that is stopped while it waits leaves the lock of the other, and nothing of its own", async () => {
  publish("0.0.1", { sequence: 1 });
  const lock = join(root, "toolchains/.install-0.0.1.lock.d");
  mkdirSync(lock, { recursive: true });
  writeFileSync(join(lock, "pid"), `${process.pid}\n`);
  const child = Bun.spawn(["sh", script, "--root", root], { env: env({}), stdout: "ignore", stderr: "ignore" });
  for (let i = 0; i < 100 && !inside().some((n) => n.startsWith(".staging")); i++) await Bun.sleep(50);
  await Bun.sleep(500);
  child.kill("SIGTERM");
  expect(await child.exited).toBe(143);
  expect(inside()).toEqual([".install-0.0.1.lock.d"]);
}, 30_000);

posix("the PATH is written once, into the file of the shell, and a program of somebody else stays", async () => {
  publish("0.0.1", { sequence: 1 });
  mkdirSync(join(root, "bin"), { recursive: true });
  writeFileSync(join(root, "bin/sausage"), "mine");
  expect((await install(["--modify-path"], { SHELL: "/bin/zsh" })).out).toContain("was left alone");
  expect(readFileSync(join(root, "bin/sausage"), "utf8")).toBe("mine");
  rmSync(join(root, "bin/sausage"));
  root = join(base, "it's $HOME");
  for (let i = 0; i < 2; i++) expect((await install(["--modify-path"])).code).toBe(0);
  const profile = readFileSync(join(home, ".profile"), "utf8");
  expect(profile.match(/export PATH/g)?.length).toBe(1);
  expect(Bun.spawnSync(["sh", "-c", ". ./.profile; sausage hi"], { cwd: home, env: { PATH: process.env.PATH } }).stdout.toString()).toBe("sausage 0.0.1: hi\n");
  expect(readlinkSync(join(root, "bin/sausage"))).toBe("../default/sausage");
  expect((await install(["--modify-path"], { PATH: `${root}/bin:${process.env.PATH}`, SHELL: "/bin/bash" })).out).not.toContain("PATH");
  expect(existsSync(join(home, ".bashrc"))).toBe(false);
}, 30_000);

posix("half of the script does nothing, and wrong words are refused", async () => {
  const whole = readFileSync(script, "utf8");
  for (const part of [0.3, 0.6, 0.9, 0.999]) {
    writeFileSync(join(home, "half.sh"), whole.slice(0, Math.floor(whole.length * part)));
    await start(["sh", join(home, "half.sh"), "--root", root]);
    expect(existsSync(root)).toBe(false);
  }
  for (const args of [["--verison", "1"], ["--version"], ["--version", "1.0"], ["--version", "1.0.0/.."]]) expect((await install(args)).code).toBe(1);
  expect((await install(["--help"])).out).toContain("--checksums FILE");
  expect(existsSync(root)).toBe(false);
}, 30_000);

posix.skipIf(!process.env.SAUSAGE_ARCHIVE)("a real archive is installed, and tells its version", async () => {
  const archive = process.env.SAUSAGE_ARCHIVE!;
  const r = await install(["--archive", archive, "--checksums", join(dirname(archive), "SHA256SUMS.txt")]);
  expect(r).toMatchObject({ code: 0, err: "" });
  const told = await start([join(root, "bin/sausage"), "--version", "--json"], { SAUSAGE_DIR: "" });
  expect(JSON.parse(told.out)).toMatchObject({ ok: true, dev: false, toolchain_root: join(root, "toolchains", `v${JSON.parse(told.out).version}`) });
  expect(lstatSync(join(root, "default")).isSymbolicLink()).toBe(true);
}, 60_000);
