/**
 * `test` and `beforeAll` for what only Linux has, such as Mesa's lavapipe. Elsewhere such a file is left out: its tests are skipped, and so is
 * what comes before them, which Bun runs even for a file with no test left.
 */
import * as bun from "bun:test";

const HERE = process.platform === "linux";

export const test = bun.test.skipIf(!HERE);
export const beforeAll: typeof bun.beforeAll = (...args) => {
  if (HERE) bun.beforeAll(...args);
};
