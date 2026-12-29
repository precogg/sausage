#!/usr/bin/env bun
/**
 * The images that the Linux jobs on GitHub run in (ADR 0111).
 *
 *     bun tools/images.ts                     the name that each has for this checkout
 *     bun tools/images.ts resolve [--push]    the `@sha256:` of each, for the outputs of a job. What ghcr.io does not have yet is
 *                                             built. --push puts it there, and makes sausage-ci:blood-X.Y.Z the newest one
 *
 * `resolve` needs Docker with buildx, and --push a login that may write packages. Only main pushes.
 */
import { appendFileSync } from "node:fs";
import { parseArgs } from "node:util";
import { IMAGES, REGISTRY, type ImageKey, bloodPin, buildCommand, refOf } from "./lib/images";
import { ROOT, fail } from "./lib/run";

const KEYS = Object.keys(IMAGES) as ImageKey[];

async function must(cmd: string[]): Promise<void> {
  console.log(`+ ${cmd.join(" ")}`);
  const code = await Bun.spawn(cmd, { cwd: ROOT, stdin: "ignore", stdout: "inherit", stderr: "inherit" }).exited;
  if (code !== 0) throw new Error(`failed (exit code ${code}): ${cmd.join(" ")}`);
}

/** The digest behind a tag, or undefined where there is none that this login may read. */
async function digestOf(ref: string): Promise<string | undefined> {
  const child = Bun.spawn(["docker", "buildx", "imagetools", "inspect", ref, "--format", "{{json .Manifest.Digest}}"], { stdin: "ignore", stdout: "pipe", stderr: "pipe" });
  const [out, err, code] = await Promise.all([new Response(child.stdout).text(), new Response(child.stderr).text(), child.exited]);
  if (code !== 0) {
    console.log(`${ref} is not there: ${err.trim().split("\n").at(-1)}`);
    return undefined;
  }
  const digest = JSON.parse(out);
  if (!/^sha256:[0-9a-f]{64}$/.test(digest)) throw new Error(`${ref} has no digest: ${out}`);
  return digest;
}

async function resolve(key: ImageKey, push: boolean): Promise<string | undefined> {
  const ref = refOf(ROOT, key);
  let digest = await digestOf(ref);
  if (!digest) {
    await must(buildCommand(ROOT, key, ref));
    if (!push) return undefined;
    // Another run may have pushed the same recipe meanwhile, and its image may be in use.
    digest = await digestOf(ref);
    if (!digest) {
      await must(["docker", "push", ref]);
      digest = await digestOf(ref);
    }
    if (!digest) throw new Error(`${ref} was pushed, and is not there`);
  }
  const at = `${REGISTRY}/${IMAGES[key].name}@${digest}`;
  if (key === "ci" && push) {
    // For pull requests that change only what goes on top of the tools.
    const newest = `${REGISTRY}/${IMAGES.ci.name}:blood-${bloodPin(ROOT)}`;
    if ((await digestOf(newest)) !== digest) await must(["docker", "buildx", "imagetools", "create", "--tag", newest, at]);
  }
  return at;
}

const { values, positionals } = (() => {
  try {
    return parseArgs({ options: { push: { type: "boolean" } }, allowPositionals: true });
  } catch (e) {
    return fail((e as Error).message, 2);
  }
})();
if (!positionals.length && !values.push) {
  for (const key of KEYS) console.log(`${key} ${refOf(ROOT, key)}`);
} else if (positionals.length === 1 && positionals[0] === "resolve") {
  // Side by side, as most of a build is waiting for downloads, and Docker builds what two of them share once.
  const all = await Promise.all(KEYS.map((key) => resolve(key, values.push === true))).catch((e) => fail(`error: ${(e as Error).message}`));
  const lines = KEYS.map((key, i) => `${key}=${all[i] ?? ""}`);
  console.log(lines.join("\n"));
  if (process.env.GITHUB_OUTPUT) appendFileSync(process.env.GITHUB_OUTPUT, `${lines.join("\n")}\n`);
  if (process.env.GITHUB_STEP_SUMMARY) appendFileSync(process.env.GITHUB_STEP_SUMMARY, `| Image | Digest |\n| --- | --- |\n${KEYS.map((key, i) => `| \`${refOf(ROOT, key)}\` | \`${all[i]?.split("@")[1] ?? "built, not pushed"}\` |`).join("\n")}\n`);
} else {
  fail("usage: bun tools/images.ts [resolve [--push]]", 2);
}
