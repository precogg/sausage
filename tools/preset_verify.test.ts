/** Full scaffold check on a machine with Vulkan and wasm-ld. Run with SAUSAGE_TEST_PRESETS=1 bun test tools/preset_verify.test.ts. */
import { expect, test } from "bun:test";
import { cpSync, existsSync, mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { releaseFiles } from "./lib/package";
import { program, ROOT } from "./lib/run";
import { verifyBareStarter } from "./lib/verify";

test.skipIf(process.env.SAUSAGE_TEST_PRESETS !== "1")("blood and web build from an engine without vendor or build_deps", async () => {
  const engine = mkdtempSync(join(tmpdir(), "bare-sausage-"));
  try {
    for (const path of [...releaseFiles(ROOT), "VERSION", "workspace.blood", "package.lock"]) {
      expect(path.split("/")).not.toContain("vendor");
      cpSync(join(ROOT, path), join(engine, path));
    }
    expect(existsSync(join(engine, "tools/build_deps.ts"))).toBe(false);
    await verifyBareStarter(engine, join(ROOT, "build", program("sausage")));
  } finally {
    rmSync(engine, { recursive: true, force: true });
  }
}, 1_200_000);
