/**
 * Run one part of the workspace's tests with the pinned Blood CLI.
 *
 *     bun tools/test_shard.ts INDEX COUNT [--list]    INDEX starts at zero
 *
 * A package's tests stay together. Most of the time goes into compiling, and tests that are dealt out one by one make every part
 * compile nearly the whole workspace.
 *
 * TEST_DB is a folder for Blood's database instead of its own, so that CI can keep what was compiled.
 */
import { parseArgs } from "node:util";
import { ROOT, fail } from "./lib/run";

/**
 * Seconds of processor time to compile and run a package's tests from nothing, on the machine of 2026-12-27. They only balance
 * the parts: a wrong number makes one part slower and skips nothing. What is not here counts as OTHER.
 */
export const COST: Record<string, number> = {
  render_proof: 400, nav_shapes: 176, nav: 153, cli: 124, cook: 117, sandbox_human: 114, runner: 108, netcode: 105, dev_proof: 81,
  sandbox_ragdoll: 77, voice: 71, nav_bake: 59, sdl3: 50, assets: 44, scene: 43, sandbox_netcode: 42, edit: 41, human: 39, content: 38, steam: 33,
};
export const OTHER = 16;

const packageOf = (test: string) => test.slice(0, test.indexOf("."));

/** The tests of each part. The costliest package goes first, each to the part that has the least so far. */
export function parts(names: string[], count: number): string[][] {
  const packages = Map.groupBy([...names].sort(), packageOf);
  const all = Array.from({ length: count }, () => ({ cost: 0, tests: [] as string[] }));
  const cost = (name: string) => COST[name] ?? OTHER;
  for (const [name, tests] of [...packages].sort(([a], [b]) => cost(b) - cost(a) || (a < b ? -1 : 1))) {
    const least = all.reduce((a, b) => (b.cost < a.cost ? b : a));
    least.cost += cost(name);
    least.tests.push(...tests);
  }
  return all.map((p) => p.tests);
}

if (import.meta.main) {
  const { positionals: [indexArg, countArg, ...extra], values } = parseArgs({
    allowPositionals: true,
    options: { list: { type: "boolean" } },
  });
  const [index, count] = [Number(indexArg), Number(countArg)];
  if (!Number.isSafeInteger(index) || !Number.isSafeInteger(count) || index < 0 || index >= count || extra.length) {
    fail("usage: bun tools/test_shard.ts INDEX COUNT [--list] (INDEX starts at zero)", 2);
  }
  const db = process.env.TEST_DB ? ["--db", process.env.TEST_DB] : [];
  const plan = Bun.spawnSync(["blood", ...db, "--json", "test", "--list"], { cwd: ROOT, stderr: "inherit" });
  if (plan.exitCode !== 0) fail(plan.stdout.toString(), plan.exitCode || 1);
  const { choices } = JSON.parse(plan.stdout.toString()) as { choices: { name: string }[] };
  // The tests of a package that we only depend on are for its own repository.
  const theirs = new Set([...(await Bun.file(`${ROOT}/package.lock`).text()).matchAll(/^\s*name: "([^"]+)"/gm)].map((m) => m[1]));
  const names = choices.map(({ name }) => name).filter((name) => !theirs.has(packageOf(name)));
  if (new Set(names).size !== names.length) fail("Blood listed duplicate test names; exact-name sharding would run them more than once");
  const selected = parts(names, count)[index];
  if (!selected.length) fail(`shard ${index + 1}/${count} has no tests`);

  console.error(`Shard ${index + 1}/${count}: ${selected.length} of ${names.length} tests, of ${[...new Set(selected.map(packageOf))].join(" ")}`);
  // Not `run`, which would repeat all those names when a test fails.
  const result = Bun.spawnSync(["blood", ...db, ...(values.list ? ["--json"] : []), "test", "--exact", "--all-reaching",
    ...(values.list ? ["--list"] : ["--slowest", "10"]), ...selected.flatMap((name) => ["-k", name])],
    { cwd: ROOT, stdio: ["inherit", "inherit", "inherit"] });
  if (result.exitCode !== 0) fail(`tests failed in shard ${index + 1}/${count}`, result.exitCode || 1);
}
