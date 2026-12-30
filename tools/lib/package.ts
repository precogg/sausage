/**
 * The archive of one release for the system that it runs on (ADR 0104): the command, the engine's packages, the native libraries
 * once each, the guides, and who made what. `sausage toolchain install` unpacks it as it is.
 */
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { type Entry, tarGz, zip } from "./archive";
import { WINDOWS, capture, program, run } from "./run";

const OS = { linux: "linux", darwin: "macos", win32: "windows" }[process.platform as string];
/** As `target_name` in packages/cli/src/version.blood. */
export const TARGET = `${OS}-${process.arch === "arm64" ? "arm64" : "x86_64"}`;

/** The official release targets required when publishing a release. */
export const RELEASE_TARGETS = ["linux-x86_64", "windows-x86_64", "macos-arm64"] as const;

export const archiveName = (version: string, target: string): string => `sausage-${version}-${target}.${target.startsWith("windows") ? "zip" : "tar.gz"}`;
export const sha256 = (bytes: Uint8Array): string => createHash("sha256").update(bytes).digest("hex");

const TEMPLATE = "packages/cli/templates/";
const BUILD_DEPS = "Run `bun tools/build_deps.ts --with voice`";

/** Whether a file of the repository goes into a release: not what only tests the engine, but all that a new game starts with. */
export function ships(path: string): boolean {
  if (path === "tools/rendezvous.ts") return true;
  if (path.startsWith(TEMPLATE)) return true;
  return /^(packages|shaders|third_party)\//.test(path) && !path.endsWith("_tests.blood") && !/^packages\/[^/]+\/tests\//.test(path);
}

/** The files below `folder`, as paths from there. */
function below(folder: string, at = ""): string[] {
  return readdirSync(join(folder, at), { withFileTypes: true }).flatMap((e) => (e.isDirectory() ? below(folder, `${at}${e.name}/`) : [`${at}${e.name}`]));
}

type VendorFile = { src: string; dst: string };

/** The native libraries of all packages, each file once, and the list that says which package gets it. */
export function vendor(root: string): Entry[] {
  const files = new Map<string, Entry>();
  const packages: Record<string, VendorFile[]> = {};
  const missing: string[] = [];
  for (const name of readdirSync(join(root, "packages")).sort()) {
    const manifest = join(root, "packages", name, "package.blood");
    if (!existsSync(manifest) || !readFileSync(manifest, "utf8").includes('"vendor/lib"')) continue;
    const from = join(root, "packages", name, "vendor");
    const has = (part: string) => existsSync(join(from, part)) && readdirSync(join(from, part)).length > 0;
    if (!has("lib") || !has("licenses")) {
      missing.push(name);
      continue;
    }
    packages[name] = below(from).sort().map((dst) => {
      const [src, bytes] = [`files/${dst}`, readFileSync(join(from, dst))];
      const old = files.get(src);
      if (old && !bytes.equals(old.bytes)) throw new Error(`packages/${name}/vendor/${dst} is not the same file as that of another package. ${BUILD_DEPS}`);
      files.set(src, { name: `vendor/${src}`, bytes });
      return { src, dst };
    });
  }
  if (missing.length) throw new Error(`the native libraries of ${missing.join(", ")} are not built. ${BUILD_DEPS}`);
  return [...files.values(), text("vendor/packages.json", `${JSON.stringify({ schema_version: 1, packages }, null, 2)}\n`)];
}

const text = (name: string, content: string): Entry => ({ name, bytes: Buffer.from(content) });

/** workspace.blood of a release: the engine's packages, without the examples that stay behind. */
export function releaseWorkspace(own: string): string {
  return own.replace(/^\s*"(?!packages\/|third_party\/)[^"]*",\n/gm, "");
}

/** What an agent reads: how to work with the engine, and every topic of `sausage guide`. */
function skill(root: string, version: string, cli: string): Entry[] {
  const guide = (topic: string): string => {
    const said = capture([cli, "--json", "guide", topic]);
    if (!said) throw new Error(`\`sausage guide ${topic}\` failed`);
    return JSON.parse(said).content;
  };
  const overview = guide("overview");
  const topics = overview.match(/^Topics: (.+)$/m)?.[1].split(", ") ?? [];
  if (topics.length < 2) throw new Error("`sausage guide` lists no topics");
  return [
    text("share/skill/SKILL.md", readFileSync(join(root, "skills/sausage/SKILL.md"), "utf8")),
    text("share/skill/.version", `${version}\n`),
    ...topics.map((t) => text(`share/skill/references/${t}.md`, `${(t === "overview" ? overview : guide(t)).trimEnd()}\n`)),
  ];
}

/** The browser runtime is generated and ignored by git. Always rebuild it for a release. */
export function releaseFiles(root: string): string[] {
  const tracked = capture(["git", "ls-files", "-z", "packages", "shaders", "third_party", "tools/rendezvous.ts"], root)
    ?.split("\0").filter((p) => p && ships(p) && existsSync(join(root, p)));
  if (!tracked?.length) throw new Error("git lists no files of the engine");
  run(["bun", "tools/build_web_runtime.ts"], { cwd: root });
  return [...new Set([...tracked, "packages/web_host/dist/sausage.js"])];
}

export type Packed = { path: string; file: string; version: string; sha256: string; size: number; files: number };

