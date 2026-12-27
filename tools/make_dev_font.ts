#!/usr/bin/env bun
/**
 * Make packages/runner/font/overlay.font, the font of the panels in `sausage dev`, and put its license beside it.
 *
 *     blood build packages/cli -o build/sausage && bun tools/make_dev_font.ts       (build/sausage.exe on Windows)
 *
 * It is OpenMono (https://github.com/anomalyco/openmono), semi-condensed and medium, under the SIL Open Font License 1.1.
 * Only the atlas is kept here, so nobody needs the font to build. Run this again to change the characters below.
 */
import { createHash } from "node:crypto";
import { mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { ROOT, fail, program, run } from "./lib/run";

const OUT = join(ROOT, "packages/runner/font");
// A commit, not a tag: a tag can be moved.
const PIN = "6a91729ee0fcdd22894bac658db77145cf128401";
const URL = `https://raw.githubusercontent.com/anomalyco/openmono/${PIN}`;
const FONT = ["fonts/OpenMono/ttf/OpenMono-SemiCondensedMedium.ttf", "2ee57ae8ffd2fcef216222e812d9d9f36e5a8a46efdd6e66fe6e248ee99cfc16"];
const LICENSE = ["OFL.txt", "1cd7104eb5b154ededc31554380a42d73aff422da1be1e726e3317581b6b4962"];
// Beside ASCII: punctuation, arrows, marks, box drawing, and blocks for small charts.
const EXTRA = "°±·×–—‘’“”•…←↑→↓↳▲▶▼◀◆■□○●│─┌┐└┘├┤┬┴┼░▒▓█▁▂▃▄▅▆▇µ";

async function download([path, want]: string[]): Promise<Buffer> {
  const response = await fetch(`${URL}/${path}`);
  if (!response.ok) fail(`${path}: HTTP ${response.status}`);
  const data = Buffer.from(await response.arrayBuffer());
  const got = createHash("sha256").update(data).digest("hex");
  if (got !== want) fail(`${path} is not the pinned file: sha256 ${got}, not ${want}`);
  return data;
}

const [font, license] = await Promise.all([download(FONT), download(LICENSE)]);
const game = mkdtempSync(join(tmpdir(), "dev-font-"));
process.on("exit", () => rmSync(game, { recursive: true, force: true }));
mkdirSync(join(game, "assets"));
writeFileSync(join(game, "assets/mono.ttf"), font);
writeFileSync(join(game, "assets/overlay.font.toml"), `font = "mono.ttf"\npx_per_em = 32\ncharset = "ascii"\nextra_chars = "${EXTRA}"\n`);
writeFileSync(join(game, "sausage.toml"), `[project]\nname = "overlay"\n[engine]\npath = "${ROOT.replaceAll("\\", "/")}"\n`);
run([join(ROOT, "build", program("sausage")), "cook"], { cwd: game });

const cooked = join(game, ".sausage/assets");
const made = readdirSync(cooked).map((f) => readFileSync(join(cooked, f))).filter((d) => d.toString("latin1", 0, 4) === "SAT1");
if (made.length !== 1) fail(`expected one cooked font, found ${made.length}`);
mkdirSync(OUT, { recursive: true });
writeFileSync(join(OUT, "overlay.font"), made[0]);
writeFileSync(join(OUT, "OFL.txt"), license);
console.log(`made ${join(OUT, "overlay.font")} (${made[0].length} bytes)`);
