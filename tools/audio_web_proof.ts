/** ADR 0114 browser audio acceptance. Run from the repository root on Linux. */
import { cpSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { spawn } from "node:child_process";
import { homedir, tmpdir } from "node:os";
import { join } from "node:path";
import { gzipSync } from "node:zlib";
import { capture, ROOT, run } from "./lib/run";

const target = "examples/sandbox_audio_web";
const graphics = "examples/sandbox_web";
const out = join(ROOT, "build/audio_web");
mkdirSync(out, { recursive: true });
if (process.argv[2] === "--browser") {
  await prove(process.argv[3]);
  process.exit(0);
}
if (!process.argv.includes("--no-build")) {
  const env = {
    BLOOD_WASM_LD:
      process.env.BLOOD_WASM_LD ??
      capture(["rustc", "--print", "sysroot"]) +
        "/lib/rustlib/x86_64-unknown-linux-gnu/bin/gcc-ld/wasm-ld",
  };
  function wasm(cwd: string, entry: string, name: string) {
    run(
      [
        "blood",
        "build",
        entry,
        "--target",
        "wasm32-unknown-unknown",
        "--emit",
        "cdylib",
        "--opt",
        "z",
        "-o",
        join(out, name + ".wasm"),
      ],
      { cwd, env },
    );
  }

  // Blood's common.ld_flags also affect native links. Stage the two WASM variants
  // separately and include the actual sandbox exports in the combined module.
  const stage = join(out, "workspace");
  const read = (file: string) => readFileSync(join(ROOT, file), "utf8");
  const workspace = read("workspace.blood");
  const members = [
    target,
    graphics,
    ...Array.from(workspace.matchAll(/"(third_party\/[^"]+)"/g), (m) => m[1]),
  ];
  for (const name of members) {
    if (!/^(packages|third_party|examples)\/[a-zA-Z0-9_\/-]+$/.test(name))
      throw Error("Unexpected member " + name);
    const dest = join(stage, name);
    rmSync(dest, { recursive: true, force: true });
    mkdirSync(dest, { recursive: true });
    cpSync(join(ROOT, name), dest, { recursive: true });
    const manifest = read(name + "/package.blood");
    for (const [, path] of manifest.matchAll(/\.Path\s*\{\s*path:\s*"([^"]+)"/g)) {
      const dep = join(name, path);
      if (!members.includes(dep)) members.push(dep);
    }
  }
  writeFileSync(
    join(stage, "workspace.blood"),
    "Workspace { members: " +
      JSON.stringify(members) +
      ", " +
      workspace.match(/toolchain: "[^"]+"/)![0] +
      " }\n",
  );
  cpSync(join(ROOT, "package.lock"), join(stage, "package.lock"));
  const manifest = read(target + "/package.blood")
    .replace(/entry: .*\n/, "")
    .replace(
      'symbols: ["sausage_*"]',
      'symbols: ["sausage_*"], common: Link { ld_flags: ["--allow-undefined", "--export-memory"] }',
    );
  writeFileSync(join(stage, target, "package.blood"), manifest);
  wasm(stage, target, "audio");
  wasm(stage, graphics, "base");
  const deps = read(graphics + "/package.blood")
    .split("\n")
    .filter((line) => line.includes("Dep {") && !manifest.includes(line));
  writeFileSync(
    join(stage, target, "package.blood"),
    manifest.replace("deps: [", "deps: [\n" + deps.join("\n")),
  );
  for (const file of readdirSync(join(ROOT, graphics, "src")).filter((f) => f.endsWith(".blood"))) {
    writeFileSync(
      join(stage, target, "src/graphics_" + file),
      read(graphics + "/src/" + file)
        .replace(/^namespace \w+/m, "namespace sandbox_audio_web")
        .replaceAll('@export("sausage_', '@export("sausage_graphics_'),
    );
  }
  wasm(stage, target, "combined");
}
const native = Bun.spawnSync(["blood", "run", target], { cwd: ROOT, stderr: "inherit" });
if (native.exitCode || native.stdout.length !== 45 * 2304 * 8)
  throw Error("native reference failed");
writeFileSync(join(out, "native.pcm"), native.stdout);

async function bundle(file: string, name: string) {
  const result = await Bun.build({
    entrypoints: [join(ROOT, file)],
    target: "browser",
    format: "esm",
    minify: true,
    outdir: out,
    naming: name + ".js",
  });
  if (!result.success) throw new AggregateError(result.logs);
}
await bundle(target + "/proof.ts", "proof");
await bundle("packages/audio_baudio_web/web/bridge.ts", "audio");
await bundle("packages/web_host/web/index.ts", "base");
const gzip = (name: string) => gzipSync(readFileSync(join(out, name)), { level: 9 }).length;
const base = gzip("base.wasm"),
  combined = gzip("combined.wasm"),
  js = gzip("audio.js");
const total = combined + gzip("base.js") + js;
console.log({ base, combined, wasmDelta: combined - base, jsDelta: js, total });
if (total > 3_000_000) throw Error("combined browser code exceeds 3 MB");
for (const browser of ["Chrome", "Firefox"])
  run(["xvfb-run", "-a", "bun", import.meta.path, "--browser", browser]);

async function prove(browser: string) {
  const profile = mkdtempSync(join(tmpdir(), "sausage-audio-"));
  const result = Promise.withResolvers<{ ok?: boolean }>();
  const token = crypto.randomUUID();
  const server = Bun.serve({
    hostname: "127.0.0.1",
    port: 0,
    async fetch(req) {
      const path = new URL(req.url).pathname;
      if (req.method === "POST" && path === "/" + token) {
        result.resolve(await req.json());
        return new Response("ok");
      }
      if (path === "/gesture") {
        // A real pointer click, with normal browser autoplay policies.
        const window = capture([
          "timeout",
          "6",
          "xdotool",
          "search",
          "--sync",
          "--onlyvisible",
          "--name",
          "SausageAudioReady",
        ]);
        if (
          !window ||
          Bun.spawnSync([
            "xdotool",
            "windowfocus",
            window,
            "sleep",
            "0.5",
            "mousemove",
            "--window",
            window,
            "350",
            "360",
            "click",
            "1",
          ]).exitCode
        )
          result.reject(Error("could not send gesture"));
        return new Response("ok");
      }
      if (path === "/")
        return new Response(
          '<!doctype html><title>Audio</title><script type="module" src="proof.js"></script>',
          { headers: { "Content-Type": "text/html" } },
        );
      if (!["/proof.js", "/audio.wasm", "/native.pcm"].includes(path))
        return new Response(null, { status: 404 });
      return new Response(Bun.file(join(out, path)));
    },
  });
  const chrome = [
    process.env.CHROME ??
      join(homedir(), ".cache/ms-playwright/chromium-1259/chrome-linux64/chrome"),
    "--user-data-dir=" + profile,
    "--no-first-run",
    "--no-default-browser-check",
    "--disable-background-timer-throttling",
    "--disable-renderer-backgrounding",
  ];
  writeFileSync(
    join(profile, "user.js"),
    `user_pref("browser.aboutwelcome.enabled", false);
user_pref("browser.shell.checkDefaultBrowser", false);
user_pref("datareporting.policy.dataSubmissionPolicyBypassNotification", true);`,
  );
  const firefox = ["firefox", "--no-remote", "--new-instance", "--profile", profile];
  const [cmd, ...args] = browser === "Chrome" ? chrome : firefox;
  const child = spawn(cmd, [...args, server.url.href + "?" + token], { detached: true });
  let logs = "";
  child.stderr.on("data", (chunk) => (logs = (logs + chunk).slice(-3000)));
  child.stdout.resume();
  child.on("error", result.reject);
  child.on("exit", (code) => result.reject(Error(browser + " exited " + code + " " + logs)));
  const timeout = setTimeout(() => result.reject(Error(browser + " timeout " + logs)), 45000);
  try {
    const data = await result.promise;
    console.log(browser, JSON.stringify(data));
    if (!data.ok) throw Error(browser + " proof failed");
  } finally {
    clearTimeout(timeout);
    server.stop(true);
    if (child.pid && child.exitCode === null) {
      const done = new Promise((resolve) => child.once("exit", resolve));
      process.kill(-child.pid, "SIGTERM");
      await done;
    }
    rmSync(profile, { force: true, recursive: true, maxRetries: 5 });
  }
}
