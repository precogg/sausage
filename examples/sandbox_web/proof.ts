// Only loaded by the loopback acceptance page.
import { start } from "/sausage.js";
import { inputs } from "../../packages/web_host/web/input";

const canvas = document.querySelector("canvas")!;
const token = new URLSearchParams(location.search).get("proof")!;
canvas.style.width = "1280px";
canvas.style.height = "720px";
const report = (data: object) => fetch("/" + token, { method: "POST", body: JSON.stringify(data) });
let run,
  stage = "open";
const fail = (error: Error) => report({ stage, error: String(error), stack: error.stack, stats: run?.stats() });
const trap = Error("first import failure");
const caught = Promise.withResolvers<void>();
window.addEventListener("error", (e) => {
  if (e.error === trap) {
    e.preventDefault();
    caught.resolve();
  } else fail(e.error ?? Error(e.message));
});
window.addEventListener("unhandledrejection", (e) => fail(e.reason));
const check = (ok: boolean, message: string) => {
  if (!ok) throw Error(message);
};
const probe = (field: number) => run.program.sausage_probe(run.handle, field);
async function until(label: string, ready: () => boolean) {
  stage = label;
  for (let i = 0; i < 300; i++) {
    await new Promise(requestAnimationFrame);
    check(!run.stats().lastLog, run.stats().lastLog);
    if (ready()) return;
  }
  throw Error(label + " timed out");
}
function pixels(blue = false) {
  const c = document.createElement("canvas");
  c.width = 160;
  c.height = 90;
  const ctx = c.getContext("2d")!;
  ctx.drawImage(canvas, 0, 0, 160, 90);
  const bytes = ctx.getImageData(0, 0, 160, 90).data;
  let red = 0,
    green = 0,
    cyan = 0;
  for (let i = 0; i < bytes.length; i += 4) {
    const [r, g, b] = bytes.subarray(i, i + 3);
    if (r > 80 && r > g * 1.3 && r > b * 1.3) red++;
    if (b > 80 && b > r * 1.5 && b > g * 1.1) cyan++;
    if (g > 40 && g > r * 1.2) green++;
  }
  check(
    (blue ? cyan : red) > 20 && green > 200,
    "Missing cube or floor " + JSON.stringify({ red, green, center: [...ctx.getImageData(80, 45, 1, 1).data] }),
  );
  return { red, green, cyan };
}
function press(key: string) {
  for (const type of ["keydown", "keyup"])
    window.dispatchEvent(new KeyboardEvent(type, { code: "Key" + key.toUpperCase(), key }));
}
function invalid(device: GPUDevice) {
  device.createBuffer({ label: "sausage proof", size: 4, usage: 0 }).destroy();
}
async function reject(key: string) {
  // Put a real validation error inside the next pipeline's scope. Pop immediately
  // so the old draw is outside the scope, but hold delivery for two more frames.
  const device = run.host.device;
  const pop = device.popErrorScope.bind(device);
  const create = device.createRenderPipeline.bind(device);
  device.createRenderPipeline = (desc: GPURenderPipelineDescriptor) => {
    device.createRenderPipeline = create;
    return create({ ...desc, vertex: { ...desc.vertex, entryPoint: "missing_proof_vertex" } });
  };
  const gate = Promise.withResolvers<void>();
  let refused = false;
  device.popErrorScope = async () => {
    device.popErrorScope = pop;
    const error = await pop();
    refused = error instanceof GPUValidationError;
    await gate.promise;
    return error;
  };
  const samples = probe(3),
    before = probe(0);
  press(key);
  await until(key + " pending", () => probe(1) !== 0 && run.stats().pending > 0 && probe(0) >= before + 3);
  pixels();
  gate.resolve();
  await until(key + " rejected", () => probe(1) === 0);
  check(refused && probe(2) === 2 && probe(3) === samples, "failed rollback " + [refused, probe(2), probe(3), samples]);
  return { samples, ...pixels() };
}
function testInput() {
  const controller = new AbortController();
  const words = new Uint32Array(1537);
  const input = inputs(canvas, controller.signal, () => words);
  try {
    for (const [type, buttons] of [
      ["pointerdown", 1],
      ["pointermove", 3],
      ["pointermove", 2],
      ["pointermove", 6],
      ["pointerup", 0],
    ] as const)
      canvas.dispatchEvent(new PointerEvent(type, { buttons, isPrimary: true, pointerType: "mouse" }));
    check(!canvas.dispatchEvent(new Event("contextmenu", { cancelable: true })), "context menu");
    window.dispatchEvent(new KeyboardEvent("keydown", { key: "!", code: "Digit1", shiftKey: true }));
    const n = input.sausage_web_input(0, words.length);
    const changes = [];
    let key = 0,
      text = 0;
    for (let i = 1; i <= 6 * n; i += 6) {
      if (words[i] === 5) changes.push(words[i + 1] * (words[i + 2] ? 1 : -1));
      if (words[i] === 2) key = words[i + 3];
      if (words[i] === 3) text = words[i + 2];
    }
    check(changes.join() === "1,4,-1,2,-6", "mouse chord " + changes);
    check(key === 49 && text === 33, "shifted digit");
  } finally {
    controller.abort();
  }
}
function pipelines() {
  return run.host.things.filter((x: unknown) => x instanceof GPURenderPipeline).length;
}
function teardown(pagehide: boolean) {
  const { host } = run;
  const close = host.close.bind(host);
  let remaining: unknown[] = [];
  let calls = 0;
  host.close = () => {
    calls++;
    remaining = host.things.filter(Boolean);
    close();
  };
  if (pagehide) window.dispatchEvent(new Event("pagehide"));
  else run.stop();
  check(calls === 1, "missing close");
  run.stop();
  const after = host.things.filter(Boolean).length;
  check(
    remaining.length === 2 && remaining.includes(host.adapter) && remaining.includes(host.device),
    "handles after sausage_stop: " + remaining.map((x: any) => x.constructor.name),
  );
  check(calls === 1 && !after && !host.tickets.size, "host cleanup");
  check(run.stats().traps.bgpu_web_read_buffer === 0, "readback during shutdown");
  return { beforeClose: remaining.length, afterClose: after };
}
async function testTrap() {
  stage = "frame trap";
  run = await start();
  // Throw from the stats import while the game box is leased. Re-entering
  // sausage_stop in this state would trap and mask the original exception.
  run.host.text = () => {
    throw trap;
  };
  await caught.promise;
  check(!run.host.epoch && !run.host.things.filter(Boolean).length, "trap cleanup");
  await run.host.device.lost;
}
function verify() {
  const s = window.sausage.stats();
  check(
    s.loaded > 0 &&
      s.memory > 0 &&
      s.peak >= s.memory &&
      s.peak <= 512_000_000 &&
      s.adapter &&
      s.completed > 0 &&
      s.submitted >= s.completed &&
      s.frame_ms >= 0,
    "stats",
  );
  check(Object.keys(s.traps).length === 6 && Object.values(s.traps).every((x) => x === 0), "suspension");
  check(probe(4) === 1 && !s.lastLog, "entropy or synchronous failure");
  return s;
}
// Use an actual staging buffer and hold just the promise delivered to the bridge.
function delayedCapture() {
  const host = run.host, env = host.imports(), original = GPUBuffer.prototype.mapAsync;
  const texture = host.keep(host.device.createTexture({ size: [1, 1], format: "rgba8unorm", usage: GPUTextureUsage.COPY_SRC }));
  const gate = Promise.withResolvers<void>();
  GPUBuffer.prototype.mapAsync = function (...args) {
    return Promise.all([original.apply(this, args), gate.promise]).then(() => undefined);
  };
  try {
    check(env.bgpu_web_capture_begin(texture, 3, 42n, 1, 1, 256) === 1, "capture submission");
    check(env.bgpu_web_capture_state(3, 41n) === 3, "stale capture generation");
  } finally {
    GPUBuffer.prototype.mapAsync = original;
    host.drop(texture);
  }
  return { env, gate, host };
}

