/** The images that the Linux jobs on GitHub run in (ADR 0111): what each is made of, and its name on ghcr.io, which comes from that. */
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { hashFileList, walkFiles } from "./dep_stamps";

export const REGISTRY = "ghcr.io/precogg";
export const CI = "tools/ci/Dockerfile";
export const RELEASE = "tools/release/Dockerfile";
const SHIM = "packages/jolt/csrc";

/** What the native libraries are built from, but for the shim's own code. */
const NATIVES = [
  "tools/build_deps.ts", "tools/lib/dep_stamps.ts", "tools/lib/vulkan_clock.c", "tools/lib/vulkan_clock.cmake", "tools/lib/sources.ts", "tools/lib/licenses.ts", "tools/lib/run.ts", "tools/licenses/gcc-runtime.txt",
];

export type Image = { name: string; dockerfile: string; stage: string; files: readonly string[]; folders: readonly string[]; pin: boolean };
export type ImageKey = "ci" | "maker" | "player";

/** `files` and `folders` are all that a build sees, besides its Dockerfile. With `pin`, workspace.blood's version of Blood counts too. */
export const IMAGES: Record<ImageKey, Image> = {
  ci: { name: "sausage-ci", dockerfile: CI, stage: "ci", files: [...NATIVES, "package.lock"], folders: [SHIM], pin: true },
  maker: { name: "sausage-release-maker", dockerfile: RELEASE, stage: "maker", files: NATIVES, folders: [SHIM], pin: false },
  player: { name: "sausage-release-player", dockerfile: RELEASE, stage: "player", files: [], folders: [], pin: false },
};

/** The version of Blood that workspace.blood pins. */
export function bloodPin(root: string): string {
  const pin = readFileSync(join(root, "workspace.blood"), "utf8").match(/^\s*toolchain: "([^"]*)"/m)?.[1];
  if (!pin) throw new Error("workspace.blood pins no version of Blood");
  return pin;
}

/** Changes with whatever goes into the image, and is the same in every checkout. */
export function recipeHash(root: string, key: ImageKey): string {
  const { dockerfile, stage, files, folders, pin } = IMAGES[key];
  const all = [dockerfile, ...files, ...folders.flatMap((f) => walkFiles(join(root, f)).map((name) => `${f}/${name}`))];
  return createHash("sha256").update(`${stage}\n${pin ? bloodPin(root) : ""}\n${hashFileList(root, all)}`).digest("hex").slice(0, 16);
}

/** The tag that images.yml pushes. It says where to look: a job runs in the `@sha256:` that is found there. */
export const refOf = (root: string, key: ImageKey): string => `${REGISTRY}/${IMAGES[key].name}:${recipeHash(root, key)}`;

export const buildCommand = (root: string, key: ImageKey, tag: string): string[] => [
  "docker", "build", "--file", join(root, IMAGES[key].dockerfile), "--target", IMAGES[key].stage,
  "--label", "org.opencontainers.image.source=https://github.com/precogg/sausage", "--tag", tag, root,
];
