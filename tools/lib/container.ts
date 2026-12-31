/** Packs and tries the archive for Linux in the pinned Debian 11 of tools/release/Dockerfile (ADR 0104), so that it also works on systems of 2020. */
import { chmodSync, mkdirSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { IMAGES, buildCommand, refOf } from "./images";
import { TARGET, archiveName } from "./package";
import { capture, run } from "./run";

/**
 * The image's id. It is built here, or Docker still has it. With `pull` it is the one that images.yml pushed for this recipe, and
 * SAUSAGE_RELEASE_MAKER_IMAGE and SAUSAGE_RELEASE_PLAYER_IMAGE name another to pull.
 */
function image(root: string, stage: "maker" | "player", pull: boolean): string {
  const named = process.env[`SAUSAGE_RELEASE_${stage.toUpperCase()}_IMAGE`];
  const ref = named || (pull ? refOf(root, stage) : `${IMAGES[stage].name}:latest`);
  run(named || pull ? ["docker", "pull", ref] : buildCommand(root, stage, ref), { echo: true });
  const id = capture(["docker", "image", "inspect", "--format", "{{.Id}}", ref]);
  if (!id) throw new Error(`docker has no image ${ref}`);
  return id;
}

/**
 * The commit that is checked out, and nothing else of this machine: a copy of it is what the containers see. The first one builds the
 * native libraries and the archive, and the second, which has no tool that built them, installs it and makes games. `out` gets
 * the archive. What Blood compiled stays in build/release-cache, for as long as the image is the same, and the native libraries are in it.
 *
 * `only` does one of the two: "make" leaves the archive in `out` untried, and "try" takes the one that is there, and needs only the second image.
 */
export function inContainer(root: string, out: string, { only, pull = false }: { only?: "make" | "try"; pull?: boolean } = {}): void {
  if (TARGET !== "linux-x86_64") throw new Error(`the container is for linux-x86_64, and this is ${TARGET}`);
  if (capture(["git", "status", "--porcelain"], root) !== "") throw new Error("the checkout has changes that are in no commit, and the container gets only the commit");
  mkdirSync(out, { recursive: true });
  const work = mkdtempSync(join(tmpdir(), "sausage-commit-"));
  try {
    const [common, commit] = [capture(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], root), capture(["git", "rev-parse", "HEAD"], root)];
    // Somebody who has the engine for the first time has nothing of Blood's in the cache either.
    const fresh = join(work, "build/home");
    const git = (...args: string[]) => run(["git", ...args], { cwd: work, env: { GIT_CONFIG_COUNT: "1", GIT_CONFIG_KEY_0: "uploadpack.allowAnySHA1InWant", GIT_CONFIG_VALUE_0: "true" } });
    git("init", "--quiet");
    git("fetch", "--quiet", "--depth", "1", `file://${common}`, commit!);
    git("checkout", "--quiet", "--detach", commit!);
    const inside = (id: string, home: string, ...cmd: string[]) => run([
      "docker", "run", "--rm", "--init", "--user", `${process.getuid!()}:${process.getgid!()}`,
      "--volume", `${work}:/work`, "--volume", `${home}:/home/maker`, "--volume", `${out}:/out`,
      "--env", "HOME=/home/maker", "--env", "BLOOD_CACHE_MAX_GB=40", id, ...cmd,
    ], { echo: true });
    if (only !== "try") {
      const maker = image(root, "maker", pull);
      const home = join(root, "build/release-cache", maker.replace("sha256:", "").slice(0, 12), "home");
      // Blood refuses a cache that others could write to.
      mkdirSync(home, { recursive: true });
      chmodSync(home, 0o700);
      inside(maker, home, "bun", "tools/build_deps.ts", "--with", "voice");
      inside(maker, home, "bun", "tools/release.ts", "package", "--out", "/out");
    }
    if (only === "make") return;
    mkdirSync(fresh, { recursive: true, mode: 0o700 });
    const file = archiveName(readFileSync(join(work, "VERSION"), "utf8").trim(), TARGET);
    // Its software driver for Vulkan is too old to draw without a window: run `verify` once more outside.
    inside(image(root, "player", pull), fresh, "bun", "tools/release.ts", "verify", `/out/${file}`, "--no-gpu");
  } finally {
    rmSync(work, { recursive: true, force: true });
  }
}
