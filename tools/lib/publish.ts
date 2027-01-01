/**
 * Tag-last, idempotent release publisher (ADR 0111, section 5).
 *
 * Verifies a green `release.yml` candidate run from `main`, reads all release inputs from a detached worktree at `head_sha`,
 * binds to exact producer artifact IDs from `candidate-manifest`, and runs the 6-step idempotent publish sequence:
 *   1. Create or reuse a matching draft release (with UPGRADE.md notes and 4 assets)
 *   2. Verify the draft's exact 4-asset set, sizes, and SHA-256 digests on GitHub
 *   3. Create tag `vX.Y.Z` on `head_sha` (no-op if already on `head_sha`)
 *   4. Flip the draft public
 *   5. Download all 4 assets unauthenticated and verify byte/SHA-256 equality
 *   6. Update `release-site` (updating homepage & installers only when `stable.json` advances to `X.Y.Z`), push if dirty, emit `site_sha`
 */
import { appendFileSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { RELEASE_TARGETS, archiveName, describe, sha256 } from "./package";
import { capture, run } from "./run";
import { addToSite, checkSitePreflight } from "./site";
import { PLAIN } from "./versions";

export const PLATFORM_TARGETS = [
  ["linux", "linux-x86_64"],
  ["windows", "windows-x86_64"],
  ["macos", "macos-arm64"],
] as const;

export type RunInfo = {
  id: number;
  path: string;
  event: string;
  head_branch: string;
  head_sha: string;
  status: string;
  conclusion: string | null;
  run_attempt: number;
};

export type JobInfo = {
  name: string;
  status: string;
  conclusion: string | null;
};

export type ArtifactInfo = {
  id: number;
  name: string;
  expired: boolean;
  digest?: string | null;
  created_at?: string;
};

export type ReleaseAssetInfo = {
  id?: number;
  name: string;
  size: number;
  digest?: string | null;
};

export type ReleaseInfo = {
  tagName: string;
  targetCommitish: string;
  isDraft: boolean;
  body: string;
  assets: ReleaseAssetInfo[];
};

export type CandidateArtifactRef = { id: number; name: string; digest?: string };

export type CandidateManifest = {
  schema_version: 1;
  head_sha: string;
  version: string;
  images?: { maker?: string; player?: string; ci?: string };
  artifacts: {
    linux: CandidateArtifactRef;
    windows: CandidateArtifactRef;
    macos: CandidateArtifactRef;
  };
};

export type PublishOptions = {
  runId: string;
  version: string;
  repo: string;
  ref: string;
  root: string;
  githubOutput?: string;
  stepSummary?: string;
  checkVersions: (root: string) => string[];
};

export type PublishResult = {
  version: string;
  tag: string;
  headSha: string;
  siteSha: string;
  resumedState: "absent" | "draft" | "public";
  siteChanged: boolean;
  usedPublicFallback: boolean;
};

export type PublishDeps = {
  getRun: (runId: string) => RunInfo;
  getRunJobs: (runId: string) => JobInfo[];
  listRunArtifacts: (runId: string) => ArtifactInfo[];
  downloadArtifact: (artifactId: number, destDir: string, expectedDigest?: string | null) => void;
  isAncestor: (root: string, ancestorSha: string, descendantRef: string) => boolean;
  addCandidateWorktree: (root: string, sha: string, destDir: string) => void;
  removeWorktree: (root: string, destDir: string) => void;
  workflowDiff: (root: string, shaA: string, refB: string) => string[];
  resolveTagCommit: (root: string, tag: string) => string | undefined;
  createTag: (root: string, tag: string, sha: string) => void;
  getRelease: (tag: string) => ReleaseInfo | undefined;
  createDraftRelease: (tag: string, headSha: string, title: string, notesFile: string) => void;
  updateDraftRelease: (tag: string, headSha: string, title: string, notesFile: string) => void;
  uploadReleaseAssets: (tag: string, files: string[]) => void;
  downloadReleaseAssetAuth: (tag: string, asset: ReleaseAssetInfo, destFile: string) => void;
  publishDraftRelease: (tag: string) => void;
  downloadPublicFile: (repo: string, tag: string, file: string, destFile: string) => void;
  prepareSiteWorktree: (root: string, siteDir: string) => void;
  buildSite: (candidateRoot: string, siteDir: string) => void;
  commitAndPushSite: (siteDir: string, message: string) => { changed: boolean; sha: string };
  compatSummary: (candidateRoot: string) => string;
  log: (msg: string) => void;
  warn: (msg: string) => void;
};

function parseSha256Sums(text: string): Map<string, string> {
  const map = new Map<string, string>();
  for (const raw of text.split(/\r?\n/)) {
    const line = raw.trim();
    if (!line) continue;
    const match = line.match(/^([0-9a-f]{64})\s+\*?(.+)$/i);
    if (!match) throw new Error(`malformed SHA256SUMS.txt line: ${line}`);
    const [, hash, file] = match;
    if (map.has(file)) throw new Error(`duplicate entry in SHA256SUMS.txt: ${file}`);
    map.set(file, hash.toLowerCase());
  }
  return map;
}

function normalizeDigest(digest?: string | null): string | undefined {
  if (!digest) return undefined;
  const m = digest.trim().match(/^(?:sha256:)?([0-9a-f]{64})$/i);
  return m ? m[1].toLowerCase() : undefined;
}

export function assertValidRun(info: RunInfo, runId: string): void {
  if (info.path !== ".github/workflows/release.yml") {
    throw new Error(`run ${runId} is for ${info.path}, not .github/workflows/release.yml`);
  }
  if (info.event !== "workflow_dispatch") {
    throw new Error(`run ${runId} was started by ${info.event}, not workflow_dispatch`);
  }
  if (info.head_branch !== "main") {
    throw new Error(`run ${runId} ran on branch ${info.head_branch}, not main`);
  }
  if (info.status !== "completed" || info.conclusion !== "success") {
    throw new Error(`run ${runId} is not green (status=${info.status}, conclusion=${info.conclusion ?? "none"})`);
  }
}

function assertValidJobs(jobs: JobInfo[], runId: string): void {
  if (!jobs.length) throw new Error(`run ${runId} has no jobs`);
  const bad = jobs.filter((j) => j.status !== "completed" || j.conclusion !== "success");
  if (bad.length) {
    throw new Error(`run ${runId} has non-passing or skipped jobs: ${bad.map((j) => `${j.name} (${j.status}/${j.conclusion ?? "none"})`).join(", ")}`);
  }
  if (!jobs.some((j) => j.name === "manifest")) {
    throw new Error(`run ${runId} has no passing manifest job`);
  }
}

function expectedAssetFiles(version: string): string[] {
  return ["SHA256SUMS.txt", ...RELEASE_TARGETS.map((t) => archiveName(version, t))].sort();
}

function verifyUnauthenticatedDownloads(
  deps: PublishDeps,
  repo: string,
  tag: string,
  distDir: string,
  verifyDir: string,
): void {
  mkdirSync(verifyDir, { recursive: true });
  const expectedSums = readFileSync(join(distDir, "SHA256SUMS.txt"), "utf8");
  const downloadedSumsPath = join(verifyDir, "SHA256SUMS.txt");
  deps.downloadPublicFile(repo, tag, "SHA256SUMS.txt", downloadedSumsPath);
  const downloadedSums = readFileSync(downloadedSumsPath, "utf8");
  if (downloadedSums !== expectedSums) {
    throw new Error(`public SHA256SUMS.txt for ${tag} differs from the candidate's`);
  }
  const sums = parseSha256Sums(expectedSums);
  for (const [file, wantHash] of sums) {
    const dest = join(verifyDir, file);
    deps.downloadPublicFile(repo, tag, file, dest);
    const gotHash = sha256(readFileSync(dest));
    if (gotHash !== wantHash) {
      throw new Error(`public ${file} for ${tag} has sha256 ${gotHash}, expected ${wantHash}`);
    }
  }
}

/**
 * Executes the full ADR 0111 section 5 publish protocol.
 */
export function publishRelease(options: PublishOptions, deps: PublishDeps): PublishResult {
  const { runId, repo, ref, root, checkVersions } = options;
  const version = options.version.trim();
  if (!PLAIN.test(version)) {
    throw new Error(`invalid version "${options.version}": expected bare X.Y.Z without leading v`);
  }
  if (!/^\d+$/.test(runId.trim())) {
    throw new Error(`invalid run ID "${runId}": expected a numeric workflow run ID`);
  }
  if (ref !== "refs/heads/main") {
    throw new Error(`publish.yml must run on refs/heads/main, not ${ref || "(unset)"}`);
  }

  const tag = `v${version}`;
  const runInfo = deps.getRun(runId);
  assertValidRun(runInfo, runId);
  assertValidJobs(deps.getRunJobs(runId), runId);

  const headSha = runInfo.head_sha;
  if (!deps.isAncestor(root, headSha, "HEAD")) {
    throw new Error(`candidate commit ${headSha} is not in the history of main`);
  }

  const scratch = mkdtempSync(join(tmpdir(), "sausage-publish-"));
  const candidateRoot = join(scratch, "candidate");
  const distDir = join(scratch, "dist");
  const siteDir = join(scratch, "site");
  const verifyDir = join(scratch, "verify");
  mkdirSync(distDir, { recursive: true });

  try {
    deps.addCandidateWorktree(root, headSha, candidateRoot);
    const candidateVersion = readFileSync(join(candidateRoot, "VERSION"), "utf8").trim();
    if (candidateVersion !== version) {
      throw new Error(`VERSION at ${headSha.slice(0, 12)} is ${candidateVersion}, not ${version}`);
    }
    const versionErrors = checkVersions(candidateRoot);
    if (versionErrors.length) {
      throw new Error(`release.ts check failed at ${headSha.slice(0, 12)}:\n${versionErrors.join("\n")}`);
    }

    const compat = deps.compatSummary(candidateRoot);
    const summaryBlock = [
      `## Publish ${tag}`,
      `- Candidate run: \`${runId}\` (attempt ${runInfo.run_attempt})`,
      `- Commit: \`${headSha}\``,
      `- Note: verify \`dev_proof\` and the \`compat.ts\` table below for \`${headSha.slice(0, 12)}\`.`,
      "",
      "```text",
      compat,
      "```",
      "",
    ].join("\n");
    deps.log(summaryBlock);
    if (options.stepSummary) appendFileSync(options.stepSummary, summaryBlock);

    const tagSha = deps.resolveTagCommit(root, tag);
    if (tagSha && tagSha !== headSha) {
      throw new Error(`tag ${tag} already exists on ${tagSha.slice(0, 12)}, not candidate ${headSha.slice(0, 12)}`);
    }
    if (!tagSha) {
      const changedWorkflows = deps.workflowDiff(root, headSha, "HEAD");
      if (changedWorkflows.length) {
        throw new Error(
          `.github/workflows differs between ${headSha.slice(0, 12)} and main (${changedWorkflows.join(", ")}). ` +
          `If publish.yml was fixed on main after the green run, push tag ${tag} to ${headSha} manually to authorize resuming.`,
        );
      }
    }

    const existingRelease = deps.getRelease(tag);
    const state: "absent" | "draft" | "public" = !existingRelease ? "absent" : existingRelease.isDraft ? "draft" : "public";
    if (state === "draft" && existingRelease!.targetCommitish !== headSha) {
      throw new Error(`existing draft ${tag} targets ${existingRelease!.targetCommitish}, not ${headSha}`);
    }
    if (state === "public") {
      if (!tagSha) {
        throw new Error(`existing public release ${tag} has no matching tag on ${headSha.slice(0, 12)}`);
      }
      if (existingRelease!.targetCommitish && existingRelease!.targetCommitish !== headSha && existingRelease!.targetCommitish !== tag) {
        // GitHub sometimes stores "main" in target_commitish if created via branch before tag; tagSha already proves exact commit.
        deps.warn(`public release ${tag} target_commitish is "${existingRelease!.targetCommitish}" (tag ${tag} points to ${headSha.slice(0, 12)})`);
      }
    }

    const expectedNames = expectedAssetFiles(version);
    const runArtifacts = deps.listRunArtifacts(runId);
    const manifestArtifact = runArtifacts
      .filter((a) => a.name === "candidate-manifest" && !a.expired)
      .sort((a, b) => b.id - a.id)[0];

    let usedPublicFallback = false;
    const canUseArtifacts = (() => {
      if (!manifestArtifact) return false;
      const manifestDir = join(scratch, "manifest");
      mkdirSync(manifestDir, { recursive: true });
      deps.downloadArtifact(manifestArtifact.id, manifestDir, manifestArtifact.digest);
      const manifestPath = join(manifestDir, "candidate-manifest.json");
      if (!existsSync(manifestPath)) throw new Error(`candidate-manifest artifact ${manifestArtifact.id} has no candidate-manifest.json`);
      const manifest = JSON.parse(readFileSync(manifestPath, "utf8")) as CandidateManifest;
      if (manifest.schema_version !== 1) throw new Error(`unsupported candidate-manifest schema_version: ${manifest.schema_version}`);
      if (manifest.head_sha !== headSha) throw new Error(`candidate-manifest head_sha ${manifest.head_sha} != run head_sha ${headSha}`);
      if (manifest.version !== version) throw new Error(`candidate-manifest version ${manifest.version} != ${version}`);

      for (const [platform] of PLATFORM_TARGETS) {
        const refEntry = manifest.artifacts?.[platform];
        if (!refEntry || !Number.isSafeInteger(refEntry.id) || refEntry.name !== platform) {
          throw new Error(`candidate-manifest is missing valid artifact binding for ${platform}`);
        }
        const art = runArtifacts.find((a) => a.id === refEntry.id);
        if (!art || art.name !== platform) {
          throw new Error(`candidate-manifest references artifact ${refEntry.id} (${platform}) which is absent from run ${runId}`);
        }
        if (art.expired) return false;
      }

      for (const [platform, target] of PLATFORM_TARGETS) {
        const refEntry = manifest.artifacts[platform];
        const art = runArtifacts.find((a) => a.id === refEntry.id)!;
        const platformDir = join(scratch, "artifacts", platform);
        mkdirSync(platformDir, { recursive: true });
        deps.downloadArtifact(art.id, platformDir, refEntry.digest ?? art.digest);
        const archives = readdirSync(platformDir).filter((f) => /\.(tar\.gz|zip)$/.test(f)).sort();
        const expectedArchive = archiveName(version, target);
        if (archives.length !== 1 || archives[0] !== expectedArchive) {
          throw new Error(`artifact ${platform} (${art.id}) must contain exactly ${expectedArchive}, found: ${archives.join(", ") || "(none)"}`);
        }
        const sumsPath = join(platformDir, "SHA256SUMS.txt");
        if (!existsSync(sumsPath)) {
          throw new Error(`artifact ${platform} (${art.id}) is missing SHA256SUMS.txt`);
        }
        const jobSums = parseSha256Sums(readFileSync(sumsPath, "utf8"));
        const archivePath = join(platformDir, expectedArchive);
        const actualHash = sha256(readFileSync(archivePath));
        const jobHash = jobSums.get(expectedArchive);
        if (!jobHash || jobHash !== actualHash) {
          throw new Error(`artifact ${platform} (${art.id}) SHA256SUMS.txt mismatch for ${expectedArchive}: expected ${jobHash ?? "(missing)"}, got ${actualHash}`);
        }
        copyFileSync(archivePath, join(distDir, expectedArchive));
      }
      return true;
    })();

    if (!canUseArtifacts) {
      if (state !== "public") {
        throw new Error(`candidate artifacts for run ${runId} are missing or expired; run release.yml on main again`);
      }
      usedPublicFallback = true;
      const pubNames = existingRelease!.assets.map((a) => a.name).sort();
      if (JSON.stringify(pubNames) !== JSON.stringify(expectedNames)) {
        throw new Error(`public release ${tag} assets [${pubNames.join(", ")}] do not match expected [${expectedNames.join(", ")}]`);
      }
      const pubSumsPath = join(distDir, "SHA256SUMS.txt");
      deps.downloadPublicFile(repo, tag, "SHA256SUMS.txt", pubSumsPath);
      const pubSums = parseSha256Sums(readFileSync(pubSumsPath, "utf8"));
      for (const [, target] of PLATFORM_TARGETS) {
        const file = archiveName(version, target);
        const want = pubSums.get(file);
        if (!want) throw new Error(`public SHA256SUMS.txt for ${tag} is missing ${file}`);
        const dest = join(distDir, file);
        deps.downloadPublicFile(repo, tag, file, dest);
        const got = sha256(readFileSync(dest));
        if (got !== want) throw new Error(`public ${file} sha256 ${got} does not match public SHA256SUMS.txt ${want}`);
      }
    }

    describe(candidateRoot, distDir, { required: RELEASE_TARGETS });

    // Prepare release-site and check revocation / existing manifest agreement BEFORE any public mutation.
    deps.prepareSiteWorktree(root, siteDir);
    checkSitePreflight(candidateRoot, distDir, siteDir, { required: RELEASE_TARGETS });

    // Re-verify run state immediately prior to mutating GitHub.
    assertValidRun(deps.getRun(runId), runId);

    const expectedSizes = new Map(expectedNames.map((f) => [f, statSync(join(distDir, f)).size]));
    const expectedDigests = new Map(expectedNames.map((f) => [f, sha256(readFileSync(join(distDir, f)))]));
    const notesFile = join(candidateRoot, "docs/UPGRADE.md");
    const expectedNotes = readFileSync(notesFile, "utf8").replaceAll("\r\n", "\n");

    if (state === "draft") {
      const unexpected = existingRelease!.assets.map((a) => a.name).filter((n) => !expectedSizes.has(n));
      if (unexpected.length) {
        throw new Error(`existing draft ${tag} contains unexpected assets: ${unexpected.join(", ")}`);
      }
    } else if (state === "public") {
      const pubNames = existingRelease!.assets.map((a) => a.name).sort();
      if (JSON.stringify(pubNames) !== JSON.stringify(expectedNames)) {
        throw new Error(`public release ${tag} asset set [${pubNames.join(", ")}] does not match candidate [${expectedNames.join(", ")}]`);
      }
      for (const asset of existingRelease!.assets) {
        const wantSize = expectedSizes.get(asset.name)!;
        if (asset.size !== wantSize) {
          throw new Error(`public release ${tag} asset ${asset.name} has size ${asset.size}, expected ${wantSize}`);
        }
        const remoteDigest = normalizeDigest(asset.digest);
        if (remoteDigest && remoteDigest !== expectedDigests.get(asset.name)) {
          throw new Error(`public release ${tag} asset ${asset.name} has digest ${remoteDigest}, expected ${expectedDigests.get(asset.name)}`);
        }
      }
      if (existingRelease!.body.replaceAll("\r\n", "\n").trim() !== expectedNotes.trim()) {
        deps.warn(`public release ${tag} body differs from docs/UPGRADE.md at ${headSha.slice(0, 12)}; continuing because asset bytes match`);
      }
    }

    if (state === "absent" || state === "draft") {
      const title = `Sausage ${tag}`;
      if (state === "absent") {
        deps.createDraftRelease(tag, headSha, title, notesFile);
      } else {
        deps.updateDraftRelease(tag, headSha, title, notesFile);
      }
      deps.uploadReleaseAssets(tag, expectedNames.map((f) => join(distDir, f)));

      // Step 2: verify exact 4-asset set, sizes, and digests on the draft before tagging.
      const draftAfter = deps.getRelease(tag);
      if (!draftAfter || !draftAfter.isDraft) {
        throw new Error(`expected draft release ${tag} after upload`);
      }
      const draftNames = draftAfter.assets.map((a) => a.name).sort();
      if (JSON.stringify(draftNames) !== JSON.stringify(expectedNames)) {
        throw new Error(`draft ${tag} assets [${draftNames.join(", ")}] do not match expected [${expectedNames.join(", ")}]`);
      }
      const draftCheckDir = join(scratch, "draft-check");
      mkdirSync(draftCheckDir, { recursive: true });
      for (const asset of draftAfter.assets) {
        const wantSize = expectedSizes.get(asset.name)!;
        const wantDigest = expectedDigests.get(asset.name)!;
        if (asset.size !== wantSize) {
          throw new Error(`draft ${tag} asset ${asset.name} has size ${asset.size}, expected ${wantSize}`);
        }
        const remoteDigest = normalizeDigest(asset.digest);
        if (remoteDigest) {
          if (remoteDigest !== wantDigest) {
            throw new Error(`draft ${tag} asset ${asset.name} has digest ${remoteDigest}, expected ${wantDigest}`);
          }
        } else {
          const dest = join(draftCheckDir, asset.name);
          deps.downloadReleaseAssetAuth(tag, asset, dest);
          const got = sha256(readFileSync(dest));
          if (got !== wantDigest) {
            throw new Error(`draft ${tag} downloaded asset ${asset.name} has sha256 ${got}, expected ${wantDigest}`);
          }
        }
      }

      // Step 3: create tag last (after draft is verified).
      if (!tagSha) {
        deps.createTag(root, tag, headSha);
      }

      // Step 4: make draft public.
      deps.publishDraftRelease(tag);
    }

    // Step 5: anonymous unauthenticated download check.
    verifyUnauthenticatedDownloads(deps, repo, tag, distDir, verifyDir);

    // Step 6: update release-site, protecting homepage & installers on older/retry releases.
    const siteRes = addToSite(candidateRoot, distDir, siteDir, { required: RELEASE_TARGETS });
    if (siteRes.changed && siteRes.isLatest) {
      deps.buildSite(candidateRoot, siteDir);
    }
    const pushed = deps.commitAndPushSite(siteDir, `Release ${tag}`);
    if (options.githubOutput) {
      appendFileSync(options.githubOutput, `site_sha=${pushed.sha}\n`);
    }

    return {
      version,
      tag,
      headSha,
      siteSha: pushed.sha,
      resumedState: state,
      siteChanged: pushed.changed,
      usedPublicFallback,
    };
  } finally {
    try {
      if (existsSync(candidateRoot)) deps.removeWorktree(root, candidateRoot);
    } catch {}
    try {
      if (existsSync(siteDir)) deps.removeWorktree(root, siteDir);
    } catch {}
    rmSync(scratch, { recursive: true, force: true });
  }
}

/** Real GitHub / git / curl implementation for `bun tools/release.ts publish`. */
export function realPublishDeps(repo: string): PublishDeps {
  const ghJson = <T>(args: string[]): T => {
    const out = capture(["gh", ...args]);
    if (out === undefined) throw new Error(`gh ${args.join(" ")} failed`);
    return JSON.parse(out) as T;
  };
  const ghApi = <T>(endpoint: string): T => ghJson<T>(["api", endpoint]);

  return {
    getRun: (runId) => ghApi<RunInfo>(`repos/${repo}/actions/runs/${runId}`),
    getRunJobs: (runId) => {
      const out = capture(["gh", "api", "--paginate", "--slurp", `repos/${repo}/actions/runs/${runId}/jobs?per_page=100`]);
      if (out === undefined) throw new Error(`failed to list jobs for run ${runId}`);
      const pages = JSON.parse(out) as Array<{ jobs: JobInfo[] }>;
      return pages.flatMap((p) => p.jobs);
    },
    listRunArtifacts: (runId) => {
      const out = capture(["gh", "api", "--paginate", "--slurp", `repos/${repo}/actions/runs/${runId}/artifacts?per_page=100`]);
      if (out === undefined) throw new Error(`failed to list artifacts for run ${runId}`);
      const pages = JSON.parse(out) as Array<{ artifacts: ArtifactInfo[] }>;
      return pages.flatMap((p) => p.artifacts);
    },
    downloadArtifact: (artifactId, destDir, expectedDigest) => {
      const zipPath = join(destDir, ".artifact.zip");
      const done = Bun.spawnSync(["gh", "api", `repos/${repo}/actions/artifacts/${artifactId}/zip`], { stdin: "ignore", stdout: "pipe", stderr: "pipe" });
      if (done.exitCode !== 0) throw new Error(`failed to download artifact ${artifactId}: ${done.stderr.toString()}`);
      writeFileSync(zipPath, done.stdout);
      const want = normalizeDigest(expectedDigest);
      if (want) {
        const got = sha256(done.stdout);
        if (got !== want) throw new Error(`artifact ${artifactId} zip digest mismatch: expected ${want}, got ${got}`);
      }
      run(["unzip", "-qo", zipPath, "-d", destDir]);
      rmSync(zipPath, { force: true });
    },
    isAncestor: (root, ancestorSha, descendantRef) => {
      const res = Bun.spawnSync(["git", "merge-base", "--is-ancestor", ancestorSha, descendantRef], { cwd: root, stdin: "ignore", stdout: "ignore", stderr: "ignore" });
      return res.exitCode === 0;
    },
    addCandidateWorktree: (root, sha, destDir) => {
      run(["git", "worktree", "add", "--detach", destDir, sha], { cwd: root });
    },
    removeWorktree: (root, destDir) => {
      Bun.spawnSync(["git", "worktree", "remove", "--force", destDir], { cwd: root, stdin: "ignore", stdout: "ignore", stderr: "ignore" });
    },
    workflowDiff: (root, shaA, refB) => {
      const out = capture(["git", "diff", "--name-only", shaA, refB, "--", ".github/workflows"], root);
      if (out === undefined) throw new Error(`git diff failed for ${shaA}..${refB}`);
      return out.split("\n").map((s) => s.trim()).filter(Boolean);
    },
    resolveTagCommit: (root, tag) => {
      // Check remote first so a freshly created tag is seen even if local refs are stale.
      const remote = capture(["git", "ls-remote", "--tags", "origin", `refs/tags/${tag}`, `refs/tags/${tag}^{}`], root);
      if (remote) {
        const lines = remote.split("\n").filter(Boolean);
        const peeled = lines.find((l) => l.endsWith("^{}"));
        const chosen = peeled ?? lines[0];
        if (chosen) return chosen.split(/\s+/)[0];
      }
      return capture(["git", "rev-parse", "--verify", "--quiet", `refs/tags/${tag}^{commit}`], root);
    },
    createTag: (root, tag, sha) => {
      run(["gh", "api", "--method", "POST", `repos/${repo}/git/refs`, "-f", `ref=refs/tags/${tag}`, "-f", `sha=${sha}`], { cwd: root });
    },
    getRelease: (tag) => {
      const done = Bun.spawnSync(
        ["gh", "api", `repos/${repo}/releases/tags/${tag}`],
        { stdin: "ignore", stdout: "pipe", stderr: "pipe" },
      );
      if (done.exitCode === 0) {
        const r = JSON.parse(done.stdout.toString());
        return {
          tagName: r.tag_name,
          targetCommitish: r.target_commitish ?? "",
          isDraft: Boolean(r.draft),
          body: r.body ?? "",
          assets: (r.assets ?? []).map((a: any) => ({ id: a.id, name: a.name, size: a.size, digest: a.digest ?? null })),
        };
      }
      // Draft releases are not always returned by /releases/tags/<tag>; list releases to find a matching draft.
      const listDone = Bun.spawnSync(["gh", "api", `repos/${repo}/releases?per_page=50`], { stdin: "ignore", stdout: "pipe", stderr: "pipe" });
      if (listDone.exitCode !== 0) return undefined;
      const all = JSON.parse(listDone.stdout.toString()) as any[];
      const match = all.find((r) => r.tag_name === tag);
      if (!match) return undefined;
      return {
        tagName: match.tag_name,
        targetCommitish: match.target_commitish ?? "",
        isDraft: Boolean(match.draft),
        body: match.body ?? "",
        assets: (match.assets ?? []).map((a: any) => ({ id: a.id, name: a.name, size: a.size, digest: a.digest ?? null })),
      };
    },
    createDraftRelease: (tag, headSha, title, notesFile) => {
      run(["gh", "release", "create", tag, "--repo", repo, "--draft", "--target", headSha, "--title", title, "--notes-file", notesFile]);
    },
    updateDraftRelease: (tag, headSha, title, notesFile) => {
      run(["gh", "release", "edit", tag, "--repo", repo, "--draft", "--target", headSha, "--title", title, "--notes-file", notesFile]);
    },
    uploadReleaseAssets: (tag, files) => {
      run(["gh", "release", "upload", tag, "--repo", repo, "--clobber", ...files]);
    },
    downloadReleaseAssetAuth: (_tag, asset, destFile) => {
      if (!asset.id) throw new Error(`missing asset ID for ${asset.name}`);
      const done = Bun.spawnSync(
        ["gh", "api", "-H", "Accept: application/octet-stream", `repos/${repo}/releases/assets/${asset.id}`],
        { stdin: "ignore", stdout: "pipe", stderr: "pipe" },
      );
      if (done.exitCode !== 0) throw new Error(`failed to download draft asset ${asset.name}: ${done.stderr.toString()}`);
      writeFileSync(destFile, done.stdout);
    },
    publishDraftRelease: (tag) => {
      run(["gh", "release", "edit", tag, "--repo", repo, "--draft=false"]);
    },
    downloadPublicFile: (targetRepo, tag, file, destFile) => {
      const env: Record<string, string | undefined> = { ...process.env, GH_TOKEN: undefined, GITHUB_TOKEN: undefined };
      run([
        "curl", "-q", "--proto", "=https", "-fsSL", "--retry", "5", "--retry-delay", "5", "--retry-all-errors",
        "-o", destFile,
        `https://github.com/${targetRepo}/releases/download/${tag}/${file}`,
      ], { env });
    },
    prepareSiteWorktree: (root, siteDir) => {
      const fetched = Bun.spawnSync(["git", "fetch", "--depth", "1", "origin", "release-site"], { cwd: root, stdin: "ignore", stdout: "pipe", stderr: "pipe" });
      if (fetched.exitCode === 0) {
        run(["git", "worktree", "add", "-B", "release-site", siteDir, "FETCH_HEAD"], { cwd: root });
      } else {
        run(["git", "worktree", "add", "--detach", "--no-checkout", siteDir], { cwd: root });
        run(["git", "-C", siteDir, "switch", "--orphan", "release-site"]);
      }
    },
    buildSite: (candidateRoot, siteDir) => {
      run(["bun", "site/build.ts", siteDir], { cwd: candidateRoot });
    },
    commitAndPushSite: (siteDir, message) => {
      const dirty = capture(["git", "status", "--porcelain"], siteDir) ?? "";
      if (dirty !== "") {
        run(["git", "add", "--all"], { cwd: siteDir });
        run([
          "git",
          "-c", "user.name=github-actions",
          "-c", "user.email=41898282+github-actions[bot]@users.noreply.github.com",
          "commit", "-m", message,
        ], { cwd: siteDir });
        run(["git", "push", "origin", "release-site"], { cwd: siteDir });
      }
      const sha = capture(["git", "rev-parse", "HEAD"], siteDir);
      if (!sha) throw new Error("failed to read release-site HEAD SHA");
      return { changed: dirty !== "", sha };
    },
    compatSummary: (candidateRoot) => {
      const done = Bun.spawnSync(["bun", "tools/compat.ts"], { cwd: candidateRoot, stdin: "ignore", stdout: "pipe", stderr: "pipe" });
      return (done.stdout.toString() || done.stderr.toString()).trim() || "(compat.ts produced no output)";
    },
    log: (msg) => console.log(msg),
    warn: (msg) => console.error(`warning: ${msg}`),
  };
}