async function proof() {
  testInput();
  run = await start();
  const names = WebAssembly.Module.imports(run.module).map((x) => x.name);
  for (const name of ["adapter", "device", "wait", "wait_for_idle", "next_frame"])
    check(!names.includes("bgpu_web_" + name), "suspending import " + name);
  check(names.includes("bgpu_web_read_buffer"), "missing readback stub");
  await until("first draw", () => probe(0) > 4);
  check(names.includes("bgpu_web_capture_copy"), "missing async copy import");
  const releaseMap = Promise.withResolvers<void>();
  const originalMap = GPUBuffer.prototype.mapAsync;
  GPUBuffer.prototype.mapAsync = async function (...args) {
    await originalMap.apply(this, args);
    await releaseMap.promise;
  };
  const frame = probe(0);
  run.program.sausage_snapshot(run.handle);
  await until("capture pending across frames", () => probe(15) === 2 && probe(0) >= frame + 3);
  run.program.memory.grow(1);
  GPUBuffer.prototype.mapAsync = originalMap;
  releaseMap.resolve();
  await until("odd-width PNG saved", () => probe(15) >= 4);
  check(probe(15) === 4 && run.stats().reads.completed > 0, "capture or PNG mismatch");
  const refused = delayedCapture();
  refused.gate.reject(Error("mapping refused"));
  await until("map rejection", () => refused.env.bgpu_web_capture_state(3, 42n) === 10);
  refused.env.bgpu_web_capture_cancel(3, 42n);
  const cancelled = delayedCapture();
  cancelled.env.bgpu_web_capture_cancel(3, 42n);
  check(cancelled.host.captures.size === 1, "retiring buffer lost");
  cancelled.gate.resolve();
  await until("cancelled map retired", () => !cancelled.host.captures.size);
  const visible = pixels(),
    handles = pipelines();
  const beforeTick = probe(0);
  run.program.sausage_tick(run.handle, performance.now());
  check(probe(0) === beforeTick, "tick drew");
  canvas.style.height = "0px";
  await until("zero area", () => true);
  check(probe(0) === beforeTick, "zero area drew");
  canvas.style.height = "720px";
  const gpu = await (await fetch("/gpu/" + token)).text();
  check(gpu.includes("NVIDIA"), "no NVIDIA process: " + gpu);
  await until("submit", () => true);
  const first = verify();
  check(first.submitted > first.completed, "no outstanding work");
  canvas.style.width = "960px";
  canvas.style.height = "540px";
  run.program.sausage_frame(run.handle, performance.now());
  check(canvas.width === Math.round(960 * devicePixelRatio) && run.stats().submitted > first.submitted, "resize");
  const resized = pixels();
  press("f");
  await until("field", () => probe(1) === 0 && probe(2) !== 0);
  check(probe(2) === 1 && probe(13) > 0, "field " + [probe(2), probe(13)]);
  await until("post effect", () => probe(14) === 1);
  const field = { pendings: probe(13), ...pixels(true) };
  press("f");
  await until("no post effect", () => probe(14) === 0);
  pixels();
  const surface = await reject("r");
  const material = await reject("m");
  const quality = await reject("q");
  check(run.stats().error_count === 0, "unexpected GPU error");
  invalid(run.host.device);
  await until("late error", () => run.stats().error_count > 0);
  const late = verify();
  check(late.error_count === 1 && late.errors[0].code === "gpu.uncaptured", "late error missing");
  pixels();
  press("q");
  await until("quality switch", () => probe(2) === 1);
  check(probe(3) === 1, "quality did not change");
  pixels();
  press("m");
  await until("material switch", () => probe(2) === 1 && probe(1) === 0);
  const changed = pixels(true);
  press("q");
  await until("outstanding work", () => probe(1) === 2 && run.stats().pending > 0);
  const stats = verify();
  check(stats.submitted > stats.completed && stats.error_count === 1, "not stopping in flight");
  const obsolete = delayedCapture();
  obsolete.env.bgpu_web_capture_cancel(3, 42n);
  const firstClose = teardown(true);
  await run.host.submitted;
  await run.host.device.lost;
  check(!run.host.batches.size && !run.host.retired.length, "GPU retirement");
  canvas.style.width = "1280px";
  canvas.style.height = "720px";
  run = await start();
  await until("restart", () => probe(0) > 4);
  obsolete.gate.resolve();
  await Promise.resolve();
  check(!obsolete.host.captures.size && !run.host.captures.size, "old capture survived device replacement");
  const restart = verify();
  const after = pipelines();
  check(handles > 0 && after === handles && !restart.error_count, "restart pipelines " + handles + " vs " + after);
  pixels();
  const secondClose = teardown(false);
  await run.host.device.lost;
  await testTrap();
  await report({
    ok: true,
    gpu,
    changed,
    visible,
    resized,
    field,
    surface,
    material,
    quality,
    random: true,
    cleanFailure: true,
    pipelines: [handles, after],
    handles: [firstClose, secondClose],
    trapPreserved: true,
    stats,
    restart,
  });
}
proof().catch(fail);
