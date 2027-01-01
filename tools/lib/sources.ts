/** The sources of the native libraries, each at a pinned commit, in vendor/src/. */
import { existsSync, mkdirSync } from "node:fs";
import { join } from "node:path";
import { ROOT, capture, fail, run } from "./run";

export const SRC = join(ROOT, "vendor/src");

// Commits, not tags: a tag can be moved.
export const PINS = {
  // On branch release-3.4.x, 59 commits after release-3.4.22. That release never fills the last mipmaps of pictures that are
  // not square (SDL's 16938 and 17002), and Direct3D 12 refuses its small levels of block formats (15348). Take the next
  // release when there is one.
  SDL: ["https://github.com/libsdl-org/SDL.git", "f169bac94d38ba40d8cfbfaa481e748dc4a7f243"],
  JoltPhysics: ["https://github.com/jrouwe/JoltPhysics.git", "cf16769bb0ede9c45d57d06068ff0689e9702f5c"], // v5.7.0
  enet: ["https://github.com/lsalzman/enet.git", "2662c0de09e36f2a2030ccc2c528a3e4c9e8138a"], // v1.3.18; no older one bounds what a peer can make it keep
  sodium: ["https://github.com/jedisct1/libsodium.git", "b31e16007ab367999aa20228e6e47bb069dd0693"], // 1.0.23
  stb: ["https://github.com/nothings/stb.git", "21866938dc8288aec83f31bb02e655a0d3847cd7"], // stb_vorbis 1.25, public domain or MIT
  opus: ["https://gitlab.xiph.org/xiph/opus.git", "22244de5a79bd1d6d623c32e72bf1954b56235be"], // v1.6.1
  openxr: ["https://github.com/KhronosGroup/OpenXR-SDK.git", "955db1688a7e783c24a3a6bf48f9ebef203715b9"], // release-1.1.67
} as const;
export type Dependency = keyof typeof PINS;

export function fetchSource(name: Dependency): string {
  const [url, commit] = PINS[name];
  const dir = join(SRC, name);
  const git = (...args: string[]) => run(["git", ...args], { cwd: dir, echo: true });
  if (!existsSync(join(dir, ".git"))) {
    mkdirSync(dir, { recursive: true });
    git("init", "--quiet");
    git("remote", "add", "origin", url);
  }
  if (capture(["git", "rev-parse", "--verify", "--quiet", "HEAD"], dir) !== commit) {
    // A server that is busy for a moment does not end a long build.
    const fetch = ["git", "fetch", "--depth", "1", "origin", commit];
    for (const wait of [5, 20]) {
      if (Bun.spawnSync(fetch, { cwd: dir, stdout: "inherit", stderr: "inherit" }).exitCode === 0) break;
      console.log(`cannot fetch ${name}; trying again in ${wait} s`);
      Bun.sleepSync(wait * 1000);
    }
    if (capture(["git", "cat-file", "-e", `${commit}^{commit}`], dir) === undefined) git(...fetch.slice(1));
    git("checkout", "--quiet", "--detach", commit);
  }
  return dir;
}

/** The source, and that it is the pinned one: a commit's name is the hash of all that is in it, so only edits can differ. */
export function verifiedSource(name: Dependency): string {
  const dir = fetchSource(name);
  const commit = PINS[name][1];
  const head = capture(["git", "rev-parse", "HEAD"], dir);
  if (head !== commit) fail(`${dir} is at ${head}, and not at the pinned ${commit}`);
  const edited = capture(["git", "status", "--porcelain"], dir);
  if (edited !== "") fail(`${dir} is not what ${PINS[name][0]} has at ${commit}; delete that folder and run this again:\n${edited ?? "git status failed"}`);
  return dir;
}
