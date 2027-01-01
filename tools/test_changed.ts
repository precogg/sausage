#!/usr/bin/env bun
/**
 * Test the packages that a change can reach, and no others.
 *
 *     bun tools/test_changed.ts                    since this branch left origin/main, with what is not committed
 *     bun tools/test_changed.ts --base HEAD        only what is not committed
 *     bun tools/test_changed.ts --list             say which packages, and test nothing
 *     bun tools/test_changed.ts --json             the same for a program: the changed files, and which packages have tests
 *     bun tools/test_changed.ts -- -k snapshot     the rest goes to `blood test`
 *
 * On a branch that someone else merges, this is enough. Whoever merges runs all of `blood test` once for a batch. See docs/decisions/0056-testing-what-changed.md.
 */
import { parseArgs } from "node:util";
import { changedSince, memberOf, members, reachedBy, withTests } from "./lib/reach";
import { ROOT, fail, run } from "./lib/run";

const { values, positionals } = parseArgs({
  options: { base: { type: "string", default: "origin/main" }, list: { type: "boolean" }, json: { type: "boolean" } },
  allowPositionals: true,
});
const changed = changedSince(values.base!) ?? fail(`there is no common commit with ${values.base}; name another with --base`, 2);
const reached = reachedBy(changed, values.json ? console.error : console.log);
const tested = withTests(reached);
if (values.json) {
  console.log(JSON.stringify({ changed, reached, tested }));
  process.exit(0);
}
console.log(`${changed.length} changed files reach ${reached.length} of ${members.length} packages${reached.length ? `: ${reached.join(" ")}` : ""}`);
if (changed.some((f) => /^(games|examples\/fireflies)\//.test(f) || memberOf(f))) console.log("Games are not among them: run `sausage test` in the game's folder.");
if (reached.length && !tested.length) console.log("None of them has a test.");
if (!values.list && tested.length) run(["blood", "test", ...(reached.length === members.length ? [] : reached), ...positionals], { cwd: ROOT });
