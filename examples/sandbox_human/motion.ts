#!/usr/bin/env bun
/**
 * Film one of the lab's scenes into build/wobbly-MODE.mp4. Needs FFmpeg.
 *
 *     bun examples/sandbox_human/motion.ts [MODE]       motion without one
 *
 * The temporary raw capture takes about 1 GiB.
 */
import { mkdirSync, mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { ROOT, fail, program, run } from "../../tools/lib/run";

const MODES = [
  "motion", "physics", "recovery", "locomotion", "terrain", "response", "jump", "air", "navigation", "traversal", "mantle", "platforms", "play",
];
const mode = process.argv[2] ?? "motion";
if (!MODES.includes(mode)) fail(`usage: motion.ts [${MODES.join("|")}]`, 2);

const frames = mkdtempSync(join(tmpdir(), "motion-"));
process.on("exit", () => rmSync(frames, { recursive: true, force: true }));
const lab = join("build", program("sandbox_human"));
mkdirSync(join(ROOT, "build"), { recursive: true });
run(["blood", "build", "examples/sandbox_human", "-o", lab], { cwd: ROOT });
run([join(ROOT, lab), `--${mode}`, frames], { cwd: ROOT });
run([
  "ffmpeg", "-loglevel", "error", "-y", "-f", "image2", "-vcodec", "rawvideo", "-pixel_format", "rgba", "-video_size", "768x512",
  "-framerate", "48", "-i", join(frames, "%d.rgba"), "-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "16",
  "-movflags", "+faststart", `build/wobbly-${mode}.mp4`,
], { cwd: ROOT });
