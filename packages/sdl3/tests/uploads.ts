#!/usr/bin/env bun
/**
 * Build and run uploads.c, on the GPU there is. From any directory, after tools/build_deps.ts:
 *
 *     bun packages/sdl3/tests/uploads.ts [--sanitize address|undefined]       (undefined: not on Windows)
 *
 * It is done with the kept transfer buffer that ships, and with a small one, which is full more often.
 */
import { runWithSdl } from "./with_sdl";

// A graphics driver never gives some of its memory back; what gpu.c has to give back, the test counts itself.
const env = { ASAN_OPTIONS: "detect_leaks=0" };
for (const defines of [[], ["STAGING_BYTES=(1u<<20)"]]) runWithSdl("uploads", defines, ["address", "undefined"], env);
