#!/usr/bin/env bun
/**
 * Fetch Microsoft's DXC, which makes DXIL for Direct3D 12 of the HLSL that `sausage cook` writes (ADR 0069).
 *
 *     bun tools/get_dxc.ts            into .local/dxc, where `sausage cook` and the tests look for it
 *
 * Only for cooking shaders with `dxil` in their formats; nothing else needs it, and no game ships it. The release is pinned
 * here with the SHA-256 that GitHub publishes for it. Microsoft builds DXC for Windows and Linux on x86-64, not for macOS:
 * cook DXIL on one of those. Only `dxc` and the open `libdxcompiler` are used (LLVM's licence). From 1.8.2505 on, DXC
 * signs DXIL itself; the `dxil` library in the archive, under Microsoft's licence for Windows alone, is not needed.
 */
import { createHash } from "node:crypto";
import { chmodSync, existsSync, mkdirSync, renameSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ROOT, WINDOWS, capture, fail, program, run } from "./lib/run";

const RELEASE = "https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611";
const FILES: Record<string, { file: string; sha256: string }> = {
  "linux-x64": { file: "linux_dxc_2026_11_25.x86_x64.tar.gz", sha256: "71ee050836a94a9086dd8dfae37c7aa82e7bec55743f4601c3c38d6fb648f005" },
  "win32-x64": { file: "dxc_2026_11_26.zip", sha256: "c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113" },
};
const OUT = join(ROOT, ".local", "dxc");
// The Windows archive keeps each architecture in a folder of its own.
const dxcIn = (dir: string) => join(dir, ...(WINDOWS ? ["bin", "x64"] : ["bin"]), program("dxc"));
const DXC = dxcIn(OUT);

const pin = FILES[`${process.platform}-${process.arch}`];
if (!pin) fail(`Microsoft publishes no DXC for ${process.platform}-${process.arch}; cook DXIL on Windows or Linux on x86-64`);

const have = existsSync(DXC) ? capture([DXC, "--version"]) : undefined;
if (have?.includes("1.10.2611")) {
  console.log(`${DXC} is there: ${have.split("\n")[0]}`);
  process.exit(0);
}

const response = await fetch(`${RELEASE}/${pin.file}`);
if (!response.ok) fail(`could not fetch ${pin.file}: ${response.status} ${response.statusText}`);
const data = new Uint8Array(await response.arrayBuffer());
const got = createHash("sha256").update(data).digest("hex");
if (got !== pin.sha256) fail(`${pin.file} is not the pinned file: sha256 ${got}, not ${pin.sha256}`);

// Unpacked and tried beside .local/dxc, which is replaced only by a DXC that runs: one cut short is never found there.
const NEXT = `${OUT}.next`;
rmSync(NEXT, { recursive: true, force: true });
mkdirSync(NEXT, { recursive: true });
const archive = join(NEXT, pin.file);
writeFileSync(archive, data);
// Windows 10 and later have bsdtar, which reads zip files too.
run(["tar", "-xf", archive, "-C", NEXT]);
rmSync(archive);
if (!existsSync(dxcIn(NEXT))) fail(`${pin.file} has no ${dxcIn(NEXT).slice(NEXT.length + 1)}`);
if (!WINDOWS) chmodSync(dxcIn(NEXT), 0o755);
const version = capture([dxcIn(NEXT), "--version"]);
if (!version?.includes("1.10.2611")) fail(`${dxcIn(NEXT)} does not run as DXC 1.10.2611: ${version ?? "no answer"}`);
rmSync(OUT, { recursive: true, force: true });
renameSync(NEXT, OUT);
console.log(`${DXC}: ${version.split("\n")[0]}`);
