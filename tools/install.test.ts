/**
 * `sausage toolchain install`, `sausage update` and the question about a missing release (ADR 0104): the real command, with the
 * system's `curl`, `tar` and SHA-256, and a site on this machine that speaks HTTPS and sends curl on as GitHub does. Run with
 * `bun test ./tools/install.test.ts`. Not on Windows, as the releases here are scripts.
 */
import { afterAll, beforeAll, beforeEach, expect, test } from "bun:test";
import { createHash } from "node:crypto";
import { chmodSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, readlinkSync, realpathSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { ROOT, WINDOWS, run } from "./lib/run";

// A space and a letter beyond ASCII, as in people's own folders.
const base = realpathSync(mkdtempSync(join(tmpdir(), "sausage é ")));
const program = join(ROOT, "build/sausage");
const game = join(base, "game");
const target = `${process.platform === "darwin" ? "macos" : "linux"}-${process.arch === "arm64" ? "arm64" : "x86_64"}`;
/** What the site has, by its path. */
const site = new Map<string, Uint8Array | string>();
let asked: { path: string; agent: string | null; match: string | null }[] = [];
let server: ReturnType<typeof Bun.serve>;
let count = 0;
let root = "";

function sh(cmd: string[], cwd = base): void {
  const r = Bun.spawnSync(cmd, { cwd, stderr: "pipe" });
  if (r.exitCode !== 0) throw new Error(`${cmd.join(" ")}: ${r.stderr}`);
}
function publish(version: string, latest: { sequence: number; revoked?: string[] } | undefined, change: (m: any) => void = () => {}): void {
  const tree = join(base, `tree-${version}`);
  mkdirSync(join(tree, "share/migrations"), { recursive: true });
  writeFileSync(join(tree, ".sausage-version"), `${version}\n`);
  writeFileSync(join(tree, "workspace.blood"), `Workspace {\n    toolchain: "0.0.24"\n}\n`);
  writeFileSync(join(tree, "share/migrations/UPGRADE.md"), "");
  // It tells how it was started, as the real one would with nothing to run.
  writeFileSync(join(tree, "sausage"), `#!/bin/sh\necho "release ${version}: $*"\nexit 42\n`);
  chmodSync(join(tree, "sausage"), 0o755);
  const file = `sausage-${version}-${target}.tar.gz`;
  sh(["tar", "-czf", join(base, file), ...readdirSync(tree)], tree);
  const bytes = readFileSync(join(base, file));
  const sha256 = createHash("sha256").update(bytes).digest("hex");
  const m = {
    schema_version: 1, sequence: latest?.sequence ?? 1, version, blood_toolchain: "0.0.24", tag: `v${version}`, released_at: "2026-12-27T00:00:00Z", notes_url: "https://notes",
    revoked_versions: latest?.revoked ?? [], targets: { [target]: { file, sha256, size: bytes.length } },
  };
  change(m);
  site.set(`/cdn/v${version}/${file}`, bytes);
  site.set(`/r/v${version}/SHA256SUMS.txt`, `${sha256}  ${file}\n`);
  site.set(`/r/versions/v${version}.json`, JSON.stringify(m));
  if (latest) site.set("/r/stable.json", JSON.stringify(m));
}

function env(more: Record<string, string> = {}): Record<string, string> {
  const out = { ...process.env } as Record<string, string>;
  for (const key of ["SAUSAGE_HOME", "SAUSAGE_TOOLCHAIN", "SAUSAGE_TOOLCHAIN_AUTO", "SAUSAGE_TOOLCHAIN_REPO", "SAUSAGE_OFFLINE", "https_proxy", "HTTPS_PROXY", "ALL_PROXY", "all_proxy"]) delete out[key];
  return { ...out, SAUSAGE_DIR: root, XDG_CACHE_HOME: join(root, "cache"), SAUSAGE_RELEASE_URL: `https://localhost:${server.port}/r/stable.json`, CURL_CA_BUNDLE: join(base, "cert.pem"), ...more };
}
async function sausage(args: string[], more: Record<string, string> = {}, cwd = base) {
  const child = Bun.spawn([program, ...args], { cwd, env: env(more), stdin: "ignore", stdout: "pipe", stderr: "pipe" });
  const [out, err, code] = await Promise.all([new Response(child.stdout).text(), new Response(child.stderr).text(), child.exited]);
  return { code, out, err };
}
const inside = () => readdirSync(join(root, "toolchains")).filter((n) => n !== ".stale.lock").sort();

beforeAll(() => {
  if (WINDOWS) return;
  run(["blood", "build", "packages/cli", "-o", "build/sausage"], { cwd: ROOT });
  mkdirSync(join(game, "sim"), { recursive: true });
  sh(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", "key.pem", "-out", "cert.pem", "-days", "2", "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost"]);
  server = Bun.serve({
    port: 0,
    tls: { key: readFileSync(join(base, "key.pem")), cert: readFileSync(join(base, "cert.pem")) },
    fetch(req) {
      const path = new URL(req.url).pathname;
      asked.push({ path, agent: req.headers.get("user-agent"), match: req.headers.get("if-none-match") });
      const at = path.match(/^\/r\/(v[^/]+\/sausage-.*)$/);
      if (at) return new Response(null, { status: 302, headers: { location: site.get("moved")?.toString() ?? `https://localhost:${server.port}/cdn/${at[1]}`, etag: '"of-the-redirect"' } });
      const body = site.get(path);
      if (body === undefined) return new Response("no", { status: 404 });
      const etag = `"${createHash("sha256").update(body).digest("hex").slice(0, 16)}"`;
      if (req.headers.get("if-none-match") === etag) return new Response(null, { status: 304 });
      // Without a length, as an old curl can then not know how much comes.
      if (path === "/r/versions/v6.6.6.json") return new Response(new ReadableStream({ async pull(c) { c.enqueue(new Uint8Array(256 * 1024)); await Bun.sleep(1); } }));
      return new Response(body, { headers: { etag } });
    },
  });
}, 600_000); // Building the CLI from nothing takes over two minutes on a Mac of GitHub.
afterAll(() => { server?.stop(true); rmSync(base, { recursive: true, force: true }); });
beforeEach(() => {
  count += 1;
  root = join(base, `root ${count}`);
  site.clear();
  asked = [];
  rmSync(join(game, "sausage.toml"), { force: true });
});

test.skipIf(WINDOWS)("a release comes over HTTPS by way of another host, and an update asks only for what changed", async () => {
  publish("0.0.1", { sequence: 1 });
  const first = await sausage(["toolchain", "install", "v0.0.1", "--json"]);
  expect(first).toMatchObject({ code: 0 });
  expect(JSON.parse(first.out)).toMatchObject({ ok: true, version: "0.0.1", path: join(root, "toolchains/v0.0.1"), already: false, default: true });
  expect(asked.every((a) => a.agent === `sausage/${readFileSync(join(ROOT, "VERSION"), "utf8").trim()} (${target})`)).toBe(true);
  expect(readlinkSync(join(root, "default"))).toBe("toolchains/v0.0.1");
  expect(Bun.spawnSync([join(root, "bin/sausage"), "a"]).stdout.toString()).toBe("release 0.0.1: a\n");
  expect(readdirSync(join(root, "cache/sausage")).sort()).toEqual(["releases.json", "releases.lock"]);
  asked = [];
  expect(await sausage(["update", "--check"])).toMatchObject({ code: 0, out: "Sausage 0.0.1 is the latest\n" });
  expect(asked).toMatchObject([{ path: "/r/stable.json", match: expect.stringContaining('"') }]);
  publish("0.0.2", { sequence: 2 });
  expect((await sausage(["update", "--check"])).code).toBe(1);
  expect(inside()).toEqual(["v0.0.1"]);
  const second = await sausage(["update", "--json"]);
  expect(JSON.parse(second.out)).toMatchObject({ current: "0.0.1", latest: "0.0.2", installed: true, upgrade: join(root, "toolchains/v0.0.2/share/migrations/UPGRADE.md") });
  const list = await sausage(["toolchain", "list"], { SAUSAGE_TOOLCHAIN: "0.0.1" });
  expect(list.out).toBe("* 0.0.1\n  0.0.2 (default)\n");
  expect((await sausage(["toolchain", "uninstall", "0.0.2"])).code).toBe(2);
  expect((await sausage(["toolchain", "default", "0.0.1"])).code).toBe(0);
  expect((await sausage(["toolchain", "uninstall", "0.0.2"])).code).toBe(0);
  expect(inside()).toEqual(["v0.0.1"]);
}, 30_000);

test.skipIf(WINDOWS)("nothing is taken from an unknown host, over plain HTTP, without an end, or when it is to be offline", async () => {
  publish("0.0.1", { sequence: 1 });
  site.set("/r/versions/v6.6.6.json", "");
  const plain = Bun.serve({ port: 0, fetch: () => new Response("plain") });
  const [stranger, endless, offline, look, none] = await Promise.all([
    sausage(["toolchain", "install", "0.0.1", "--json"], { CURL_CA_BUNDLE: "/etc/ssl/certs/ca-certificates.crt", XDG_CACHE_HOME: join(root, "c1") }),
    sausage(["toolchain", "install", "6.6.6", "--json"], { XDG_CACHE_HOME: join(root, "c2") }),
    sausage(["toolchain", "install", "0.0.1", "--offline", "--json"]),
    sausage(["update", "--check", "--json"], { SAUSAGE_OFFLINE: "1" }),
    sausage(["update", "--check"], { SAUSAGE_RELEASE_URL: `https://localhost:${server.port}/nothing/stable.json`, XDG_CACHE_HOME: join(root, "c3") }),
  ]);
  expect([stranger.code, JSON.parse(stranger.out).code]).toEqual([1, "release.unreachable"]);
  expect([endless.code, JSON.parse(endless.out).code]).toEqual([1, "release.too_big"]);
  expect([offline.code, JSON.parse(offline.out).code]).toEqual([2, "release.offline"]);
  expect([look.code, JSON.parse(look.out).code]).toEqual([2, "release.offline"]);
  expect(none.code).toBe(2);
  site.set("moved", `http://localhost:${plain.port}/x`);
  const moved = await sausage(["toolchain", "install", "0.0.1", "--json"]);
  expect([moved.code, JSON.parse(moved.out).code]).toEqual([1, "release.unreachable"]);
  plain.stop(true);
  expect(inside()).toEqual([]);
}, 30_000);

test.skipIf(WINDOWS)("two commands that install the same release at once both end well, and leave nothing", async () => {
  publish("0.0.1", { sequence: 1 });
  const all = await Promise.all([1, 2, 3, 4].map((n) => sausage(["toolchain", "install", "0.0.1", ...(n > 2 ? ["--force"] : [])])));
  expect(all.map((r) => r.code)).toEqual([0, 0, 0, 0]);
  expect(inside()).toEqual(["v0.0.1"]);
  expect(readdirSync(root).sort()).toEqual(["bin", "cache", "default", "toolchains"]);
  // And when all of them find a lock whose owner is gone.
  publish("0.0.2", { sequence: 2 });
  expect((await sausage(["toolchain", "install", "0.0.2"])).code).toBe(0);
  for (let i = 0; i < 5; i++) {
    mkdirSync(join(root, ".default.lock.d"));
    writeFileSync(join(root, ".default.lock.d/pid"), "999999999\n");
    const more = await Promise.all([1, 2, 1, 2, 1, 2].map((n) => sausage(["toolchain", "default", `0.0.${n}`])));
    expect(more.map((r) => r.code)).toEqual([0, 0, 0, 0, 0, 0]);
  }
  expect(readdirSync(root).filter((n) => n.startsWith(".")).sort()).toEqual([".stale.lock"]);
}, 30_000);

/** Runs it in a terminal of its own, and types `answer`. */
async function typed(args: string[], answer: string, more: Record<string, string> = {}) {
  const e = env(more);
  for (const key of ["CI", "GITHUB_ACTIONS", "GITLAB_CI", "BUILDKITE", "JENKINS_URL", "CLAUDECODE", "CODEX_CI", "CODEX_SANDBOX", "CODEX_THREAD_ID", "CURSOR_AGENT", "ANTIGRAVITY_AGENT", "GEMINI_CLI", "AMP_CURRENT_THREAD_ID", "OPENCODE", "OPENCODE_SESSION_ID", "AGENT"]) if (!(key in more)) delete e[key];
  let heard = "";
  const child = Bun.spawn([program, ...args], { cwd: game, env: e, terminal: { data(term, data) { heard += new TextDecoder().decode(data); if (heard.endsWith("[y/N] ")) term.write(`${answer}\n`); } } });
  const code = await child.exited;
  await Bun.sleep(20);
  child.terminal?.close();
  return { code, heard };
}

test.skipIf(WINDOWS)("a game's missing release is asked for at a terminal, and never got in silence", async () => {
  publish("0.0.7", { sequence: 1 });
  writeFileSync(join(game, "sausage.toml"), '[engine]\nversion = "0.0.7"\n');
  const quiet = await sausage(["run", "--json"], {}, game);
  expect(quiet.code).toBe(3);
  expect(JSON.parse(quiet.out)).toMatchObject({ code: "toolchain.not_installed", fix: "run `sausage toolchain install 0.0.7`, or set SAUSAGE_TOOLCHAIN_AUTO=1" });
  const no = await typed(["run"], "n");
  expect(no.code).toBe(3);
  expect(no.heard).toContain("Sausage 0.0.7 is required by");
  expect((await typed(["run"], "y", { CLAUDECODE: "1" })).heard).not.toContain("Install now");
  expect((await typed(["run"], "y", { SAUSAGE_TOOLCHAIN_AUTO: "0" })).heard).not.toContain("Install now");
  expect((await typed(["run"], "y", { SAUSAGE_OFFLINE: "1" })).heard).not.toContain("Install now");
  expect(asked).toEqual([]);
  // What only tells something does not need it.
  expect((await sausage(["guide"], {}, game)).code).toBe(0);
  const yes = await typed(["run", "x"], "y");
  expect(yes.code).toBe(42);
  expect(yes.heard).toContain("release 0.0.7: run x");
  rmSync(root, { recursive: true });
  expect(await sausage(["run"], { SAUSAGE_TOOLCHAIN_AUTO: "1" }, join(game, "sim"))).toMatchObject({ code: 42, out: "release 0.0.7: run\n" });
}, 30_000);

test.skipIf(WINDOWS)("`toolchain use` moves the game around it, and a release that was taken back warns", async () => {
  const own = readFileSync(join(ROOT, "VERSION"), "utf8").trim();
  publish("0.0.7", { sequence: 1, revoked: [own] });
  writeFileSync(join(game, "sausage.toml"), '# mine\n[engine]\npath = "../e" # near\n');
  expect((await sausage(["toolchain", "use", "0.0.7"], {}, join(game, "sim"))).code).toBe(3);
  expect((await sausage(["toolchain", "install", "0.0.7"])).code).toBe(0);
  expect(JSON.parse((await sausage(["toolchain", "use", "0.0.7", "--json"], {}, join(game, "sim"))).out).code).toBe("toolchain.has_path");
  expect((await sausage(["toolchain", "use", "0.0.7", "--replace-path"], {}, join(game, "sim"))).code).toBe(0);
  expect(readFileSync(join(game, "sausage.toml"), "utf8")).toBe('# mine\n[engine]\nversion = "0.0.7" # near\n');
  // This program as an installed release, which has heard of it.
  const home = join(root, "toolchains", `v${own}`);
  mkdirSync(home);
  writeFileSync(join(home, ".sausage-version"), `${own}\n`);
  copyFileSync(program, join(home, "sausage"));
  const warned = Bun.spawnSync([join(home, "sausage"), "guide", "json"], { cwd: base, env: env({ SAUSAGE_OFFLINE: "1" }) });
  expect(warned.exitCode).toBe(0);
  expect(warned.stderr.toString()).toContain("taken back");
  expect(existsSync(join(home, ".staging"))).toBe(false);
}, 30_000);
