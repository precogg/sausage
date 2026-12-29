#!/usr/bin/env bun
/**
 * Copy the files that every game made by `sausage new` begins with from the template into examples/fireflies.
 *
 *     bun tools/spine_files.ts
 *
 * The example is a game of its own on the same spine. The list is in packages/cli/templates/spine.txt, and
 * packages/cli/src/spine_tests.blood fails when a file differs.
 */
import { copyFileSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ROOT } from "./lib/run";

const [from, to] = [join(ROOT, "packages/cli/templates/game"), join(ROOT, "examples/fireflies")];
for (const file of readFileSync(join(ROOT, "packages/cli/templates/spine.txt"), "utf8").split("\n").filter(Boolean)) {
  if (file.startsWith("assets/")) copyFileSync(join(from, file), join(to, file));
  else writeFileSync(join(to, file), readFileSync(join(from, file), "utf8").replaceAll("{{name}}", '"fireflies"'));
}
