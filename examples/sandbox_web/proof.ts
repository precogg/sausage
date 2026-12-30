// Only loaded by the loopback acceptance page.
import { start } from "/sausage.js";

const canvas = document.querySelector("canvas")!;
const token = new URLSearchParams(location.search).get("proof")!;
canvas.style.width = "1280px";
canvas.style.height = "720px";
const report = (data: object) => fetch("/" + token, { method: "POST", body: JSON.stringify(data) });
let run,
  stage = "open";
const fail = (error: Error) => report({ stage, error: String(error), stack: error.stack, stats: run?.stats() });
window.addEventListener("error", (e) => fail(e.error ?? Error(e.message)));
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
function live() {
  return run.host.things.filter(Boolean).length;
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
async function proof() {
  run = await start();
  await until("first draw", () => probe(0) > 4);
  const visible = pixels(),
    handles = live();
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
  window.dispatchEvent(new Event("pagehide"));
  check(!live() && !run.host.tickets.size, "pagehide did not close");
  run.stop();
  check(!live() && !run.host.tickets.size, "leaked handles");
  await run.host.submitted;
  await run.host.device.lost;
  check(!run.host.batches.size && !run.host.retired.length, "GPU retirement");
  canvas.style.width = "1280px";
  canvas.style.height = "720px";
  run = await start();
  await until("restart", () => probe(0) > 4);
  const restart = verify();
  const after = live();
  check(after === handles && !restart.error_count, "restart handles " + handles + " vs " + after);
  pixels();
  run.stop();
  check(!live() && !run.host.tickets.size, "leak on restart");
  await report({
    ok: true,
    gpu,
    changed,
    visible,
    resized,
    surface,
    material,
    quality,
    random: true,
    cleanFailure: true,
    handles: [handles, 0, after, 0],
    stats,
    restart,
  });
}
proof().catch(fail);
