import { installSink } from "./worklet";

// One host per WASM instance. The memory accessor must see memory.grow().
export function createAudioHost(capture?: (pcm: Float32Array) => void) {
  const listeners = new AbortController();
  const { signal } = listeners;
  let context: AudioContext | undefined;
  let node: AudioWorkletNode | undefined;
  let loading: Promise<void> | undefined;
  let moduleLoaded = false;
  let closing: Promise<void> | undefined;
  let pending: Float32Array | undefined;
  let capacity = 0,
    sent = 0,
    retired = 0,
    underruns = 0,
    overruns = 0;
  let paused = false;
  let error = "";

  function stats() {
    return {
      state: context?.state ?? (signal.aborted ? "closed" : "locked"),
      connected: !!node,
      sampleRate: context?.sampleRate ?? 0,
      queued: sent - retired,
      underruns,
      overruns,
      error,
    };
  }

  function send(block: Float32Array) {
    if (node) node.port.postMessage(block, [block.buffer]);
    else pending = block;
  }

  async function attach(ctx: AudioContext) {
    if (!moduleLoaded) {
      const url = URL.createObjectURL(
        new Blob([`(${installSink.toString()})();`], { type: "text/javascript" }),
      );
      try {
        await ctx.audioWorklet.addModule(url);
        moduleLoaded = true;
      } finally {
        URL.revokeObjectURL(url);
      }
    }
    if (signal.aborted || ctx !== context) return;
    const created = new AudioWorkletNode(ctx, "sausage-stereo", {
      numberOfInputs: 0,
      numberOfOutputs: 1,
      outputChannelCount: [2],
      processorOptions: { capacity, capture: !!capture },
    });
    created.onprocessorerror = () => {
      if (node === created) {
        created.port.onmessage = null;
        created.port.close();
        created.disconnect();
        node = undefined;
        loading = undefined;
        retired = sent;
        error = "AudioWorklet processor failed";
      }
    };
    created.port.onmessage = ({ data }) => {
      if (data instanceof Float32Array) capture?.(data);
      else ({ retired, underruns, overruns } = data);
    };
    node = created;
    if (ctx.state === "running") error = "";
    if (pending) {
      send(pending);
      pending = undefined;
    }
    created.connect(ctx.destination);
  }

  async function resume() {
    if (signal.aborted || !capacity) return;
    paused = false;
    if (!context) {
      // The browser resamples from this graph rate to the hardware rate.
      const created = new AudioContext({ sampleRate: 48000, latencyHint: "interactive" });
      if (created.sampleRate !== 48000) {
        error = `AudioContext sampleRate ${created.sampleRate} != 48000`;
        await created.close().catch(() => {});
        throw new Error(error);
      }
      context = created;
      moduleLoaded = false;
      context.onstatechange = () => {
        if (context?.state === "running" && node) error = "";
        else if (!document.hidden && !paused && context?.state !== "closed") unlock();
      };
    }
    // Request playback within the gesture, before waiting for module compilation.
    const running = context.resume();
    loading ??= attach(context).catch((e) => {
      loading = undefined;
      throw e;
    });
    await Promise.all([running, loading]);
    if (context?.state === "running" && node) error = "";
  }

  function unlock() {
    if (!paused && (context?.state !== "running" || !node))
      void resume().catch((e) => {
        if (!signal.aborted) error = String(e);
      });
  }

  async function suspend() {
    if (signal.aborted) return;
    paused = true;
    await context?.suspend();
  }

  function close() {
    if (closing) return closing;
    listeners.abort();
    pending = undefined;
    retired = sent;
    if (node) {
      node.port.onmessage = null;
      node.port.close();
      node.disconnect();
      node = undefined;
    }
    if (context) context.onstatechange = null;
    closing = context?.close() ?? Promise.resolve();
    return closing;
  }

  function imports(memory: () => WebAssembly.Memory) {
    return {
      sausage_audio_open(frames: number) {
        if (capacity || signal.aborted) return 0;
        capacity = frames;
        for (const type of ["pointerdown", "click", "keydown"])
          window.addEventListener(type, unlock, { capture: true, signal });
        document.addEventListener(
          "visibilitychange",
          () => {
            if (!document.hidden && context && !paused) unlock();
          },
          { signal },
        );
        return 1;
      },
      sausage_audio_stats(_id: number, at: number) {
        new Uint32Array(memory().buffer, at >>> 0, 4).set([
          sent - retired,
          underruns,
          overruns,
          Number(context?.state === "running" && !!node),
        ]);
      },
      sausage_audio_write(_id: number, at: number, length: number) {
        const block = new Float32Array(memory().buffer, at >>> 0, length).slice();
        sent += block.length / 2;
        send(block);
      },
      sausage_audio_close() {
        void close();
      },
    };
  }
  return { imports, stats, resume, suspend, close };
}