/** Builds the command and writes the archive into `out`, with SHA256SUMS.txt and the description of the release beside it. */
export function packageRelease(root: string, out: string, dirty: boolean): Packed {
  verifyThirdParty(root);
  const changed = capture(["git", "status", "--porcelain"], root);
  if (changed !== "" && !dirty) throw new Error("the checkout has changes that are in no commit. Commit them, or pass --dirty for an archive to try out");
  const version = readFileSync(join(root, "VERSION"), "utf8").trim();
  const upgrade = readFileSync(join(root, "docs/UPGRADE.md"), "utf8");
  if (!upgrade.split(/\r?\n/).includes(`## ${version}`)) throw new Error(`docs/UPGRADE.md has no section "## ${version}". Say there what a game has to change`);
  const natives = vendor(root);
  const tracked = releaseFiles(root);

  const built = mkdtempSync(join(tmpdir(), "sausage-package-"));
  try {
    const cli = join(built, program("sausage"));
    // Nothing is fetched where that has happened before.
    run(["blood", "pkg", "fetch"], { cwd: root });
    run(["blood", "build", "packages/cli", "--release", "-o", cli], { cwd: root });
    const same = ["package.lock", "LICENSE-MIT", "LICENSE-APACHE", "THIRD_PARTY_NOTICES.md", ...tracked];
    const entries: Entry[] = [
      { name: program("sausage"), bytes: readFileSync(cli), run: true },
      text(".sausage-version", `${version}\n`),
      text("workspace.blood", releaseWorkspace(readFileSync(join(root, "workspace.blood"), "utf8"))),
      text("share/migrations/UPGRADE.md", upgrade),
      ...same.map((name) => ({ name, bytes: readFileSync(join(root, name)) })),
      ...natives,
      ...skill(root, version, cli),
    ];
    const bytes = WINDOWS ? zip(entries) : tarGz(entries);
    const file = archiveName(version, TARGET);
    mkdirSync(out, { recursive: true });
    // Of another version, or of one that was packed before.
    for (const old of readdirSync(out)) if (/^(sausage-.*\.(tar\.gz|zip)|SHA256SUMS\.txt|v[\d.]+\.json)$/.test(old)) rmSync(join(out, old));
    writeFileSync(join(out, file), bytes);
    describe(root, out);
    return { path: join(out, file), file, version, sha256: sha256(bytes), size: bytes.length, files: entries.length };
  } finally {
    rmSync(built, { recursive: true, force: true });
  }
}

/**
 * Writes SHA256SUMS.txt and v<version>.json for all archives in `out`: the release as `sausage toolchain install` reads it.
 * Who publishes it gives it its place in the row of releases, and the versions that were taken back.
 */
export function describe(
  root: string,
  out: string,
  { sequence = 1, revoked = [] as string[], required }: { sequence?: number; revoked?: string[]; required?: readonly string[] } = {},
): any {
  const version = readFileSync(join(root, "VERSION"), "utf8").trim();
  const targets: Record<string, { file: string; sha256: string; size: number }> = {};
  for (const file of readdirSync(out).sort()) {
    const target = file.match(/^sausage-.*?-([a-z]+-(?:x86_64|arm64))\.(?:tar\.gz|zip)$/)?.[1];
    if (!target) continue;
    if (file !== archiveName(version, target)) throw new Error(`${join(out, file)} is no archive of ${version}`);
    const bytes = readFileSync(join(out, file));
    targets[target] = { file, sha256: sha256(bytes), size: bytes.length };
  }
  if (!Object.keys(targets).length) throw new Error(`no archive of ${version} is in ${out}`);
  if (required) {
    const missing = required.filter((t) => !(t in targets));
    if (missing.length) throw new Error(`missing required archive${missing.length > 1 ? "s" : ""} of ${version} in ${out}: ${missing.join(", ")}`);
    const extra = Object.keys(targets).filter((t) => !required.includes(t));
    if (extra.length) throw new Error(`unexpected target archive${extra.length > 1 ? "s" : ""} of ${version} in ${out}: ${extra.join(", ")}`);
  }
  const release = {
    schema_version: 1, sequence, version,
    blood_toolchain: readFileSync(join(root, "workspace.blood"), "utf8").match(/^\s*toolchain: "([^"]*)"/m)![1],
    tag: `v${version}`,
    released_at: new Date(Number(capture(["git", "log", "-1", "--format=%ct"], root)) * 1000).toISOString().replace(".000Z", "Z"),
    notes_url: `https://github.com/precogg/sausage/releases/tag/v${version}`,
    revoked_versions: revoked, targets,
  };
  writeFileSync(join(out, "SHA256SUMS.txt"), Object.values(targets).map((t) => `${t.sha256}  ${t.file}\n`).join(""));
  writeFileSync(join(out, `v${version}.json`), `${JSON.stringify(release, null, 2)}\n`);
  return release;
}

/** Same runtime tree and replacement patches as cli.third_party. */
export function verifyThirdParty(root: string): void {
  const dir = join(root, "third_party");
  const manifest = Bun.TOML.parse(readFileSync(join(dir, "manifest.toml"), "utf8")) as {
    packages: { name: string; members: string[]; notices: string[]; patches: string[]; upstream_hash: string; patched_hash: string }[];
  };
  for (const p of manifest.packages) {
    const folder = join(dir, p.name);
    const paths = below(folder).sort();
    for (const file of [...p.notices, ...p.patches, ...p.members.map(m => m + "/package.blood")]) {
      if (!paths.includes(file)) throw new Error(`missing third_party/${p.name}/${file}`);
    }
    for (const key of ["upstream_hash", "patched_hash"] as const) {
      const lines = paths.map(file => {
        const original = key === "upstream_hash" && p.patches.includes(file);
        const path = original ? join(dir, "patches", p.name, file + ".before") : join(folder, file);
        return `${sha256(readFileSync(path))}  ${file}\n`;
      });
      if (sha256(Buffer.from(lines.join(""))) !== p[key]) throw new Error(`third_party/${p.name} differs from ${key}`);
    }
  }
}
