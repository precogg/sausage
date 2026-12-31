import { resolve } from "node:path";
import { ROOT } from "./lib/run";

export async function buildRuntime() {
  const root = resolve(ROOT, "packages/web_host");
  const result = await Bun.build({
    entrypoints: [resolve(root, "web/index.ts")],
    target: "browser",
    format: "esm",
    minify: true,
    outdir: resolve(root, "dist"),
    naming: "sausage.js",
  });
  if (!result.success) throw new AggregateError(result.logs, "Web runtime build failed");
  return result.outputs[0].path;
}
if (import.meta.main) console.log(await buildRuntime());
