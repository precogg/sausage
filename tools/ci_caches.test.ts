import { expect, test } from "bun:test";
import { type Cache, owner, superseded } from "./ci_caches";

const MAIN = "refs/heads/main";
const cache = (id: number, key: string, hour: number, ref = MAIN): Cache =>
  ({ id, key, ref, createdAt: `2026-12-28T0${hour}:00:00.1234567Z`, sizeInBytes: 1 });

test("the newest cache of each part stays, whatever the order", () => {
  const caches = [
    cache(1, "release-tests-0.0.25-0of6-aa", 1), cache(2, "release-tests-0.0.25-0of6-bb", 3), cache(3, "release-tests-0.0.25-0of6-cc", 2),
    cache(4, "release-tests-0.0.25-1of6-aa", 1),
  ];
  expect(superseded(caches, MAIN, "release-tests-0.0.25-").map((c) => c.id).sort()).toEqual([1, 3]);
});

test("other branches and other keys are left alone", () => {
  const caches = [
    cache(1, "mac-blood-0-10-1", 1), cache(2, "mac-blood-0-11-1", 2),
    cache(3, "mac-blood-0-9-1", 0, "refs/heads/mac/x"), cache(4, "mac-deps-aa", 0), cache(5, "mac-deps-bb", 1),
  ];
  expect(superseded(caches, MAIN, "mac-blood-").map((c) => c.id)).toEqual([1]);
});

test("main and tags belong to nobody who can be finished", () => {
  expect(owner(MAIN)).toBeUndefined();
  expect(owner("refs/tags/v0.1.0")).toBeUndefined();
  expect(owner("refs/heads/mac/ci")).toEqual({ branch: "mac/ci" });
  expect(owner("refs/pull/5/merge")).toEqual({ pull: "5" });
});
