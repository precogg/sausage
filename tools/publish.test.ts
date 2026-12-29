/**
 * Unit tests for ADR 0111 Slice 1: tag-last, idempotent publishing (`tools/lib/publish.ts`).
 *
 * Covers every pre-flight rejection, interruption & retry after each of steps 1–6 (including draft mismatch rejection,
 * post-step-4 public resume, post-14-day public-asset fallback, and older-version retry after an intervening newer
 * release or revocation leaving index.html, install.sh, install.ps1, and stable.json untouched).
 */
import { afterAll, expect, test, setDefaultTimeout } from "bun:test";
import { cpSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { basename, dirname, join } from "node:path";
import { RELEASE_TARGETS, archiveName, sha256 } from "./lib/package";
import {
  type ArtifactInfo,
  type CandidateManifest,
  type JobInfo,
  type PublishDeps,
  type ReleaseAssetInfo,
  type ReleaseInfo,
  type RunInfo,
  publishRelease,
} from "./lib/publish";

// Each test starts `git` dozens of times, which takes seconds on Windows.
setDefaultTimeout(60_000);

const roots: string[] = [];
afterAll(() => roots.forEach((r) => rmSync(r, { recursive: true, force: true })));

function git(cwd: string, ...args: string[]): string {
  const res = Bun.spawnSync(
    ["git", "-c", "user.name=T", "-c", "user.email=t@example.org", "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false", ...args],
    { cwd },
  );
  if (res.exitCode !== 0) throw new Error(`git ${args.join(" ")}: ${res.stderr.toString()}`);
  return res.stdout.toString().trim();
}

function writeFiles(dir: string, files: Record<string, string>): void {
  for (const [p, text] of Object.entries(files)) {
    mkdirSync(dirname(join(dir, p)), { recursive: true });
    writeFileSync(join(dir, p), text);
  }
}

type FakeWorld = {
  repoRoot: string;
  headSha: string;
  mainSha: string;
  siteBranchDir: string;
  run: RunInfo;
  jobs: JobInfo[];
  artifacts: ArtifactInfo[];
  artifactFiles: Map<number, Record<string, Uint8Array | string>>;
  tags: Map<string, string>;
  releases: Map<string, ReleaseInfo & { assetBytes: Map<string, Uint8Array> }>;
  siteBuilds: string[];
  siteCommits: string[];
  warnings: string[];
  failAt?: "createDraft" | "upload" | "createTag" | "publishDraft" | "publicDownload" | "commitSite";
  deps: PublishDeps;
};

function makeWorld(version = "0.0.2"): FakeWorld {
  const base = mkdtempSync(join(tmpdir(), "sausage-publish-test-"));
  roots.push(base);
  const repoRoot = join(base, "repo");
  const siteBranchDir = join(base, "release-site-store");
  mkdirSync(repoRoot, { recursive: true });
  mkdirSync(siteBranchDir, { recursive: true });

  git(repoRoot, "init", "-q");
  writeFiles(repoRoot, {
    VERSION: `${version}\n`,
    "workspace.blood": 'Workspace {\n    members: []\n    toolchain: "0.0.25"\n}\n',
    "docs/UPGRADE.md": `# Upgrading\n\n## ${version}\n\nNotes for ${version}.\n`,
    "tools/install/install.sh": `#!/bin/sh\n# installer ${version}\n`,
    "tools/install/install.ps1": `# ps1 installer ${version}\n`,
    ".github/workflows/release.yml": "name: Release\n",
  });
  git(repoRoot, "add", "-A");
  git(repoRoot, "commit", "-qm", `candidate ${version}`);
  const headSha = git(repoRoot, "rev-parse", "HEAD");
  const mainSha = headSha;

  const linName = archiveName(version, "linux-x86_64");
  const winName = archiveName(version, "windows-x86_64");
  const macName = archiveName(version, "macos-arm64");
  const linBytes = Buffer.from(`linux-${version}`);
  const winBytes = Buffer.from(`windows-${version}`);
  const macBytes = Buffer.from(`macos-${version}`);

  const manifest: CandidateManifest = {
    schema_version: 1,
    head_sha: headSha,
    version,
    artifacts: {
      linux: { id: 101, name: "linux" },
      windows: { id: 102, name: "windows" },
      macos: { id: 103, name: "macos" },
    },
  };

  const artifactFiles = new Map<number, Record<string, Uint8Array | string>>([
    [100, { "candidate-manifest.json": JSON.stringify(manifest, null, 2) }],
    [101, { [linName]: linBytes, "SHA256SUMS.txt": `${sha256(linBytes)}  ${linName}\n` }],
    [102, { [winName]: winBytes, "SHA256SUMS.txt": `${sha256(winBytes)}  ${winName}\n` }],
    [103, { [macName]: macBytes, "SHA256SUMS.txt": `${sha256(macBytes)}  ${macName}\n` }],
  ]);

  const world: FakeWorld = {
    repoRoot,
    headSha,
    mainSha,
    siteBranchDir,
    run: {
      id: 9001,
      path: ".github/workflows/release.yml",
      event: "workflow_dispatch",
      head_branch: "main",
      head_sha: headSha,
      status: "completed",
      conclusion: "success",
      run_attempt: 1,
    },
    jobs: [
      { name: "linux", status: "completed", conclusion: "success" },
      { name: "oldest", status: "completed", conclusion: "success" },
      { name: "play", status: "completed", conclusion: "success" },
      { name: "installers", status: "completed", conclusion: "success" },
      { name: "windows", status: "completed", conclusion: "success" },
      { name: "macos", status: "completed", conclusion: "success" },
      { name: "checks", status: "completed", conclusion: "success" },
      { name: "Suite (0)", status: "completed", conclusion: "success" },
      { name: "manifest", status: "completed", conclusion: "success" },
    ],
    artifacts: [
      { id: 100, name: "candidate-manifest", expired: false },
      { id: 101, name: "linux", expired: false },
      { id: 102, name: "windows", expired: false },
      { id: 103, name: "macos", expired: false },
    ],
    artifactFiles,
    tags: new Map(),
    releases: new Map(),
    siteBuilds: [],
    siteCommits: [],
    warnings: [],
    deps: undefined as unknown as PublishDeps,
  };

  let siteRev = 0;
  let lastSiteSha = "0".repeat(40);

  world.deps = {
    getRun: () => ({ ...world.run }),
    getRunJobs: () => world.jobs.map((j) => ({ ...j })),
    listRunArtifacts: () => world.artifacts.map((a) => ({ ...a })),
    downloadArtifact: (artifactId, destDir) => {
      const files = world.artifactFiles.get(artifactId);
      if (!files) throw new Error(`missing fake artifact ${artifactId}`);
      for (const [name, content] of Object.entries(files)) {
        writeFileSync(join(destDir, name), content);
      }
    },
    isAncestor: (root, sha, ref) => {
      const res = Bun.spawnSync(["git", "merge-base", "--is-ancestor", sha, ref], { cwd: root });
      return res.exitCode === 0;
    },
    addCandidateWorktree: (root, sha, destDir) => {
      git(root, "worktree", "add", "--detach", destDir, sha);
    },
    removeWorktree: (root, destDir) => {
      Bun.spawnSync(["git", "worktree", "remove", "--force", destDir], { cwd: root });
    },
    workflowDiff: (root, shaA, refB) => {
      const out = git(root, "diff", "--name-only", shaA, refB, "--", ".github/workflows");
      return out ? out.split("\n").filter(Boolean) : [];
    },
    resolveTagCommit: (_root, tag) => world.tags.get(tag),
    createTag: (_root, tag, sha) => {
      if (world.failAt === "createTag") throw new Error("simulated failure at step 3 (createTag)");
      world.tags.set(tag, sha);
    },
    getRelease: (tag) => {
      const r = world.releases.get(tag);
      if (!r) return undefined;
      return {
        tagName: r.tagName,
        targetCommitish: r.targetCommitish,
        isDraft: r.isDraft,
        body: r.body,
        assets: r.assets.map((a) => ({ ...a })),
      };
    },
    createDraftRelease: (tag, head, _title, notesFile) => {
      if (world.failAt === "createDraft") throw new Error("simulated failure at step 1 (createDraft)");
      world.releases.set(tag, {
        tagName: tag,
        targetCommitish: head,
        isDraft: true,
        body: readFileSync(notesFile, "utf8"),
        assets: [],
        assetBytes: new Map(),
      });
    },
    updateDraftRelease: (tag, head, _title, notesFile) => {
      const r = world.releases.get(tag)!;
      r.targetCommitish = head;
      r.body = readFileSync(notesFile, "utf8");
    },
    uploadReleaseAssets: (tag, files) => {
      if (world.failAt === "upload") throw new Error("simulated failure at step 1 (upload)");
      const r = world.releases.get(tag)!;
      for (const path of files) {
        const name = basename(path);
        const bytes = readFileSync(path);
        r.assetBytes.set(name, bytes);
        r.assets = r.assets.filter((a) => a.name !== name);
        r.assets.push({ name, size: bytes.length, digest: `sha256:${sha256(bytes)}` });
      }
    },
    downloadReleaseAssetAuth: (tag, asset, destFile) => {
      const r = world.releases.get(tag)!;
      writeFileSync(destFile, r.assetBytes.get(asset.name)!);
    },
    publishDraftRelease: (tag) => {
      if (world.failAt === "publishDraft") throw new Error("simulated failure at step 4 (publishDraft)");
      world.releases.get(tag)!.isDraft = false;
    },
    downloadPublicFile: (_repo, tag, file, destFile) => {
      if (world.failAt === "publicDownload") throw new Error("simulated failure at step 5 (publicDownload)");
      const r = world.releases.get(tag);
      if (!r || r.isDraft) throw new Error(`release ${tag} is not public`);
      const bytes = r.assetBytes.get(file);
      if (!bytes) throw new Error(`missing public asset ${file}`);
      writeFileSync(destFile, bytes);
    },
    prepareSiteWorktree: (_root, siteDir) => {
      mkdirSync(siteDir, { recursive: true });
      cpSync(world.siteBranchDir, siteDir, { recursive: true });
    },
    buildSite: (candidateRoot, siteDir) => {
      const ver = readFileSync(join(candidateRoot, "VERSION"), "utf8").trim();
      world.siteBuilds.push(ver);
      writeFileSync(join(siteDir, "index.html"), `<html>Sausage ${ver}</html>\n`);
    },
    commitAndPushSite: (siteDir, message) => {
      if (world.failAt === "commitSite") throw new Error("simulated failure at step 6 (commitSite)");
      // Compare siteDir against siteBranchDir to detect whether anything changed.
      const snap = (d: string) => {
        const files: Record<string, string> = {};
        const walk = (cur: string, rel = "") => {
          if (!existsSync(cur)) return;
          for (const entry of Bun.spawnSync(["ls", "-A", cur]).stdout.toString().split("\n").filter(Boolean).sort()) {
            const full = join(cur, entry);
            const r = rel ? `${rel}/${entry}` : entry;
            if (Bun.spawnSync(["test", "-d", full]).exitCode === 0) walk(full, r);
            else files[r] = sha256(readFileSync(full));
          }
        };
        walk(d);
        return JSON.stringify(files);
      };
      const changed = snap(siteDir) !== snap(world.siteBranchDir);
      if (changed) {
        rmSync(world.siteBranchDir, { recursive: true, force: true });
        mkdirSync(world.siteBranchDir, { recursive: true });
        cpSync(siteDir, world.siteBranchDir, { recursive: true });
        world.siteCommits.push(message);
        siteRev++;
        lastSiteSha = sha256(Buffer.from(`${message}-${siteRev}`)).slice(0, 40);
      }
      return { changed, sha: lastSiteSha };
    },
    compatSummary: () => "compat: all green",
    log: () => {},
    warn: (m) => world.warnings.push(m),
  };

  return world;
}

const runPublish = (w: FakeWorld, overrides: Partial<Parameters<typeof publishRelease>[0]> = {}) =>
  publishRelease(
    {
      runId: "9001",
      version: "0.0.2",
      repo: "precogg/sausage",
      ref: "refs/heads/main",
      root: w.repoRoot,
      checkVersions: () => [],
      ...overrides,
    },
    w.deps,
  );

test("happy path publishes draft -> verifies -> tags last -> publishes -> updates site", () => {
  const w = makeWorld("0.0.2");
  const out = join(w.repoRoot, ".gh-output");
  const res = runPublish(w, { githubOutput: out });
  expect(res).toMatchObject({ version: "0.0.2", tag: "v0.0.2", headSha: w.headSha, resumedState: "absent", siteChanged: true, usedPublicFallback: false });
  expect(w.tags.get("v0.0.2")).toBe(w.headSha);
  expect(w.releases.get("v0.0.2")?.isDraft).toBe(false);
  expect(readFileSync(join(w.siteBranchDir, "index.html"), "utf8")).toContain("0.0.2");
  expect(readFileSync(join(w.siteBranchDir, "install.sh"), "utf8")).toContain("0.0.2");
  expect(JSON.parse(readFileSync(join(w.siteBranchDir, "release/stable.json"), "utf8"))).toMatchObject({ version: "0.0.2", sequence: 1 });
  expect(readFileSync(out, "utf8")).toContain(`site_sha=${res.siteSha}`);
});

test("preflight rejects every bad input before mutating anything", () => {
  // Wrong publisher ref
  expect(() => runPublish(makeWorld(), { ref: "refs/heads/feature" })).toThrow("refs/heads/main");
  // Leading v on version
  expect(() => runPublish(makeWorld(), { version: "v0.0.2" })).toThrow("invalid version");
  // Wrong workflow
  const wWf = makeWorld();
  wWf.run.path = ".github/workflows/ci.yml";
  expect(() => runPublish(wWf)).toThrow("release.yml");
  // Non-dispatch trigger
  const wEv = makeWorld();
  wEv.run.event = "push";
  expect(() => runPublish(wEv)).toThrow("workflow_dispatch");
  // Non-main branch
  const wBr = makeWorld();
  wBr.run.head_branch = "dev";
  expect(() => runPublish(wBr)).toThrow("not main");
  // Red run
  const wRed = makeWorld();
  wRed.run.conclusion = "failure";
  expect(() => runPublish(wRed)).toThrow("not green");
  // Skipped job
  const wSkip = makeWorld();
  wSkip.jobs[1].conclusion = "skipped";
  expect(() => runPublish(wSkip)).toThrow("non-passing or skipped");
  // Missing manifest job
  const wNoMan = makeWorld();
  wNoMan.jobs = wNoMan.jobs.filter((j) => j.name !== "manifest");
  expect(() => runPublish(wNoMan)).toThrow("manifest");
  // Version mismatch
  expect(() => runPublish(makeWorld("0.0.2"), { version: "0.0.3" })).toThrow("VERSION at");
  // Tag on wrong commit
  const wTag = makeWorld();
  wTag.tags.set("v0.0.2", "deadbeef".repeat(5));
  expect(() => runPublish(wTag)).toThrow("already exists on deadbeef");
  // Workflow changed on main before tag exists
  const wDiff = makeWorld();
  writeFiles(wDiff.repoRoot, { ".github/workflows/release.yml": "name: Release changed\n" });
  git(wDiff.repoRoot, "add", "-A");
  git(wDiff.repoRoot, "commit", "-qm", "edit workflow");
  expect(() => runPublish(wDiff)).toThrow(".github/workflows differs");
  // Manual tag on headSha authorizes resuming even when main edited publish.yml
  wDiff.tags.set("v0.0.2", wDiff.headSha);
  expect(runPublish(wDiff).tag).toBe("v0.0.2");
});

test("preflight rejects tampered or extra artifacts, bad draft target/assets, and revoked versions before public mutation", () => {
  // Extra archive in platform artifact
  const wExtra = makeWorld();
  wExtra.artifactFiles.get(101)!["extra.tar.gz"] = "bad";
  expect(() => runPublish(wExtra)).toThrow("must contain exactly");

  // SHA256SUMS.txt mismatch inside job artifact
  const wHash = makeWorld();
  wHash.artifactFiles.get(101)!["SHA256SUMS.txt"] = `${"0".repeat(64)}  ${archiveName("0.0.2", "linux-x86_64")}\n`;
  expect(() => runPublish(wHash)).toThrow("SHA256SUMS.txt mismatch");

  // Draft targeting another commit is refused
  const wDraftCommit = makeWorld();
  wDraftCommit.releases.set("v0.0.2", {
    tagName: "v0.0.2",
    targetCommitish: "1".repeat(40),
    isDraft: true,
    body: "",
    assets: [],
    assetBytes: new Map(),
  });
  expect(() => runPublish(wDraftCommit)).toThrow("existing draft v0.0.2 targets");

  // Draft containing unexpected extra asset is refused
  const wDraftExtra = makeWorld();
  wDraftExtra.releases.set("v0.0.2", {
    tagName: "v0.0.2",
    targetCommitish: wDraftExtra.headSha,
    isDraft: true,
    body: "",
    assets: [{ name: "rogue.bin", size: 3 }],
    assetBytes: new Map([["rogue.bin", Buffer.from("bad")]]),
  });
  expect(() => runPublish(wDraftExtra)).toThrow("unexpected assets: rogue.bin");

  // Revoked version fails BEFORE creating any draft or tag
  const wRev = makeWorld();
  writeFiles(wRev.siteBranchDir, {
    "release/stable.json": JSON.stringify({ schema_version: 1, sequence: 3, version: "0.0.1", revoked_versions: ["0.0.2"] }),
  });
  expect(() => runPublish(wRev)).toThrow("taken back");
  expect(wRev.releases.size).toBe(0);
  expect(wRev.tags.size).toBe(0);
});

test("idempotent recovery finishes cleanly after failure at any step 1-6", () => {
  for (const step of ["createDraft", "upload", "createTag", "publishDraft", "publicDownload", "commitSite"] as const) {
    const w = makeWorld("0.0.2");
    w.failAt = step;
    expect(() => runPublish(w)).toThrow(`simulated failure`);
    w.failAt = undefined;
    const res = runPublish(w);
    expect(res.tag).toBe("v0.0.2");
    expect(w.tags.get("v0.0.2")).toBe(w.headSha);
    expect(w.releases.get("v0.0.2")?.isDraft).toBe(false);
    expect(JSON.parse(readFileSync(join(w.siteBranchDir, "release/stable.json"), "utf8"))).toMatchObject({ version: "0.0.2", sequence: 1 });
  }
});

test("resuming an older public release after an intervening newer release & revocation leaves homepage, installers, and stable.json untouched", () => {
  const w = makeWorld("0.0.2");
  expect(runPublish(w).siteChanged).toBe(true);
  expect(w.siteCommits).toHaveLength(1);

  // Simulate a newer release 0.0.3 (with updated homepage, installers, and a revocation of 0.0.1) landing later on release-site.
  writeFiles(w.siteBranchDir, {
    "index.html": "<html>Sausage 0.0.3</html>\n",
    "install.sh": "#!/bin/sh\n# installer 0.0.3\n",
    "install.ps1": "# ps1 installer 0.0.3\n",
    "release/stable.json": JSON.stringify({ schema_version: 1, sequence: 5, version: "0.0.3", tag: "v0.0.3", revoked_versions: ["0.0.1"] }, null, 2) + "\n",
  });
  // Also simulate manual typo fix in GitHub release notes (should warn, not fail).
  w.releases.get("v0.0.2")!.body += "\nFixed typo in notes.";

  // Retry publishing 0.0.2: must succeed without rolling back index.html, install.*, or stable.json, and without an empty commit.
  const retry = runPublish(w);
  expect(retry).toMatchObject({ resumedState: "public", siteChanged: false, usedPublicFallback: false });
  expect(w.warnings.some((m) => m.includes("body differs"))).toBe(true);
  expect(readFileSync(join(w.siteBranchDir, "index.html"), "utf8")).toBe("<html>Sausage 0.0.3</html>\n");
  expect(readFileSync(join(w.siteBranchDir, "install.sh"), "utf8")).toBe("#!/bin/sh\n# installer 0.0.3\n");
  expect(readFileSync(join(w.siteBranchDir, "install.ps1"), "utf8")).toBe("# ps1 installer 0.0.3\n");
  expect(JSON.parse(readFileSync(join(w.siteBranchDir, "release/stable.json"), "utf8"))).toMatchObject({ version: "0.0.3", sequence: 5 });
  expect(w.siteCommits).toHaveLength(1);

  // Post-14-day public resume: expire workflow artifacts and ensure resume still succeeds from verified public assets.
  for (const a of w.artifacts) a.expired = true;
  const expiredRetry = runPublish(w);
  expect(expiredRetry).toMatchObject({ resumedState: "public", siteChanged: false, usedPublicFallback: true });

  // Differing public asset bytes are strictly refused.
  w.artifacts.forEach((a) => (a.expired = false));
  const lin = archiveName("0.0.2", "linux-x86_64");
  w.releases.get("v0.0.2")!.assetBytes.set(lin, Buffer.from("tampered-bytes-different-len"));
  w.releases.get("v0.0.2")!.assets = w.releases.get("v0.0.2")!.assets.map((a) => (a.name === lin ? { ...a, size: 28 } : a));
  expect(() => runPublish(w)).toThrow("has size 28");
});
