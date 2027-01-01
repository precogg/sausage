/** Which jobs of ci.yml a change starts (ADR 0111). Run with `bun test ./tools/ci_plan.test.ts`. */
import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { type Change, NATIVE, planOf, shardsOf } from "./lib/ci_plan";
import { memberOf, members, reachedBy, withTests } from "./lib/reach";
import { ROOT } from "./lib/run";

const plan = (changed: string[], more: Partial<Change> = {}) => {
  const reached = more.event === "all" ? members : reachedBy(changed, () => {});
  return planOf({ event: "pull", changed, reached, tested: withTests(reached), newBlood: false, ...more });
};
const packagesOf = (shards: { packages: string }[]) => shards.flatMap((s) => s.packages.split(" "));

test("documents alone start nothing, and with one other file they do", () => {
  expect(plan(["docs/UPGRADE.md", "README.md"]).jobs).toEqual([]);
  expect(plan(["docs/a.md"], { event: "main" }).jobs).toEqual([]);
  for (const other of ["skills/sausage/SKILL.md", "site/main.js", "VERSION", "compat/checks.toml", ".github/x.yml", "who/knows"]) expect(plan(["docs/a.md", other]).jobs).toContain("checks");
});

test("every package with a test is in one part, and no part is empty", () => {
  const tested = withTests(members);
  for (let n = 0; n <= tested.length; n++) {
    const some = tested.slice(0, n);
    const shards = shardsOf(some);
    expect(packagesOf(shards).sort()).toEqual([...some].sort());
    expect(shards.length).toBeLessThanOrEqual(Math.min(6, n));
  }
  expect(shardsOf(tested)).toHaveLength(6);
  expect(shardsOf(tested)[0].packages).toBe("examples/render_proof");
  expect(plan([], { event: "all" }).jobs).toEqual(["checks", "test", "release-container", "windows", "macos"]);
});

test("each file starts what looks at it", () => {
  const site = plan(["games/ragball/assets/look/neon.look.toml"]);
  expect([site.site, site.ragball, site.guides, site.jobs]).toEqual([true, true, true, ["checks"]]);
  expect(plan(["skills/sausage/SKILL.md"])).toMatchObject({ guides: true, ragball: false, shards: [], jobs: ["checks"] });
  expect(plan(["tools/check_adrs.ts"])).toMatchObject({ tools: true, ragball: false, shards: [], jobs: ["checks"] });
  expect(plan([".github/workflows/release.yml"])).toMatchObject({ tools: true, jobs: ["checks"] });
  expect(plan(["packages/look/src/a.blood"]).jobs).toEqual(["checks", "test"]);
});

test("Windows and macOS only for what they do differently", () => {
  expect(plan(["packages/core/src/a.blood"]).jobs).not.toContain("macos");
  const jolt = plan(["packages/jolt/csrc/a.cpp"]);
  expect(jolt.jobs).toEqual(["checks", "test", "windows", "macos"]);
  expect(jolt.native.packages.split(" ")).toContain("packages/jolt");
  expect(jolt.native).toMatchObject({ installers: false, tools: false });
  expect(plan(["packages/host/src/a.blood"]).native.packages).toContain("packages/runner");
  expect(plan(["packages/voice_native/csrc/opus_shim.c"]).native.voice).toBe(true);
  expect(plan(["packages/openxr/csrc/openxr_shim.c"]).jobs).toEqual(["checks", "windows", "macos"]);
  expect(plan(["tools/install/install.ps1"]).native).toEqual({ packages: "", voice: false, installers: true, tools: false });
  expect(plan(["package.lock"]).native).toEqual({ packages: NATIVE.join(" "), voice: true, installers: true, tools: true });
  expect(plan(["tools/lib/verify.ts"])).toMatchObject({ shards: [], native: { packages: NATIVE.join(" ") } });
});

test("another image is tried before main has it, and again there", () => {
  expect(plan(["tools/ci/Dockerfile"]).jobs).toEqual(["image-check"]);
  expect(plan(["tools/ci/Dockerfile"], { event: "main" }).jobs).toEqual(["checks", "images", "smoke"]);
  expect(plan(["workspace.blood"], { newBlood: true }).jobs).toEqual(["image-check", "windows", "macos"]);
  expect(plan(["workspace.blood"]).jobs).toEqual(["checks", "test", "windows", "macos"]);
  expect(plan(["tools/release/Dockerfile"]).jobs).toEqual(["checks", "release-container"]);
  expect(plan(["packages/jolt/csrc/a.cpp"], { event: "main" }).jobs).toEqual(["checks", "test", "images", "windows", "macos"]);
});

test("ci.yml has each job that a plan can name, and ci-ok waits for all of them but the Mac", () => {
  const { jobs } = Bun.YAML.parse(readFileSync(join(ROOT, ".github/workflows/ci.yml"), "utf8")) as { jobs: Record<string, { needs?: string[]; if?: string }> };
  const named = ["checks", "test", "images", "smoke", "image-check", "release-container", "windows", "macos"];
  expect(Object.keys(jobs).sort()).toEqual(["plan", "ci-ok", ...named].sort());
  expect([...jobs["ci-ok"].needs!].sort()).toEqual(["plan", ...named.filter((job) => job !== "macos")].sort());
  for (const name of named) expect(jobs[name].if).toContain(`'${name}'`);
});

test("the packages to test elsewhere are there, and have tests", () => {
  for (const path of NATIVE) expect(memberOf(`${path}/x`)).toBe(path);
  for (const path of NATIVE) {
    const change = planOf({ event: "pull", changed: [`${path}/src/a.blood`], reached: [path], tested: [path], newBlood: false });
    expect(change.jobs).toEqual(expect.arrayContaining(["windows", "macos"]));
    expect(change.native.packages.split(" ")).toContain(path);
  }
  expect(withTests(NATIVE)).toEqual(NATIVE);
});

test("changes in named workspace dependencies reach the renderer proof", () => {
  const reached = reachedBy(["third_party/bgpu/pkg/bgpu-vk/package.blood"]);
  for (const member of ["packages/gpu_bgpu", "examples/render_proof"]) expect(reached).toContain(member);
  expect(reached).not.toContain("packages/world");
});
