#!/usr/bin/env bun
/**
 * Make the fonts of `sausage dev` in packages/runner_core/font, and put their licenses beside them.
 *
 *     blood build packages/cli -o build/sausage && bun tools/make_dev_font.ts       (build/sausage.exe on Windows)
 *
 * overlay.font is OpenMono (https://github.com/anomalyco/openmono), semi-condensed and medium: names, values and what one
 * types. label.font, strong.font and bold.font are Barlow Semi Condensed 500, 600 and 700 (https://github.com/jpt/barlow):
 * buttons and messages. All are under the SIL Open Font License 1.1.
 * Only the atlases are kept here, so nobody needs the fonts to build. Run this again to change the characters below.
 */
import { createHash } from "node:crypto";
import { mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { ROOT, fail, program, run } from "./lib/run";

const OUT = join(ROOT, "packages/runner_core/font");
// Commits, not tags: a tag can be moved.
const OPENMONO = "https://raw.githubusercontent.com/anomalyco/openmono/6a91729ee0fcdd22894bac658db77145cf128401";
const BARLOW = "https://raw.githubusercontent.com/google/fonts/d50d12f162efc7bde4ce60f64b03949c56c9f317/ofl/barlowsemicondensed";
// Beside ASCII: punctuation, arrows, marks, box drawing, and blocks for small charts.
const CODE = "°±·×–—‘’“”•…←↑→↓↳▲▶▼◀◆■□○●│─┌┐└┘├┤┬┴┼░▒▓█▁▂▃▄▅▆▇µ";
const WORDS = "°±·×–—‘’“”•…−";
const FONTS = [
  { out: "overlay.font", url: `${OPENMONO}/fonts/OpenMono/ttf/OpenMono-SemiCondensedMedium.ttf`, sha: "2ee57ae8ffd2fcef216222e812d9d9f36e5a8a46efdd6e66fe6e248ee99cfc16", extra: CODE },
  { out: "label.font", url: `${BARLOW}/BarlowSemiCondensed-Medium.ttf`, sha: "4998b693a190b76f2b11315844345a8546c1e2e6a320905507a9eed04edf8b48", extra: WORDS },
  { out: "strong.font", url: `${BARLOW}/BarlowSemiCondensed-SemiBold.ttf`, sha: "bd299f4bc5b44d30be8d42e9bad3a5df7d66af1cd55d0ed72a8b8916360a1424", extra: WORDS },
  { out: "bold.font", url: `${BARLOW}/BarlowSemiCondensed-Bold.ttf`, sha: "5bd6757e459a110da81b44532f0f43058e2dab2401688abca84f2fdbde193cbb", extra: WORDS },
];
const LICENSES = [
  { out: "OFL.txt", url: `${OPENMONO}/OFL.txt`, sha: "1cd7104eb5b154ededc31554380a42d73aff422da1be1e726e3317581b6b4962" },
  { out: "OFL-Barlow.txt", url: `${BARLOW}/OFL.txt`, sha: "186d750eb496a4c17a76385f82be6aea2ac1cf2de074a811d63786cf374ea73f" },
];

async function download({ url, sha }: { url: string; sha: string }): Promise<Buffer> {
  const response = await fetch(url);
  if (!response.ok) fail(`${url}: HTTP ${response.status}`);
  const data = Buffer.from(await response.arrayBuffer());
  const got = createHash("sha256").update(data).digest("hex");
  if (got !== sha) fail(`${url} is not the pinned file: sha256 ${got}, not ${sha}`);
  return data;
}

/** The font as `sausage cook` makes it. */
function cook(ttf: Buffer, out: string, extra: string): Buffer {
  const game = mkdtempSync(join(tmpdir(), "dev-font-"));
  try {
    mkdirSync(join(game, "assets"));
    writeFileSync(join(game, "assets/font.ttf"), ttf);
    writeFileSync(join(game, `assets/${out}.toml`), `font = "font.ttf"\npx_per_em = 32\ncharset = "ascii"\nextra_chars = "${extra}"\n`);
    writeFileSync(join(game, "sausage.toml"), `[project]\nname = "overlay"\n[engine]\npath = "${ROOT.replaceAll("\\", "/")}"\n`);
    run([join(ROOT, "build", program("sausage")), "cook"], { cwd: game });
    const cooked = join(game, ".sausage/assets");
    const made = readdirSync(cooked).map((f) => readFileSync(join(cooked, f))).filter((d) => d.toString("latin1", 0, 4) === "SAT1");
    if (made.length !== 1) fail(`expected one cooked font, found ${made.length}`);
    return made[0];
  } finally {
    rmSync(game, { recursive: true, force: true });
  }
}

const [fonts, licenses] = await Promise.all([Promise.all(FONTS.map(download)), Promise.all(LICENSES.map(download))]);
mkdirSync(OUT, { recursive: true });
LICENSES.forEach((l, i) => writeFileSync(join(OUT, l.out), licenses[i]));
FONTS.forEach((f, i) => {
  const data = cook(fonts[i], f.out, f.extra);
  writeFileSync(join(OUT, f.out), data);
  console.log(`made ${join(OUT, f.out)} (${data.length} bytes)`);
});
