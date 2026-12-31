import { createAudioHost } from "../../packages/audio_baudio_web/web/bridge";

function assert(condition: unknown, message: string) {
  if (!condition) throw Error(message);
}
async function prove() {
  const [binary, reference] = await Promise.all(
    ["audio.wasm", "native.pcm"].map(async (name) => (await fetch(name)).arrayBuffer()),
  );
  const expected = new Float32Array(reference);
  const actual = new Float32Array(expected.length);
  let offset = 0;
  let steadyFrames = 0;
  const audio = createAudioHost((pcm) => {
    if (offset === actual.length) {
      assert(pcm.every(Number.isFinite), "non-finite steady output");
      steadyFrames += pcm.length / 2;
      return;
    }
    actual.set(pcm, offset);
    offset += pcm.length;
  });
  const module = await WebAssembly.compile(binary);
  const memory = (): WebAssembly.Memory => program.memory;
  const program = (await WebAssembly.instantiate(module, { env: audio.imports(memory) }))
    .exports as {
    memory: WebAssembly.Memory;
    __wasm_call_ctors(): void;
    sausage_start(): bigint;
    sausage_frame(id: bigint, step: number): bigint;
    sausage_stop(id: bigint): void;
  };
  assert(
    !crossOriginIsolated && program.memory.buffer instanceof ArrayBuffer,
    "requires isolated memory",
  );
  program.__wasm_call_ctors();
  const id = program.sausage_start();
  assert(id !== 0n, "open failed");
  async function until(done: () => boolean) {
    const start = performance.now();
    while (!done()) {
      if (audio.stats().error || performance.now() - start > 8000)
        throw Error(JSON.stringify(audio.stats()));
      await new Promise((resolve) => setTimeout(resolve, 4));
    }
  }
  const frames = 2304;
  for (let i = 0; i < 45; i++) {
    if (i === 2) {
      await audio.suspend();
      assert(audio.stats().state === "suspended", "suspend");
    }
    assert(program.sausage_frame(id, i) === BigInt((i + 1) * frames), "mixer frame " + i);
    assert(audio.stats().queued === frames, "bad queue credit");
    if (i === 0) {
      assert(audio.stats().state === "locked", "early playback");
      document.title = "SausageAudioReady";
      await fetch("gesture");
      await until(() => audio.stats().state === "running");
    }
    if (i === 2) {
      await new Promise((resolve) => setTimeout(resolve, 80));
      assert(audio.stats().queued === frames, "lost frames while suspended");
      await audio.resume();
      assert(audio.stats().state === "running", "resume");
    }
    await until(() => audio.stats().queued === 0);
    assert(offset === (i + 1) * frames * 2, "worklet frame count " + i);
  }
  await until(() => audio.stats().underruns > 0);
  // The comparisons above deliberately drain each block. Now refill a
  // continuously playing loop at video cadence, including partial credits.
  let partial = 0;
  let frame = offset / 2;
  // Wait for the first consumption report after the deliberate starvation.
  frame = Number(program.sausage_frame(id, 45));
  await until(() => audio.stats().queued < frames);
  const before = audio.stats().underruns;
  for (let i = 0; i < 32; i++) {
    const next = Number(program.sausage_frame(id, 45));
    assert(
      next >= frame && next - frame <= frames && audio.stats().queued === frames,
      "invalid refill",
    );
    if (next > frame && next - frame < frames) partial++;
    frame = next;
    await new Promise(requestAnimationFrame);
  }
  const stats = audio.stats();
  assert(stats.underruns === before, "underrun during continuous playback");
  assert(partial > 0 && steadyFrames > frames, "no steady playback");
  assert(!stats.overruns && !stats.error, JSON.stringify(stats));
  program.sausage_stop(id);
  await until(() => audio.stats().state === "closed" && !audio.stats().connected);
  await audio.close();

  function compare(first: number, end: number) {
    let sum = 0,
      power = 0;
    const begin = first * frames * 2,
      limit = end * frames * 2;
    for (let i = begin; i < limit; i++) {
      sum += (actual[i] - expected[i]) ** 2;
      power += expected[i] ** 2;
    }
    const rms = Math.sqrt(sum / (limit - begin));
    assert(power > 0 && rms <= 0.01, "RMS " + first + " " + rms);
    return rms;
  }
  const rms = {
    resident: compare(0, 1),
    ogg: compare(1, 43),
    recovered: compare(2, 3),
    pcm: compare(43, 44),
    paused: compare(44, 45),
  };
  return {
    ok: true,
    rms,
    frames: offset / 2,
    steadyFrames,
    partial,
    steadyUnderruns: stats.underruns - before,
    stats,
    closed: audio.stats().state,
  };
}

const result = await prove().catch((e) => ({ ok: false, error: String(e), stack: e.stack }));
await fetch(location.search.slice(1), { method: "POST", body: JSON.stringify(result) });
