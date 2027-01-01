/** Linux acceptance proof, ADR 0114. Requires Chrome for Testing, Firefox, Xvfb and a hardware Vulkan driver. */
import { cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { spawn } from "node:child_process";
import { homedir, tmpdir } from "node:os";
import { join } from "node:path";
import { gzipSync } from "node:zlib";
import { buildRuntime } from "./build_web_runtime";
import { capture, ROOT, run } from "./lib/run";

const target = "examples/sandbox_web";
const out = join(ROOT, "build/web");
mkdirSync(out, { recursive: true });
cpSync(await buildRuntime(), join(out, "sausage.js"));
if (!process.argv.includes("--no-build")) {
  const linker =
    process.env.BLOOD_WASM_LD ??
    capture(["rustc", "--print", "sysroot"]) + "/lib/rustlib/x86_64-unknown-linux-gnu/bin/gcc-ld/wasm-ld";
  run(
    [
      "blood",
      "build",
      target,
      "--target",
      "wasm32-unknown-unknown",
      "--emit",
      "cdylib",
      "--opt",
      "z",
      "-o",
      join(out, "game.wasm"),
    ],
    { cwd: ROOT, env: { BLOOD_WASM_LD: linker } },
  );
  // Blood propagates common.ld_flags to native links. Isolate the native cooker from the WASM package.
  const cook = join(ROOT, "build/web_cook");
  const members = [target + "/cook"];
  for (const name of members) {
    const path = join(ROOT, name);
    const manifest = readFileSync(join(path, "package.blood"), "utf8");
    for (const [, dep] of manifest.matchAll(/\.Path\s*\{\s*path:\s*"([^"]+)"/g)) {
      const member = join(name, dep);
      if (!/^packages\/[a-z0-9_]+$/.test(member)) throw Error("Unexpected cooker dependency " + member);
      if (!members.includes(member)) members.push(member);
    }
    rmSync(join(cook, name), { recursive: true, force: true });
    cpSync(path, join(cook, name), { recursive: true });
  }
  const pin = readFileSync(join(ROOT, "workspace.blood"), "utf8").match(/toolchain: "[^"]+"/)![0];
  writeFileSync(join(cook, "workspace.blood"), "Workspace { members: " + JSON.stringify(members) + ", " + pin + " }\n");
  run(["blood", "pkg", "lock"], { cwd: cook });
  run(["blood", "run", members[0]], { cwd: cook });
}
const sizes = ["game.wasm", "sausage.js", "boot.patty"].map((name) => {
  const data = readFileSync(join(out, name));
  return { name, raw: data.length, gzip: gzipSync(data, { level: 9 }).length };
});
const code = sizes[0].gzip + sizes[1].gzip;
console.log(JSON.stringify({ sizes, code }));
if (code > 3_000_000 || sizes[2].raw > 7_000_000) throw Error("Web payload over budget");
writeFileSync(
  join(out, "game.json"),
  JSON.stringify({ game_id: "sandbox_web", wasm: "game.wasm", packs: [{ id: "boot", url: "boot.patty" }] }),
);
writeFileSync(
  join(out, "index.html"),
  `<!doctype html><meta charset="utf-8"><title>Sausage | WebGPU</title>
<style>body{margin:0} canvas{display:block;width:100vw;height:100vh;touch-action:none}</style>
<canvas></canvas><script type="module">
if(location.search.startsWith("?proof=")) import("./proof.js"); else (await import("./sausage.js")).start();
</script>`,
);
const bundle = await Bun.build({
  entrypoints: [join(ROOT, target, "proof.ts")],
  external: ["/sausage.js"],
  target: "browser",
  outdir: out,
});
if (!bundle.success) throw new AggregateError(bundle.logs);

async function prove(browser: string) {
  const profile = mkdtempSync(join(tmpdir(), "sausage-web-"));
  const result = Promise.withResolvers<{ ok?: boolean }>();
  const token = crypto.randomUUID();
  const server = Bun.serve({
    hostname: "127.0.0.1",
    port: 0,
    async fetch(req) {
      const url = new URL(req.url);
      if (url.pathname === "/gpu/" + token) {
        // Firefox redacts adapter.info. Match the GPU client to this isolated browser process group.
        const xml = capture(["nvidia-smi", "-q", "-x"]) ?? "";
        for (const card of xml.split("<gpu id=").slice(1)) {
          for (const [, pid] of card.matchAll(/<pid>([0-9]+)<\/pid>/g)) {
            try {
              const stat = readFileSync("/proc/" + pid + "/stat", "utf8");
              const group = Number(stat.slice(stat.lastIndexOf(")") + 2).split(" ")[2]);
              if (group === child.pid) return new Response(card.match(/<product_name>([^<]+)/)?.[1]);
            } catch {
              /* Process exited between samples. */
            }
          }
        }
        return new Response("No GPU client");
      }
      if (req.method === "POST" && url.pathname === "/" + token) {
        const data = await req.json();
        result.resolve(data);
        return new Response("ok");
      }
      const name = url.pathname.slice(1) || "index.html";
      if (!["index.html", "game.json", "game.wasm", "boot.patty", "sausage.js", "proof.js"].includes(name))
        return new Response(null, { status: 404 });
      return new Response(Bun.file(join(out, name)));
    },
  });
  const chrome = [
    process.env.CHROME ?? join(homedir(), ".cache/ms-playwright/chromium-1259/chrome-linux64/chrome"),
    "--user-data-dir=" + profile,
    "--no-first-run",
    "--no-default-browser-check",
    "--enable-unsafe-webgpu",
    "--ignore-gpu-blocklist",
    "--disable-background-timer-throttling",
    "--disable-renderer-backgrounding",
    "--enable-features=Vulkan",
    "--use-angle=vulkan",
    "--disable-vulkan-surface",
  ];
  writeFileSync(
    join(profile, "user.js"),
    `user_pref("dom.webgpu.enabled",true);
user_pref("gfx.webgpu.ignore-blocklist",true);
user_pref("dom.webgpu.allow-present-without-readback",false);`,
  );
  const firefox = ["firefox", "--no-remote", "--new-instance", "--profile", profile];
  const child = spawn(
    "xvfb-run",
    ["-a", ...(browser === "Chrome" ? chrome : firefox), server.url.href + "?proof=" + token],
    {
      detached: true,
      env: { ...process.env, VK_ICD_FILENAMES: "/usr/share/vulkan/icd.d/nvidia_icd.json" },
    },
  );
  let logs = "";
  child.stderr.on("data", (chunk) => (logs = (logs + chunk).slice(-3000)));
  child.stdout.resume();
  child.on("error", result.reject);
  child.on("exit", (code) => result.reject(Error(browser + " exited " + code + " " + logs)));
  const timeout = setTimeout(() => result.reject(Error(browser + " timeout " + logs)), 90000);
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
for (const browser of ["Chrome", "Firefox"]) await prove(browser);
