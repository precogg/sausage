/** The files of sausage-engine.org that say which releases there are (ADR 0104, ADR 0111). They are kept in a folder, which the workflow has in the branch `release-site`. */
import { copyFileSync, existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { describe } from "./package";
import { isBefore } from "./versions";

const write = (path: string, what: unknown) => writeFileSync(path, `${JSON.stringify(what, null, 2)}\n`);

export type SiteUpdateResult = {
  version: string;
  sequence: number;
  tag: string;
  revoked_versions: string[];
  changed: boolean;
  isLatest: boolean;
  [key: string]: unknown;
};

/** Candidate-derived fields of an immutable per-version manifest (excluding sequence and revoked_versions snapshot). */
function candidateFields(m: any): string {
  return JSON.stringify({
    schema_version: m.schema_version,
    version: m.version,
    blood_toolchain: m.blood_toolchain,
    tag: m.tag,
    released_at: m.released_at,
    notes_url: m.notes_url,
    targets: m.targets,
  });
}

function readStable(site: string): any | undefined {
  const stable = join(site, "release/stable.json");
  if (!existsSync(stable)) return undefined;
  const before = JSON.parse(readFileSync(stable, "utf8"));
  if (!(Number.isSafeInteger(before.sequence) && before.sequence > 0 && Array.isArray(before.revoked_versions))) {
    throw new Error(`${stable} is not what this script writes`);
  }
  return before;
}

/**
 * Checks revocation and existing-manifest agreement before any public mutation (ADR 0111).
 * Throws if `version` is revoked or already present in `site` with differing candidate bytes.
 */
export function checkSitePreflight(
  root: string,
  out: string,
  site: string,
  { required }: { required?: readonly string[] } = {},
): { before: any | undefined; existingVersion: any | undefined } {
  const before = readStable(site);
  const version = readFileSync(join(root, "VERSION"), "utf8").trim();
  if (before?.revoked_versions.includes(version)) {
    throw new Error(`${version} was taken back. Make another version`);
  }
  const own = join(site, "release/versions", `v${version}.json`);
  if (!existsSync(own)) return { before, existingVersion: undefined };
  const existing = JSON.parse(readFileSync(own, "utf8"));
  const expected = describe(root, out, {
    sequence: existing.sequence,
    revoked: Array.isArray(existing.revoked_versions) ? existing.revoked_versions : [],
    required,
  });
  if (candidateFields(existing) !== candidateFields(expected)) {
    throw new Error(`${version} is out already with different bytes, and what is out does not change. Make another version`);
  }
  return { before, existingVersion: existing };
}

/**
 * Adds the release whose archives are in `out` to the site in `site`: its own file, which never changes again, and stable.json, whose
 * number always grows. An older release than the latest does not become the latest and does not overwrite install.sh/install.ps1.
 * Retrying a version that is already out with identical candidate fields is a safe no-op that preserves stable.json, versions/v<ver>.json,
 * and installers unchanged.
 */
export function addToSite(
  root: string,
  out: string,
  site: string,
  { required }: { required?: readonly string[] } = {},
): SiteUpdateResult {
  const { before, existingVersion } = checkSitePreflight(root, out, site, { required });
  if (existingVersion) {
    const current = before ?? existingVersion;
    return { ...current, changed: false, isLatest: false };
  }
  const release = join(site, "release");
  const stable = join(site, "release/stable.json");
  const now = describe(root, out, { sequence: (before?.sequence ?? 0) + 1, revoked: before?.revoked_versions ?? [], required });
  const own = join(release, "versions", `v${now.version}.json`);
  mkdirSync(join(release, "versions"), { recursive: true });
  write(own, now);
  const isLatest = !before || !isBefore(now.version, before.version);
  const latest = isLatest ? now : { ...before, sequence: now.sequence };
  write(stable, latest);
  if (isLatest) {
    for (const name of ["install.sh", "install.ps1"]) copyFileSync(join(root, "tools/install", name), join(site, name));
  }
  return { ...latest, changed: true, isLatest };
}
