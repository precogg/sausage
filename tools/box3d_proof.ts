/** ADR 0114. Set BLOOD_WASM_LD if a compatible wasm-ld isn't on PATH. */
import { mkdirSync, readFileSync } from "node:fs";
import { resolve } from "node:path";
import { capture, fail, program, ROOT, run } from "./lib/run";

const target = "examples/box3d_proof";
const native = resolve(ROOT, "build", program("box3d_proof"));
const wasm = resolve(ROOT, "build", "box3d_proof.wasm");
mkdirSync(resolve(ROOT, "build"), { recursive: true });
run(["blood", "build", target, "-o", native], { cwd: ROOT });
const expected = capture([native], ROOT) ?? fail("Native box3d proof failed");
if (!/^[1-9][0-9]*$/.test(expected)) fail(`Invalid native digest ${expected}`);
run(["blood", "build", target, "--target", "wasm32-unknown-unknown", "--emit", "cdylib", "-o", wasm], { cwd: ROOT });
const module = new WebAssembly.Module(readFileSync(wasm));
const imports = WebAssembly.Module.imports(module);
if (imports.length) fail(`Unexpected host imports ${JSON.stringify(imports)}`);
const host = new WebAssembly.Instance(module).exports as { __wasm_call_ctors?: () => void; box3d_digest: () => bigint };
host.__wasm_call_ctors?.();
const actual = BigInt.asUintN(64, host.box3d_digest()).toString();
if (actual !== expected) fail(`box3d pose digest differs. Native ${expected}, wasm32 ${actual}`);
console.log(`512 boxes, two distance joints, a convex hull and a triangle mesh, 60 frames, zero wasm imports. Native and wasm32 pose digest ${actual}`);
