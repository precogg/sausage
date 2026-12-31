/** The archives of a release, and what goes into them (ADR 0104). `bun tools/release.ts verify` tries a whole one. Run with `bun test ./tools/package.test.ts`. */
import { afterAll, beforeEach, expect, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { LIMITS, checked, isPortable, tarGz, zip } from "./lib/archive";
import { RELEASE_TARGETS, TARGET, archiveName, describe, releaseFiles, releaseWorkspace, sha256, ships, vendor } from "./lib/package";
import { ROOT, WINDOWS } from "./lib/run";
import { addToSite, checkSitePreflight } from "./lib/site";
import { isLater, tooNew } from "./lib/verify";
import { isBefore } from "./lib/versions";

const base = mkdtempSync(join(tmpdir(), "sausage-package-test-"));
afterAll(() => rmSync(base, { recursive: true, force: true }));
let root = "";
let count = 0;
beforeEach(() => { root = join(base, `${count++}`); mkdirSync(root); });
const put = (path: string, text: string) => { mkdirSync(dirname(join(root, path)), { recursive: true }); writeFileSync(join(root, path), text); };

const deep = `packages/${"folder/".repeat(15)}a file of some length.blood`;
const some = [{ name: "sausage", bytes: Buffer.from("#!"), run: true }, { name: deep, bytes: Buffer.from("x".repeat(700)) }, { name: "a", bytes: Buffer.alloc(0) }, { name: "b", bytes: Buffer.alloc(512, 7) }];
const read = (cmd: string[]) => { const r = Bun.spawnSync(cmd, { cwd: root, env: { ...process.env, TZ: "UTC", LC_ALL: "C" } }); expect(r.exitCode).toBe(0); return r.stdout.toString(); };

test.skipIf(WINDOWS)("the system's tar reads the archive, with only files, their rights and no date", () => {
  writeFileSync(join(root, "a.tar.gz"), tarGz(some));
  const lines = read(["tar", "-tvzf", "a.tar.gz"]).trim().split("\n");
  expect(lines.map((l) => l.slice(0, 10))).toEqual(["-rw-r--r--", "-rw-r--r--", "-rw-r--r--", "-rwxr-xr-x"]);
  expect(lines[0]).toContain("1970");
  read(["tar", "-xzf", "a.tar.gz"]);
  for (const { name, bytes } of some) expect(readFileSync(join(root, name)).equals(bytes)).toBe(true);
});

test.skipIf(WINDOWS || !Bun.which("unzip"))("unzip reads the archive for Windows", () => {
  writeFileSync(join(root, "a.zip"), zip(some));
  read(["unzip", "-t", "a.zip"]);
  expect(read(["unzip", "-Z", "a.zip"])).toMatch(/-rwxr-xr-x.*80-Jan-01 00:00 sausage/);
  read(["unzip", "a.zip"]);
  for (const { name, bytes } of some) expect(readFileSync(join(root, name)).equals(bytes)).toBe(true);
});

test("the same files give the same bytes, in whatever order they come", () => {
  for (const pack of [tarGz, zip]) expect(pack(some).equals(pack([...some].reverse()))).toBe(true);
});

test("nothing is packed that an installer refuses", () => {
  const of = (...names: string[]) => () => checked(names.map((name) => ({ name, bytes: Buffer.alloc(0) })));
  for (const bad of ["", "/a", "a//b", "../a", "a/..", "./a", "a\\b", "c:a", "a.", "a ", "NUL.txt", "x/com1", "é", "a\nb"]) expect(isPortable(bad)).toBe(false);
  for (const good of [".sausage-version", "a b/c.d", "com0", "console", "a/com10.x"]) expect(isPortable(good)).toBe(true);
  expect(of("a/../b")).toThrow("every system");
  expect(of("a/B", "a/b")).toThrow("one place");
  expect(of("A/b", "a/c")).toThrow("capitals");
  expect(of("a", "a/b")).toThrow("place of a folder");
  expect(of("a/".repeat(LIMITS.name / 2) + "b")).toThrow("too long");
  expect(() => tarGz([{ name: "x".repeat(101), bytes: Buffer.alloc(0) }])).toThrow("no room");
});

test("the engine's own tests stay behind, and those of a new game come", () => {
  const all = Bun.spawnSync(["git", "ls-files", "packages", "shaders"], { cwd: ROOT }).stdout.toString().trim().split("\n");
  const [taken, left] = [all.filter(ships), all.filter((p) => !ships(p))];
  expect(left.every((p) => p.endsWith("_tests.blood") || /^packages\/\w+\/tests\//.test(p))).toBe(true);
  expect(all.filter((p) => p.startsWith("packages/cli/templates/") && !taken.includes(p))).toEqual([]);
  expect(taken).toContain("packages/cli/templates/game/tests/package.blood");
  expect(taken).toContain("packages/core/licenses/blood.txt");
  expect(ships("examples/dev_proof/package.blood")).toBe(false);
});

test("a release supplies the browser runtime and vendored packages without Bun on the game author’s machine", () => {
  const files = releaseFiles(ROOT);
  const js = "packages/web_host/dist/sausage.js";
  expect(files).toContain(js);
  expect(readFileSync(join(ROOT, js), "utf8")).toContain("sausage_start");
  for (const name of ["bgpu", "baudio"]) expect(files).toContain(`third_party/${name}/LICENSE`);
  if (existsSync(join(ROOT, "tools/rendezvous.ts"))) expect(files).toContain("tools/rendezvous.ts");
});

test("each native library is there once, and both packages get it", () => {
  for (const p of ["one", "two"]) {
    put(`packages/${p}/package.blood`, `lib_dirs: ["vendor/lib"]`);
    put(`packages/${p}/vendor/lib/libSDL3.a`, "sdl");
    put(`packages/${p}/vendor/licenses/SDL3.txt`, "zlib");
  }
  put("packages/plain/package.blood", "");
  const made = vendor(root);
  expect(made.map((e) => e.name)).toEqual(["vendor/files/lib/libSDL3.a", "vendor/files/licenses/SDL3.txt", "vendor/packages.json"]);
  const files = [{ src: "files/lib/libSDL3.a", dst: "lib/libSDL3.a" }, { src: "files/licenses/SDL3.txt", dst: "licenses/SDL3.txt" }];
  expect(JSON.parse(made[2].bytes.toString())).toEqual({ schema_version: 1, packages: { one: files, two: files } });
  put("packages/two/vendor/lib/libSDL3.a", "another");
  expect(() => vendor(root)).toThrow("packages/two/vendor/lib/libSDL3.a is not the same");
  rmSync(join(root, "packages/two/vendor/licenses"), { recursive: true });
  expect(() => vendor(root)).toThrow("two are not built");
});

test("the workspace of a release has all packages and the pin, and nothing that stays behind", () => {
  const own = readFileSync(join(ROOT, "workspace.blood"), "utf8");
  const made = releaseWorkspace(own);
  const members = (t: string) => [...t.matchAll(/^\s*"([^"]+)",$/gm)].map((m) => m[1]);
  expect(members(made)).toEqual(members(own).filter((m) => m.startsWith("packages/") || m.startsWith("third_party/")));
  expect(made.match(/toolchain: ".*"/)).toEqual(own.match(/toolchain: ".*"/));
});

test("the description of a release names every archive, and none of another version", () => {
  const out = join(root, "out");
  put("VERSION", "1.2.3\n");
  put("workspace.blood", `Workspace {\n    toolchain: "0.0.24"\n}\n`);
  for (const c of [["git", "init", "-q"], ["git", "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "--allow-empty", "-m", "x"]]) Bun.spawnSync(c, { cwd: root });
  expect(() => { mkdirSync(out); describe(root, out); }).toThrow("no archive");
  for (const t of [TARGET, "windows-arm64"]) put(`out/${archiveName("1.2.3", t)}`, t);
  const r = describe(root, out, { sequence: 7, revoked: ["1.0.0"] });
  expect(r).toMatchObject({ sequence: 7, version: "1.2.3", tag: "v1.2.3", blood_toolchain: "0.0.24", revoked_versions: ["1.0.0"], targets: { "windows-arm64": { file: "sausage-1.2.3-windows-arm64.zip", sha256: sha256(Buffer.from("windows-arm64")), size: 13 } } });
  expect(Object.keys(r.targets).length).toBe(2);
  expect(readFileSync(join(out, "SHA256SUMS.txt"), "utf8").split("\n").length).toBe(3);
  put(`out/${archiveName("1.2.2", TARGET)}`, "old");
  expect(() => describe(root, out)).toThrow("no archive of 1.2.3");
});

test("describe enforces required targets when asked (ADR 0111)", () => {
  const out = join(root, "out");
  put("VERSION", "1.2.3\n");
  put("workspace.blood", `Workspace {\n    toolchain: "0.0.25"\n}\n`);
  for (const c of [["git", "init", "-q"], ["git", "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "--allow-empty", "-m", "x"]]) Bun.spawnSync(c, { cwd: root });
  put(`out/${archiveName("1.2.3", "linux-x86_64")}`, "lin");
  expect(() => describe(root, out, { required: RELEASE_TARGETS })).toThrow("missing required archives");
  put(`out/${archiveName("1.2.3", "windows-x86_64")}`, "win");
  put(`out/${archiveName("1.2.3", "macos-arm64")}`, "mac");
  const ok = describe(root, out, { required: RELEASE_TARGETS });
  expect(Object.keys(ok.targets).sort()).toEqual([...RELEASE_TARGETS].sort());
  put(`out/${archiveName("1.2.3", "linux-arm64")}`, "extra");
  expect(() => describe(root, out, { required: RELEASE_TARGETS })).toThrow("unexpected target archive");
});

test("the list of releases only grows, protects installers on older/retry releases, and accepts identical retries", () => {
  const site = join(root, "site");
  const add = (version: string, bytes = version) => {
    rmSync(join(root, "out"), { recursive: true, force: true });
    put("VERSION", `${version}\n`);
    put(`out/${archiveName(version, TARGET)}`, bytes);
    return addToSite(root, join(root, "out"), site);
  };
  put("workspace.blood", `Workspace {\n    toolchain: "0.0.24"\n}\n`);
  put("tools/install/install.sh", "sh-009");
  put("tools/install/install.ps1", "ps-009");
  for (const c of [["git", "init", "-q"], ["git", "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "--allow-empty", "-m", "x"]]) Bun.spawnSync(c, { cwd: root });
  const stable = () => JSON.parse(readFileSync(join(site, "release/stable.json"), "utf8"));
  expect(add("0.0.9")).toMatchObject({ version: "0.0.9", sequence: 1, changed: true, isLatest: true });
  put("tools/install/install.sh", "sh-010");
  put("tools/install/install.ps1", "ps-010");
  expect(add("0.0.10")).toMatchObject({ version: "0.0.10", sequence: 2, changed: true, isLatest: true });
  expect(readFileSync(join(site, "install.sh"), "utf8")).toBe("sh-010");

  // Revoke 0.0.8 and backfill older 0.0.7: stable.json stays on 0.0.10 and installers stay on 0.0.10.
  put("site/release/stable.json", JSON.stringify({ ...stable(), sequence: 3, revoked_versions: ["0.0.8"] }));
  put("tools/install/install.sh", "sh-007-old");
  put("tools/install/install.ps1", "ps-007-old");
  expect(add("0.0.7")).toMatchObject({ version: "0.0.10", sequence: 4, changed: true, isLatest: false });
  expect(stable()).toMatchObject({ version: "0.0.10", tag: "v0.0.10", sequence: 4, revoked_versions: ["0.0.8"] });
  expect(JSON.parse(readFileSync(join(site, "release/versions/v0.0.7.json"), "utf8"))).toMatchObject({ version: "0.0.7", sequence: 4 });
  expect(readFileSync(join(site, "install.sh"), "utf8")).toBe("sh-010");
  expect(readFileSync(join(site, "install.ps1"), "utf8")).toBe("ps-010");

  // Revoked version is rejected.
  expect(() => add("0.0.8")).toThrow("taken back");

  // Identical retry of 0.0.9 after intervening 0.0.10 & revocation succeeds as no-op without changing sequence or installers.
  const v9Before = readFileSync(join(site, "release/versions/v0.0.9.json"), "utf8");
  const stableBefore = readFileSync(join(site, "release/stable.json"), "utf8");
  expect(add("0.0.9", "0.0.9")).toMatchObject({ version: "0.0.10", sequence: 4, changed: false, isLatest: false });
  expect(readFileSync(join(site, "release/versions/v0.0.9.json"), "utf8")).toBe(v9Before);
  expect(readFileSync(join(site, "release/stable.json"), "utf8")).toBe(stableBefore);
  expect(readFileSync(join(site, "install.sh"), "utf8")).toBe("sh-010");

  // Differing bytes for an existing version are refused (both in checkSitePreflight and addToSite).
  expect(() => add("0.0.9", "0.0.9-tampered")).toThrow("out already with different bytes");
  expect(() => checkSitePreflight(root, join(root, "out"), site)).toThrow("out already with different bytes");
  expect([stable().sequence, existsSync(join(site, "release/versions/v0.0.8.json"))]).toEqual([4, false]);
  expect([isBefore("0.0.9", "0.0.10"), isBefore("0.1.0", "0.0.9"), isBefore("1.0.0", "1.0.0")]).toEqual([true, false, false]);
});

test("what a later glibc brought is found, in programs and in libraries", () => {
  expect([isLater("2.34", "2.31"), isLater("2.31", "2.31"), isLater("2.4", "2.31"), isLater("3.0", "2.31")]).toEqual([true, false, false, true]);
  expect(tooNew("game", "                 U dlopen@GLIBC_2.34\n                 U open@GLIBC_2.2.5\n0000 T main\n")).toEqual(["game needs a glibc after 2.31: dlopen@GLIBC_2.34"]);
  expect(tooNew("a.a", "\nx.o:\n                 U __isoc23_strtol\n                 U malloc\n                 w strlcpy_of_mine\n").length).toBe(1);
  expect(tooNew("a.a", "x.o:\n                 U malloc\n")).toEqual([]);
});
