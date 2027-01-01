import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { ROOT, capture } from "./lib/run";

/** `core.stable_hash` says why: Blood changed what this gives, and packs, cooked files, takes and saved states are kept (ADR 0089). */
test("nothing takes a hash of Blood's own that a new Blood may change", () => {
  const files = capture(["git", "ls-files", "--cached", "--others", "--exclude-standard", "*.blood"], ROOT)!.split(/\r?\n/).filter(Boolean);
  expect(files.length).toBeGreaterThan(500);
  const found = files.flatMap(f => readFileSync(join(ROOT, f), "utf8").split(/\r?\n/).flatMap((line, i) => (/std\.hash\.(wyhash|WyHash|wymix)\b/.test(line.replace(/\/\/.*$/, "")) ? [`${f}:${i + 1}: take core.stable_hash`] : [])));
  expect(found).toEqual([]);
});
