/** Saves, options, tabs and optional packs in real browsers, ADR 0114, slice 6. It needs what tools/web_proof.ts needs, and runs that
 * first, as it builds the game. `--no-build` takes what is in build/web, and the name of a browser runs that one only. */
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { spawn } from "node:child_process";
import { homedir, tmpdir } from "node:os";
import { join } from "node:path";
import { gzipSync } from "node:zlib";
import { ROOT, run } from "./lib/run";

const out = join(ROOT, "build/web");
if (!process.argv.includes("--no-build")) run(["bun", "tools/web_proof.ts"], { cwd: ROOT });
const gzip = (name: string) => gzipSync(readFileSync(join(out, name)), { level: 9 }).length;
const size = { wasm: gzip("game.wasm"), js: gzip("sausage.js") };
console.log(JSON.stringify({ gzip: size, code: size.wasm + size.js }));
if (size.wasm + size.js > 3_000_000) throw Error("Web payload over budget");

const bundle = await Bun.build({
  entrypoints: [join(ROOT, "examples/sandbox_web/storage_proof.ts")],
  target: "browser",
});
if (!bundle.success) throw new AggregateError(bundle.logs);
const proof = await bundle.outputs[0].text();
const page = (body: string) =>
  new Response(`<!doctype html><meta charset="utf-8"><title>Sausage | Storage</title>${body}`, {
    headers: { "content-type": "text/html" },
  });
const game = {
  game_id: "sandbox_web",
  wasm: "game.wasm",
  packs: [{ id: "boot", url: "boot.patty" }],
  optional: [{ id: "extra", url: "extra.patty" }],
};
const extra = readFileSync(join(out, "extra.patty"));
const corrupt = Uint8Array.from(extra);
// The first byte of the first asset, which only the check of the contents can see.
const payload = Buffer.from(extra).indexOf("an extra\n");
if (payload < 0) throw Error("extra.patty has no plain asset");
corrupt[payload] ^= 1;

async function prove(browser: string) {
  const profile = mkdtempSync(join(tmpdir(), "sausage-storage-"));
  const result = Promise.withResolvers<{ ok?: boolean }>();
  const token = crypto.randomUUID();
  let pack = "good";
  const server = Bun.serve({
    hostname: "127.0.0.1",
    port: 0,
    async fetch(req) {
      const { pathname } = new URL(req.url);
      if (req.method === "POST" && pathname === "/" + token) {
        result.resolve(await req.json());
        return new Response("ok");
      }
      if (pathname.startsWith("/" + token + "/pack/")) {
        pack = pathname.split("/").at(-1)!;
        return new Response("ok");
      }
      if (pathname === "/") return page(`<script type="module" src="proof.js"></script>`);
      if (pathname === "/game.html")
        return page(`<style>body{margin:0} canvas{display:block;width:640px;height:360px}</style><canvas></canvas>
<script type="module">import { start } from "./sausage.js";
start().then((run) => (window.run = run), (error) => (window.failed = String(error)));
addEventListener("error", (e) => (window.failed = e.message));</script>`);
      if (pathname === "/proof.js") return new Response(proof, { headers: { "content-type": "text/javascript" } });
      if (pathname === "/game.json") return Response.json(game);
      if (pathname === "/extra.patty") {
        // Slow enough that the game has to go on without it, and a bad one is kept by the browser, so that
        // another try has to ask past its cache.
        await Bun.sleep(500);
        if (pack === "missing") return new Response(null, { status: 404 });
        const bytes = pack === "corrupt" ? corrupt : pack === "short" ? extra.subarray(0, extra.length - 9) : extra;
        return new Response(bytes, { headers: { "cache-control": pack === "good" ? "no-store" : "max-age=3600" } });
      }
      const name = pathname.slice(1);
      if (!["game.wasm", "boot.patty", "sausage.js"].includes(name)) return new Response(null, { status: 404 });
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
    "--disable-popup-blocking",
    "--disable-background-timer-throttling",
    "--disable-renderer-backgrounding",
    "--enable-features=Vulkan",
    "--use-angle=vulkan",
    "--disable-vulkan-surface",
  ];
  writeFileSync(
    join(profile, "user.js"),
    // Firefox opens a tab behind the page that asks for it, where it draws no frames. Its own window is in front.
    `user_pref("dom.webgpu.enabled",true);
user_pref("gfx.webgpu.ignore-blocklist",true);
user_pref("dom.webgpu.allow-present-without-readback",false);
user_pref("dom.disable_open_during_load",false);
user_pref("browser.link.open_newwindow",2);
user_pref("dom.min_background_timeout_value",20);
user_pref("dom.timeout.enable_budget_timer_throttling",false);`,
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
  const timeout = setTimeout(() => result.reject(Error(browser + " timeout " + logs)), 180_000);
  try {
    const data = await result.promise;
    console.log(browser, JSON.stringify(data));
    if (!data.ok) throw Error(browser + " storage proof failed");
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
// Both at once, as neither measures time. The first failure is told once both have cleaned up.
const all = ["Chrome", "Firefox"];
const named = all.filter((x) => process.argv.includes(x));
const ends = await Promise.allSettled((named.length ? named : all).map(prove));
for (const end of ends) if (end.status === "rejected") throw end.reason;
