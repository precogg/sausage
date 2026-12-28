#!/usr/bin/env bun
/**
 * Try the engine on a Mac: one of your own, a rented one, or a runner of GitHub (.github/workflows/macos.yml).
 *
 *     bun tools/mac.ts remote USER@HOST [PART...]   from any machine: send the commit that is checked out here over ssh, then do
 *                                                   both of the below there, and bring the logs and pictures back
 *     bun tools/mac.ts setup                        on the Mac: CMake, Ninja and Blood, in ~/.blood and vendor/tools
 *     bun tools/mac.ts check [PART...]              on the Mac: these parts, or all but `test`, which takes longer than all others.
 *                                                   One that fails does not stop the others
 *
 * Nothing asks for a password or changes the system. The Mac gets the code from here, so it needs no login for GitHub.
 * Metal needs somebody to be logged in at the Mac's desktop, also when all else goes over ssh (ADR 0069, decision 5).
 * Logs, pictures and summary.md are in .local/mac/.
 */
import { createHash } from "node:crypto";
import { spawn } from "node:child_process";
import { appendFileSync, chmodSync, closeSync, copyFileSync, existsSync, mkdirSync, openSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from "node:fs";
import { homedir } from "node:os";
import { delimiter, join } from "node:path";
import { ROOT, capture, fail, run } from "./lib/run";

// `bun tools/release.ts check` compares it with workspace.blood.
const BLOOD = "0.0.25";
const BLOOD_SHA256 = "d480f13c805a11a829297fd5dcc9cb0cef71fbcbbacae87725dd3edaabdbe566";
const BUN = "1.5.0";
const BUN_SHA256 = "f194c2c97c18cf3b1e55b5be86bcc6f31d8fb614e196da266986df44027e6e67";
const CMAKE = "4.5.2";
const CMAKE_SHA256 = "55d0cc30ab949dfa074a84cce5b90b45554ed035e032cd6470bc8dae09e86778";
const NINJA = "1.13.2";
const NINJA_SHA256 = "c99048673aa765960a99cf10c6ddb9f1fad506099ff0a0e137ad8960a88f321b";

const OUT = join(ROOT, ".local/mac");
const TOOLS = join(ROOT, "vendor/tools");
const BLOOD_HOME = join(homedir(), ".blood/toolchains", `v${BLOOD}`);
const CMAKE_BIN = join(TOOLS, `cmake-${CMAKE}-macos-universal/CMake.app/Contents/bin`);
const PATHS = [BLOOD_HOME, CMAKE_BIN, TOOLS];

// ---------- on the Mac

function onMac(): void {
  if (process.platform !== "darwin") fail("this part runs on a Mac; from another machine: bun tools/mac.ts remote USER@HOST", 2);
  process.env.PATH = [...PATHS, process.env.PATH].join(delimiter);
}

/** Where a program is. Bun itself looks only in the PATH that it was started with, and ends the script when nothing is there. */
const find = (name: string) => Bun.which(name, { PATH: process.env.PATH });

async function fetchChecked(url: string, sha256: string, to: string): Promise<void> {
  console.log(`fetching ${url}`);
  const answer = await fetch(url);
  if (!answer.ok) fail(`${url} answered ${answer.status}`);
  const bytes = new Uint8Array(await answer.arrayBuffer());
  const found = createHash("sha256").update(bytes).digest("hex");
  if (found !== sha256) fail(`${url} is not the file that is pinned: its SHA-256 is ${found}, not ${sha256}`);
  writeFileSync(to, bytes);
}

async function setup(): Promise<void> {
  if (process.arch !== "arm64") fail("Blood has no compiler for Macs with an Intel processor");
  const system = capture(["sw_vers", "-productVersion"]) ?? "0";
  if (Number(system.split(".")[0]) < 15) fail(`Blood needs macOS 15 or later; this is ${system}`);
  if (!capture(["xcrun", "--find", "clang"])) fail("Apple's command line tools are missing: run `xcode-select --install` at the Mac's desktop");
  mkdirSync(TOOLS, { recursive: true });

  if (!find("cmake")) {
    const archive = join(TOOLS, "cmake.tar.gz");
    await fetchChecked(`https://github.com/Kitware/CMake/releases/download/v${CMAKE}/cmake-${CMAKE}-macos-universal.tar.gz`, CMAKE_SHA256, archive);
    run(["tar", "-xzf", archive, "-C", TOOLS]);
    rmSync(archive);
  }
  if (!find("ninja")) {
    const archive = join(TOOLS, "ninja.zip");
    await fetchChecked(`https://github.com/ninja-build/ninja/releases/download/v${NINJA}/ninja-mac.zip`, NINJA_SHA256, archive);
    run(["unzip", "-qo", archive, "-d", TOOLS]);
    chmodSync(join(TOOLS, "ninja"), 0o755);
    rmSync(archive);
  }
  if (!existsSync(join(BLOOD_HOME, "blood"))) {
    const archive = join(TOOLS, "blood.tar.gz");
    await fetchChecked(`https://github.com/anomalyco/blood/releases/download/v${BLOOD}/blood-${BLOOD}-macos-arm64.tar.gz`, BLOOD_SHA256, archive);
    mkdirSync(BLOOD_HOME, { recursive: true });
    run(["tar", "-xzf", archive, "-C", BLOOD_HOME]);
    rmSync(archive);
  }
  for (const tool of ["clang", "cmake", "ninja", "blood"]) {
    const version = capture([find(tool) ?? fail(`${tool} is not in ${process.env.PATH}`), "--version"], ROOT);
    console.log(`${tool}: ${version?.split("\n")[0] ?? fail(`${tool} does not start`)}`);
  }
  if (process.env.GITHUB_PATH) appendFileSync(process.env.GITHUB_PATH, `${PATHS.join("\n")}\n`);
  else console.log(`\nFor a shell of your own:\nexport PATH="${PATHS.join(":")}:$PATH"`);
}

const METAL = { SAUSAGE_GPU_DRIVER: "metal" };

type Step = { cmd: string[]; cwd?: string; env?: Record<string, string>; expect?: string };
type Part = { name: string; about: string; minutes: number; steps: Step[]; needs?: string[]; asked?: boolean; all?: boolean };

/** The packages with code for each system. What the others do is the same on all of them, and `test` looks at it now and then. */
const NATIVE = ["sdl3", "audio", "jolt", "net", "net_dev", "runner", "steam"];

const proof = (...args: string[]): Step => ({ cmd: ["blood", "run", "examples/render_proof", ...(args.length ? ["--", ...args] : [])], env: METAL });
const PARTS: Part[] = [
  { name: "gpu", about: "What the Mac says about its GPU", minutes: 2, steps: [{ cmd: ["system_profiler", "SPDisplaysDataType"] }] },
  { name: "deps", about: "The native libraries build, and Blood's packages are there", minutes: 25, all: true, steps: [{ cmd: ["bun", "tools/build_deps.ts", "--with", "voice"] }, { cmd: ["blood", "pkg", "fetch"] }] },
  { name: "check", about: "`blood check`", minutes: 10, steps: [{ cmd: ["blood", "check"] }] },
  { name: "cli", about: "The `sausage` command builds", minutes: 10, needs: ["deps"], steps: [{ cmd: ["blood", "build", "packages/cli", "-o", "build/sausage"] }] },
  { name: "native", about: `Tests of ${NATIVE.join(", ")}`, minutes: 25, needs: ["deps"], steps: [{ cmd: ["blood", "test", ...NATIVE.map((name) => `packages/${name}`)] }] },
  { name: "test", about: "All of `blood test`", minutes: 40, needs: ["deps"], asked: true, steps: [{ cmd: ["blood", "test"] }] },
  { name: "ragball", about: "Ragball's own tests", minutes: 15, needs: ["cli"], steps: [{ cmd: [join(ROOT, "build/sausage"), "test"], cwd: "games/ragball" }] },
  {
    // The commands of `metal-render-proof` in compat/checks.toml. Somebody still has to look at the pictures.
    name: "metal", about: "The renderer draws on Metal", minutes: 30, needs: ["deps"], all: true,
    steps: [
      { ...proof(), expect: '"driver":"Metal"' }, proof("--glass"), proof("--look", "all"),
    ],
  },
  { name: "window", about: "Ragball opens a window on Metal and draws into it", minutes: 10, needs: ["cli"], steps: [{ cmd: ["bun", "tools/mac_window.ts", ".local/mac/pictures"], env: METAL }] },
  {
    // As the job `macos` of .github/workflows/release.yml.
    name: "release", about: "A release is packed, installed, and makes a game that is tested, reloaded, built and played", minutes: 30, needs: ["deps"], all: true,
    steps: [
      { cmd: ["bun", "tools/release.ts", "package", "--dirty", "--out", "build/release-check", "--verify"] },
      { cmd: ["sh", "-c", 'SAUSAGE_ARCHIVE="$(ls "$PWD"/build/release-check/sausage-*.tar.gz)" bun test ./tools/install_script.test.ts'] },
    ],
  },
];

/** Its output goes to `log`. What went wrong, or nothing. */
function execute(step: Step, log: string, deadline: number): Promise<string | undefined> {
  const shown = step.cmd.join(" ");
  const from = existsSync(log) ? statSync(log).size : 0;
  appendFileSync(log, `+ ${shown}\n`);
  const out = openSync(log, "a");
  return new Promise((done) => {
    const child = spawn(find(step.cmd[0]) ?? step.cmd[0], step.cmd.slice(1), {
      cwd: join(ROOT, step.cwd ?? "."), stdio: ["ignore", out, out], detached: true, // a group of its own, to end all of it
      env: { ...process.env, SDL_AUDIO_DRIVER: "dummy", SAUSAGE_HOME: ROOT, ...step.env },
    });
    let late = false;
    const timer = setTimeout(() => {
      late = true;
      process.kill(-child.pid!, "SIGKILL");
    }, Math.max(1000, deadline - Date.now()));
    const end = (why?: string) => {
      clearTimeout(timer);
      closeSync(out);
      done(why);
    };
    child.on("error", (e) => end(`cannot run ${shown}: ${e.message}`));
    child.on("exit", (code, signal) => {
      if (late) return end(`${shown}: out of time`);
      if (code !== 0) return end(`${shown}: ${signal ?? `exit code ${code}`}`);
      const said = readFileSync(log).subarray(from).toString().replaceAll(/\s/g, "");
      end(step.expect && !said.includes(step.expect) ? `${shown}: its report does not say ${step.expect}` : undefined);
    });
  });
}

/** What the proofs leave in /tmp since `since`. */
function keepPictures(since: number): void {
  const to = join(OUT, "pictures");
  mkdirSync(to, { recursive: true });
  const keep = (folder: string, prefix: string) => {
    for (const entry of readdirSync(folder, { withFileTypes: true })) {
      const path = join(folder, entry.name);
      if (!entry.name.startsWith("sausage_") && !prefix) continue;
      if (entry.isDirectory()) keep(path, `${prefix}${entry.name}_`);
      else if (entry.isFile() && entry.name.endsWith(".png") && statSync(path).mtimeMs >= since) copyFileSync(path, join(to, prefix + entry.name));
    }
  };
  keep("/tmp", "");
}

async function check(names: string[]): Promise<void> {
  const unknown = names.filter((n) => !PARTS.some((p) => p.name === n));
  if (unknown.length) fail(`there is no part ${unknown.join(", ")}; there are ${PARTS.map((p) => p.name).join(", ")}`, 2);
  const parts = PARTS.filter((p) => (names.length ? names.includes(p.name) : !p.asked));
  const git = (...args: string[]) => capture(["git", ...args], ROOT);
  rmSync(OUT, { recursive: true, force: true });
  mkdirSync(OUT, { recursive: true });
  const failed = new Set<string>();
  const lines = [`macOS ${capture(["sw_vers", "-productVersion"])}, ${capture(["sysctl", "-n", "machdep.cpu.brand_string"])}, commit ${git("rev-parse", "--short=12", "HEAD")}`, "", "| Part | Result | Time |", "|---|---|---|"];
  for (const part of parts) {
    const log = join(OUT, `${part.name}.log`);
    const start = Date.now();
    let why: string | undefined;
    const lost = part.needs?.find((n) => failed.has(n));
    if (lost) why = `not tried, as it needs ${lost}`;
    else {
      console.log(`\n${part.name}: ${part.about}`);
      // With `all`, one step that fails does not stop the next.
      for (const step of part.steps) {
        const began = Date.now();
        const wrong = await execute(step, log, start + part.minutes * 60_000);
        const took = `${((Date.now() - began) / 1000).toFixed(0)} s`;
        if (part.steps.length > 1) console.log(`  ${wrong ? "FAIL" : "ok"}  ${took}  ${step.cmd.join(" ")}`);
        if (wrong) why = why ? `${why}; ${wrong}` : wrong;
        if (wrong && !part.all) break;
      }
      if (part.name === "metal") keepPictures(start);
    }
    const time = `${((Date.now() - start) / 1000).toFixed(0)} s`;
    if (why) failed.add(part.name);
    console.log(why ? `FAIL  ${part.name}  ${time}  ${why}` : `pass  ${part.name}  ${time}`);
    if (existsSync(log) && (why || part.name === "gpu")) console.log(readFileSync(log, "utf8").trimEnd().split("\n").slice(-60).map((l) => `      ${l.slice(0, 300)}`).join("\n"));
    lines.push(`| ${part.about} | ${why ? `**FAIL**: ${why.replaceAll("|", "\\|")}` : "pass"} | ${time} |`);
    writeFileSync(join(OUT, "summary.md"), `${lines.join("\n")}\n`);
  }
  if (process.env.GITHUB_STEP_SUMMARY) appendFileSync(process.env.GITHUB_STEP_SUMMARY, `${lines.join("\n")}\n`);
  console.log(`\n${lines.join("\n")}\n\nThe logs and pictures are in ${OUT}`);
  if (failed.size) fail(`${failed.size} of ${parts.length} failed: ${[...failed].join(", ")}`);
}

// ---------- from another machine

/** Its folder there, below the home folder, and the branch in it that is written over each time. */
const THERE = "sausage-mac";
const BRANCH = "from-elsewhere";

function remote(host: string, parts: string[]): void {
  // They go through a shell on the Mac.
  const odd = parts.find((p) => !/^[a-z]+$/.test(p));
  if (odd || host.startsWith("-")) fail(`this is no ${odd ? "part" : "host"}: ${odd ?? host}`, 2);
  if (capture(["git", "status", "--porcelain"], ROOT)) console.log("Only the commit is sent: changes that are not committed stay here.\n");
  const ssh = (script: string) => run(["ssh", host, script]);
  const bun = "$HOME/.bun-sausage/bun-darwin-aarch64/bun";
  ssh(`set -e
[ "$(uname -sm)" = "Darwin arm64" ] || { echo "this is no Mac with Apple silicon: $(uname -sm)" >&2; exit 1; }
xcode-select -p >/dev/null 2>&1 || { echo "Apple's command line tools are missing: run xcode-select --install at the Mac's desktop" >&2; exit 1; }
if [ "$(${bun} --version 2>/dev/null)" != ${BUN} ]; then
  mkdir -p "$HOME/.bun-sausage" && cd "$HOME/.bun-sausage"
  curl -fsSL https://github.com/oven-sh/bun/releases/download/bun-v${BUN}/bun-darwin-aarch64.zip -o bun.zip
  echo "${BUN_SHA256}  bun.zip" | shasum -a 256 -c -
  unzip -qo bun.zip && rm bun.zip
fi
[ -d "$HOME/${THERE}/.git" ] || git init --quiet "$HOME/${THERE}"
cd "$HOME/${THERE}"
git symbolic-ref HEAD refs/heads/${BRANCH}
git config receive.denyCurrentBranch updateInstead`);
  run(["git", "push", "--force", `${host}:${THERE}`, `HEAD:refs/heads/${BRANCH}`], { cwd: ROOT });
  const there = `cd "$HOME/${THERE}" && PATH="$(dirname "${bun}"):$PATH" && export PATH && bun tools/mac.ts`;
  ssh(`${there} setup`);
  const done = Bun.spawnSync(["ssh", host, `${there} check ${parts.join(" ")}`], { stdin: "ignore", stdout: "inherit", stderr: "inherit" });
  rmSync(OUT, { recursive: true, force: true });
  mkdirSync(join(ROOT, ".local"), { recursive: true });
  run(["scp", "-qr", `${host}:${THERE}/.local/mac`, join(ROOT, ".local")]);
  console.log(`\nThe logs and pictures are here too, in ${OUT}`);
  process.exit(done.exitCode ?? 1);
}

const [verb, ...rest] = process.argv.slice(2);
if (verb === "remote" && rest.length) remote(rest[0], rest.slice(1));
else if (verb === "setup" && !rest.length) {
  onMac();
  await setup();
} else if (verb === "check") {
  onMac();
  await check(rest);
} else fail("usage: bun tools/mac.ts remote USER@HOST [PART...] | setup | check [PART...]", 2);
