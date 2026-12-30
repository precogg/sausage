// ADR 0114. Run with bun test tools/bgpu_web.test.ts. No browser or GPU required.
import { expect, test } from "bun:test";
import { createStepHost } from "../third_party/bgpu/pkg/bgpu-hal/web/bgpu.js";

async function hostFixture() {
  const lost = Promise.withResolvers<{ message: string }>();
  const work = Promise.withResolvers<void>();
  const scopes: ReturnType<typeof Promise.withResolvers<Error | null>>[] = [];
  const destroyed: string[] = [];
  let uncaptured: (event: { error: Error }) => void;
  const stack: string[] = [];
  const device = {
    lost: lost.promise,
    queue: { submit() {}, onSubmittedWorkDone: () => work.promise },
    destroy() { destroyed.push("device"); },
    addEventListener(name: string, listener: typeof uncaptured) {
      expect(name).toBe("uncapturederror");
      uncaptured = listener;
    },
    pushErrorScope(kind: string) { expect(kind).toBe(stack.length ? "validation" : "internal"); stack.push(kind); },
    popErrorScope() {
      expect(stack.pop()).toBe(scopes.length % 2 ? "internal" : "validation");
      const scope = Promise.withResolvers<Error | null>();
      scopes.push(scope);
      return scope.promise;
    },
  };
  const adapter = {
    limits: { maxBindGroups: 4 }, features: new Set(["shader-f16"]), info: { description: "mock" },
    async requestDevice() { return device; },
  };
  const host = await createStepHost({ gpu: { async requestAdapter() { return adapter; } } });
  host.program = { memory: new WebAssembly.Memory({ initial: 1 }) };
  const env = host.imports();
  const put = (at: number, text: string) => new TextEncoder().encodeInto(text, host.bytes(at, 64)).written;
  const a = env.bgpu_web_ready_adapter(1, 0, put(0, "maxBindGroups"), 64, 1, 80, put(80, "shader-f16"), 144, 1, 160, 64);
  expect(new Float64Array(host.program.memory.buffer)[8]).toBe(4);
  expect(host.bytes(144, 1)[0]).toBe(1);
  expect(host.text(160, 4)).toBe("mock");
  const d = env.bgpu_web_ready_device(a, 0, put(0, '{"requiredFeatures":[]}'));
  expect(d).toBeGreaterThan(0);
  return { host, env, d, work, lost, destroyed, scopes, emit: (error: Error) => uncaptured({ error }) };
}

test("generation-tagged scopes cannot settle a reused slot or a closed instance", async () => {
  const { host, env, scopes, emit, lost } = await hostFixture();
  const begin = (raw: number) => { env.bgpu_web_validation_begin(); env.bgpu_web_validation_end(raw); };
  const status = (raw: number) => env.bgpu_web_validation_state(raw, 256, 128);
  begin(1);
  env.bgpu_web_validation_cancel(1);
  begin(65537);
  scopes[0].resolve(Error("stale"));
  scopes[1].resolve(null);
  await Promise.resolve();
  await Promise.resolve();
  expect(status(65537)).toBe(0);
  scopes[2].resolve(null);
  scopes[3].resolve(null);
  await Promise.resolve();
  await Promise.resolve();
  expect(status(65537)).toBe(1);
  begin(2);
  scopes[4].resolve(Error("bad layout"));
  scopes[5].resolve(null);
  await Promise.resolve();
  await Promise.resolve();
  emit(Error("late"));
  expect(status(2)).toBe(2);
  expect(host.text(256, 10)).toBe("bad layout");
  lost.resolve({ message: "reset" });
  await Promise.resolve();
  const length = env.bgpu_web_errors(0, 0);
  expect(env.bgpu_web_errors(512, length)).toBe(length);
  expect(JSON.parse(host.text(512, length)).map((x: { code: string }) => x.code)).toEqual(["gpu.uncaptured", "gpu.device_lost"]);
  expect(env.bgpu_web_errors(0, 0)).toBe(0);
  expect(env.bgpu_web_lost()).toBe(1);
  expect(status(2)).toBe(2);
  begin(3);
  host.close();
  scopes[6].reject(Error("obsolete"));
  scopes[7].resolve(null);
  await Promise.resolve();
  emit(Error("obsolete"));
  await Promise.resolve();
  expect(host.tickets.size).toBe(0);
  expect(env.bgpu_web_errors(0, 0)).toBe(0);
});

test("present, discard and resize return canvas handles without destroying canvas textures", async () => {
  const { host, env, destroyed } = await hostFixture();
  const surface = host.keep({ context: {
    getCurrentTexture: () => ({ destroy() { destroyed.push("canvas"); } }),
    unconfigure() {},
  } });
  for (let i = 0; i < 100; i++) {
    const frame = env.bgpu_web_frame(surface);
    expect(frame).toBe(surface + 1);
    if (i % 3 === 0) env.bgpu_web_unconfigure(surface);
    else if (i % 3 === 1) env.bgpu_web_drop(frame);
    // Otherwise simulate an error before present. The next acquire must recover the handle.
  }
  env.bgpu_web_unconfigure(surface);
  expect(host.things[surface + 1]).toBeNull();
  expect(destroyed).toEqual([]);
  host.close();
});

for (const reason of ["completion", "loss"]) {
  test("retirement captures objects before handle reuse until " + reason, async () => {
    const { host, env, d, work, lost, destroyed } = await hostFixture();
    env.bgpu_web_submit(d, 0, 0, env.bgpu_web_fence(), 1);
    const id = host.keep({ destroy() { destroyed.push("old"); } });
    env.bgpu_web_drop(id);
    expect(host.keep({ destroy() { destroyed.push("new"); } })).toBe(id);
    host.close();
    await Promise.resolve();
    expect(destroyed).toEqual([]);
    if (reason === "loss") lost.resolve({ message: "reset" });
    else work.resolve();
    await Promise.resolve();
    await Promise.resolve();
    expect(destroyed).toEqual(["old", "device"]);
    work.resolve();
    await Promise.resolve();
    expect(destroyed).toHaveLength(2);
  });
}

test("a clean validation result cannot hide an internal pipeline error", async () => {
  const { host, env, scopes } = await hostFixture();
  env.bgpu_web_validation_begin();
  env.bgpu_web_validation_end(7);
  expect(scopes).toHaveLength(2);
  scopes[0].resolve(null);
  await Promise.resolve();
  await Promise.resolve();
  expect(env.bgpu_web_validation_state(7, 256, 128)).toBe(0);
  scopes[1].resolve(Error("compiler failure"));
  await Promise.resolve();
  await Promise.resolve();
  expect(env.bgpu_web_validation_state(7, 256, 128)).toBe(2);
  expect(host.text(256, 16)).toBe("compiler failure");
  host.close();
});

test("undrained late errors are bounded and count overflow", async () => {
  const { host, env, emit } = await hostFixture();
  for (let i = 0; i < 80; i++) emit(Error("late"));
  expect(host.droppedErrors).toBe(16);
  const length = env.bgpu_web_errors(0, 32768);
  expect(JSON.parse(host.text(0, length))).toHaveLength(64);
  emit(Error("next"));
  expect(host.errors).toHaveLength(1);
  host.close();
});
