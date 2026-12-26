// Run with Bun. Each recipe runs in its own Blender session via Baku.
// Stage outside the watched tree so the game sees only complete exports.
import { existsSync, mkdirSync, mkdtempSync, readFileSync, renameSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = resolve(import.meta.dir, "..");
const models = join(root, "assets/models");
const recipes = {
  ball: ["ball"],
  kit: ["home", "away", "board", "fluted", "metro", "polar", "pad", "charge", "jetpack", "border", "flags", "awning"],
  stand: ["pavilion"],
  grove: ["elm", "ash"],
  night: ["arcade", "tower"],
  winter: ["lodge", "pine"],
};
const args = Bun.argv.slice(2);
const review = args.includes("--review");
const select = args.filter(a => a !== "--review");
if (select.some(name => !Object.hasOwn(recipes, name))) {
  throw new Error(`Usage: bun tools/make_models.ts [--review] [${Object.keys(recipes).join("|")} ...]`);
}

// Baku writes one packed view per attribute. Blender's tangent calculation
// sometimes gives -0 for 0, enough to trigger a redundant hot reload.
function canonicalize(bytes: Buffer) {
  const end = 20 + bytes.readUInt32LE(12);
  const gltf = JSON.parse(bytes.toString("utf8", 20, end));
  for (const accessor of gltf.accessors) {
    if (accessor.componentType !== 5126) continue;
    const view = gltf.bufferViews[accessor.bufferView];
    const start = end + 8 + (view.byteOffset ?? 0);
    for (let i = start; i < start + view.byteLength; i += 4) {
      if (bytes.readUInt32LE(i) === 0x80000000) bytes.writeUInt32LE(0, i);
    }
  }
}

mkdirSync(models, { recursive: true });
for (const name of (select.length ? select : Object.keys(recipes)) as (keyof typeof recipes)[]) {
  const out = join(root, "build", name);
  mkdirSync(out, { recursive: true });
  const assets = mkdtempSync(join(out, "glb-"));
  const session = ["ba", "--session", `ragball-${name}-${process.pid}`];
  const run = (args: string[]) => Bun.spawnSync([...session, ...args], {
    cwd: root, stdout: "inherit", stderr: "inherit",
  }).exitCode;
  try {
    const status = run(["script", `tools/models/${name}.ts`, "--root", root,
      "--params", JSON.stringify({ out, assets, review })]);
    if (status) throw new Error(`Baku failed to export ${name} (exit ${status})`);
    for (const mesh of recipes[name]) {
      const file = mesh + ".glb";
      const staged = join(assets, file);
      const dest = join(models, file);
      const bytes = readFileSync(staged);
      canonicalize(bytes);
      if (existsSync(dest) && readFileSync(dest).equals(bytes)) continue;
      writeFileSync(staged, bytes);
      renameSync(staged, dest);
      console.log("Updated", dest);
    }
  } finally {
    const closed = run(["session.shutdown"]);
    rmSync(assets, { recursive: true, force: true });
    if (closed) process.exitCode = closed;
  }
}
