#!/usr/bin/env bun
/**
 * Build and run loader.c. From any directory, after tools/build_deps.ts:
 *
 *     bun packages/sdl3/tests/loader.ts [--sanitize address|undefined|thread]       (undefined and thread: not on Windows)
 */
import { runWithSdl } from "./with_sdl";

// Room for two pictures of 512 by 512 with their files, and not for three.
runWithSdl("loader", ["MAX_READY_BYTES=2500000u"], ["address", "undefined", "thread"]);
