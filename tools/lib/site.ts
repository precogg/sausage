/** The files of sausage-engine.org that say which releases there are (ADR 0104). They are kept in a folder, which the workflow has in the branch `release-site`. */
import { copyFileSync, existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { describe } from "./package";
import { isBefore } from "./versions";

const write = (path: string, what: unknown) => writeFileSync(path, `${JSON.stringify(what, null, 2)}\n`);

/**
 * Adds the release whose archives are in `out` to the site in `site`: its own file, which never changes again, and stable.json, whose
 * number always grows. An older release than the latest does not become the latest. Returns what stable.json says then.
 */
export function addToSite(root: string, out: string, site: string): any {
  const [release, stable] = [join(site, "release"), join(site, "release/stable.json")];
  const before = existsSync(stable) ? JSON.parse(readFileSync(stable, "utf8")) : undefined;
  if (before && !(Number.isSafeInteger(before.sequence) && before.sequence > 0 && Array.isArray(before.revoked_versions))) throw new Error(`${stable} is not what this script writes`);
  const now = describe(root, out, { sequence: (before?.sequence ?? 0) + 1, revoked: before?.revoked_versions ?? [] });
  const own = join(release, "versions", `v${now.version}.json`);
  if (now.revoked_versions.includes(now.version)) throw new Error(`${now.version} was taken back. Make another version`);
  if (existsSync(own)) throw new Error(`${now.version} is out already, and what is out does not change. Make another version`);
  mkdirSync(join(release, "versions"), { recursive: true });
  write(own, now);
  const latest = before && isBefore(now.version, before.version) ? { ...before, sequence: now.sequence } : now;
  write(stable, latest);
  for (const name of ["install.sh", "install.ps1"]) copyFileSync(join(root, "tools/install", name), join(site, name));
  return latest;
}
