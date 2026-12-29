#!/usr/bin/env bun
/**
 * Makes a checkout ready to build and test in the image sausage-ci (ADR 0111): a private home and cache, Blood's packages and the native
 * libraries, from what the image has. The action ci-setup runs it, and later steps get its HOME and XDG_CACHE_HOME.
 *
 *     docker run --rm --init --user 1001:1001 -v "$PWD:/work" sausage-ci bun tools/ci_setup.ts "blood check" "blood test packages/core"
 *
 * Commands that it is given run after that, each in a shell of its own, until one fails.
 */
import { appendFileSync, cpSync, existsSync, mkdirSync } from "node:fs";
import { dirname } from "node:path";
import { ROOT, fail, run } from "./lib/run";

const PACKAGES = "/opt/sausage-pkgs";
const TOOLS = ["clang", "lld", "g++", "cmake", "ninja", "git", "curl", "openssl", "pwsh", "bsdtar", "ffmpeg", "bun", "blood"];

if (!existsSync(PACKAGES)) fail("this is for the image sausage-ci: elsewhere run `blood pkg fetch` and `bun tools/build_deps.ts --with voice`", 2);
const missing = TOOLS.filter((tool) => !Bun.which(tool));
if (missing.length) fail(`the image has no ${missing.join(", ")}`);
if (process.getuid!() === 0) fail("run the container with --user 1001:1001: as root, the tests of what a file's rights forbid test nothing");

const env = { HOME: "/tmp/sausage-home", XDG_CACHE_HOME: "/tmp/sausage-cache" };
// Blood refuses a cache that others may write to.
process.umask(0o077);
mkdirSync(env.HOME, { recursive: true });
const cache = `${env.XDG_CACHE_HOME}/blood/v1/pkgs`;
mkdirSync(dirname(cache), { recursive: true });
cpSync(PACKAGES, cache, { recursive: true });
process.umask(0o022);
if (process.env.GITHUB_ENV) appendFileSync(process.env.GITHUB_ENV, Object.entries(env).map(([k, v]) => `${k}=${v}\n`).join(""));

run(["blood", "pkg", "fetch"], { cwd: ROOT, env, echo: true });
run(["bun", "tools/build_deps.ts", "--with", "voice"], { cwd: ROOT, env: { ...env, SAUSAGE_VENDOR_SEED: "/opt/sausage-vendor/install" }, echo: true });
for (const command of process.argv.slice(2)) run(["bash", "-c", command], { cwd: ROOT, env, echo: true });
