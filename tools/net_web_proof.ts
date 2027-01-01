/** ADR 0114 browser network acceptance. Run from the repository root on Linux. */
import {
  cpSync,
  mkdirSync,
  mkdtempSync,
  readdirSync,
  readFileSync,
  rmSync,
  writeFileSync,
} from "node:fs";
import { spawn } from "node:child_process";
import { homedir, tmpdir } from "node:os";
import { join } from "node:path";
import { gzipSync } from "node:zlib";
import { capture, ROOT, run } from "./lib/run";
import { createRendezvousServer } from "./rendezvous";

const executable = process.env.TURNSERVER ?? Bun.which("turnserver");
const allowNoTurn = process.argv.includes("--allow-no-turn");
if (!executable && !allowNoTurn)
  throw Error(
    "coturn required. Set TURNSERVER or pass --allow-no-turn to skip relay coverage.",
  );
const target = "examples/sandbox_net_web";
const graphics = "examples/sandbox_web";
const out = join(ROOT, "build/net_web");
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
    "examples/sandbox_audio_web",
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
    for (const [, path] of manifest.matchAll(
      /\.Path\s*\{\s*path:\s*"([^"]+)"/g,
    )) {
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
  wasm(stage, target, "net");
  let manifest = read(target + "/package.blood");
  for (const [source, prefix] of [
    [graphics, "graphics"],
    ["examples/sandbox_audio_web", "audio"],
  ]) {
    const deps = read(source + "/package.blood")
      .split("\n")
      .filter((line) => line.includes("Dep {") && !manifest.includes(line));
    manifest = manifest.replace("deps: [", "deps: [\n" + deps.join("\n"));
    for (const file of readdirSync(join(ROOT, source, "src")).filter((f) => f.endsWith(".blood"))) {
      writeFileSync(
        join(stage, target, "src", prefix + "_" + file),
        read(source + "/src/" + file)
          .replace(/^namespace \w+/m, "namespace sandbox_net_web")
          .replaceAll('@export("sausage_', '@export("sausage_' + prefix + "_"),
      );
    }
  }
  writeFileSync(join(stage, target, "package.blood"), manifest);
  wasm(stage, target, "combined");
}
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
await bundle("packages/web_host/web/index.ts", "base");
await bundle("packages/audio_baudio_web/web/bridge.ts", "audio");
await bundle("packages/net_web/web/bridge.ts", "net");
let raw = 0,
  gzip = 0;
for (const name of ["combined.wasm", "base.js", "audio.js", "net.js"]) {
  const bytes = readFileSync(join(out, name));
  const size = gzipSync(bytes, { level: 9 }).length;
  raw += bytes.length;
  gzip += size;
  console.log(name, { raw: bytes.length, gzip: size });
}
console.log({ raw, gzip });
if (gzip > 3000000) throw Error("browser bundle exceeds 3 MB");
for (const browser of ["Chrome", "Firefox"])
  run([
    "xvfb-run",
    "-a",
    "bun",
    import.meta.path,
    "--browser",
    browser,
    ...(allowNoTurn ? ["--allow-no-turn"] : []),
  ]);

async function prove(browser: string) {
  const profile = mkdtempSync(join(tmpdir(), "sausage-net-"));
  const result = Promise.withResolvers<{ ok?: boolean }>();
  const token = crypto.randomUUID();
  const direct = createRendezvousServer({ port: 0 });
  const blocked = createRendezvousServer({ port: 0, relay_only: true });
  const secret = crypto.randomUUID();
  const port = 40000 + Math.floor(Math.random() * 5000);
  const relay = executable
    ? Bun.spawn(
        [
          executable,
          "-n",
          "--no-cli",
          "--no-tls",
          "--no-dtls",
          "--no-tcp",
          "--no-tcp-relay",
          "--allow-loopback-peers",
          "--listening-ip=127.0.0.1",
          "--relay-ip=127.0.0.1",
          "--listening-port=" + port,
          "--pidfile=" + join(profile, "turn.pid"),
          "--realm=localhost",
          "--use-auth-secret",
          "--static-auth-secret=" + secret,
          "--log-file=stdout",
          "--relay-threads=1",
        ],
        { stdout: "ignore", stderr: "inherit" },
      )
    : undefined;
  const turn = relay
    ? createRendezvousServer({
        port: 0,
        relay_only: true,
        turn: { secret, urls: ["turn:127.0.0.1:" + port], ttl_s: 120 },
      })
    : undefined;
  const url = (s: typeof direct) => "ws://127.0.0.1:" + s.port + "/v1/ws";
  const count = process.env.NET_WEB_LONG ? 36000 : 300;
  const server = Bun.serve({
    hostname: "127.0.0.1",
    port: 0,
    async fetch(req) {
      const path = new URL(req.url).pathname;
      if (req.method === "POST" && path === "/" + token) {
        result.resolve(await req.json());
        return new Response("ok");
      }
      if (path === "/config")
        return Response.json({
          direct: url(direct),
          blocked: url(blocked),
          turn: turn && url(turn),
          count,
        });
      if (path === "/" || path === "/tab")
        return new Response(
          '<!doctype html><title>Net</title><script type="module" src="/proof.js"></script>',
          { headers: { "Content-Type": "text/html" } },
        );
      if (!["/proof.js", "/net.wasm"].includes(path))
        return new Response(null, { status: 404 });
      return new Response(Bun.file(join(out, path)));
    },
  });
  const chrome = [
    process.env.CHROME ??
      join(
        homedir(),
        ".cache/ms-playwright/chromium-1259/chrome-linux64/chrome",
      ),
    "--user-data-dir=" + profile,
    "--no-first-run",
    "--no-default-browser-check",
    "--disable-popup-blocking",
  ];
  writeFileSync(
    join(profile, "user.js"),
    `user_pref("browser.aboutwelcome.enabled", false);
user_pref("dom.disable_open_during_load", false);
user_pref("media.peerconnection.ice.loopback", true);
user_pref("browser.shell.checkDefaultBrowser", false);
user_pref("datareporting.policy.dataSubmissionPolicyBypassNotification", true);`,
  );
  const firefox = [
    "firefox",
    "--no-remote",
    "--new-instance",
    "--profile",
    profile,
  ];
  const [cmd, ...args] = browser === "Chrome" ? chrome : firefox;
  const child = spawn(cmd, [...args, server.url.href + "?" + token], {
    detached: true,
  });
  let logs = "";
  child.stderr.on("data", (chunk) => (logs = (logs + chunk).slice(-3000)));
  child.stdout.resume();
  child.on("error", result.reject);
  child.on("exit", (code) =>
    result.reject(Error(browser + " exited " + code + " " + logs)),
  );
  const timeout = setTimeout(
    () => result.reject(Error(browser + " timeout " + logs)),
    90000 + count * 17,
  );
  try {
    const data = await result.promise;
    console.log(browser, JSON.stringify(data));
    if (!data.ok) throw Error(browser + " proof failed");
  } finally {
    clearTimeout(timeout);
    server.stop(true);
    await Promise.all([direct.stop(), blocked.stop(), turn?.stop()]);
    relay?.kill();
    if (child.pid && child.exitCode === null) {
      const done = new Promise((resolve) => child.once("exit", resolve));
      process.kill(-child.pid, "SIGTERM");
      await done;
    }
    rmSync(profile, { force: true, recursive: true, maxRetries: 5 });
  }
}
