import { cpSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";

const source = import.meta.dir;
const output = resolve(process.argv[2] ?? join(source, "../build/site"));
const version = readFileSync(join(source, "../VERSION"), "utf8").trim();
const examples = [
  "look/neon.look.toml",
  "look/frost.look.toml",
  "look/meadow.look.toml",
  "sfx/ooh.synth.toml",
];
const files = Object.fromEntries(examples.map(path => [
  path.split("/").at(-1)!,
  readFileSync(join(source, "../games/ragball/assets", path), "utf8").trimEnd(),
]));

const tabs = Object.keys(files).map((name, index) =>
  `<button type="button" role="tab" aria-selected="${index === 0}" data-f="${name}">${name}</button>`,
).join("");
const tape = JSON.parse(readFileSync(join(source, "tape.json"), "utf8"));
const embeddedData = Object.entries({ "tape-data": tape, files }).map(([id, data]) =>
  `<script type="application/json" id="${id}">${JSON.stringify(data).replaceAll("<", "\\u003c")}</script>`,
).join("\n");

const html = readFileSync(join(source, "src/index.html"), "utf8")
  .replace(/\{\{heading:([A-Z0-9 ]+)\}\}/g, (_, title: string) => {
    const name = title.toLowerCase().replaceAll(" ", "-");
    const svg = readFileSync(join(source, "src/art", `${name}.svg`), "utf8").trim();
    const label = /^\d+$/.test(title) ? "" : `<span class="vh">${title[0]}${title.slice(1).toLowerCase()}</span>`;
    return svg + label;
  })
  .replaceAll("{{version}}", version)
  .replace("{{tabs}}", tabs)
  .replace("</body>", `${embeddedData}\n</body>`);

mkdirSync(output, { recursive: true });
for (const path of ["audio", "fonts", "img", "video", "main.js", "style.css"]) {
  cpSync(join(source, path), join(output, path), { recursive: true });
}
writeFileSync(join(output, "index.html"), html);
