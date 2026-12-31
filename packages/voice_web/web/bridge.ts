import { installMic } from "./worklet";

const MIC_KEEPS = 9600; // 200 ms at 48 kHz mono (matches voice.MIC_KEEPS)
const STATE_CLOSED = 0;
const STATE_OPEN = 1;
const STATE_LOST = 2;

const FAULT_NONE = 0;
const FAULT_NO_AUDIO = 1;
const FAULT_NO_DEVICE = 2;
const FAULT_BAD_DEVICE = 3;
const FAULT_REFUSED = 4;

const encoder = new TextEncoder();

// One host per WASM instance. The memory accessor must see memory.grow().
export function createVoiceHost() {
  let disposed = false;
  let generation = 0;
  let state = STATE_CLOSED;
  let permission: "idle" | "prompt" | "granted" | "denied" | "unavailable" = "idle";
  let fault = FAULT_NONE;
  let activeDevice = 0;
  let muted = false;
  let sampleRate = 0;
  let error = "";

  // Bounded 200 ms mono f32 ring buffer at 48 kHz.
  const ring = new Float32Array(MIC_KEEPS);
  let read = 0;
  let queued = 0;
  let dropped = 0;
  let captured = 0;

  let stream: MediaStream | undefined;
  let context: AudioContext | undefined;
  let source: MediaStreamAudioSourceNode | undefined;
  let node: AudioWorkletNode | undefined;
  let sink: GainNode | undefined;

  let cachedDevices: { id: number; deviceId: string; name: string }[] = [];
  let refreshingDevices = false;

  function clearRing() {
    read = 0;
    queued = 0;
  }

  function pushSamples(samples: Float32Array) {
    if (muted || state !== STATE_OPEN) return;
    captured += samples.length;
    for (let i = 0; i < samples.length; i++) {
      if (queued === MIC_KEEPS) {
        read = (read + 1) % MIC_KEEPS;
        queued--;
        dropped++;
      }
      ring[(read + queued) % MIC_KEEPS] = samples[i];
      queued++;
    }
  }

  function refreshDevices() {
    if (disposed || refreshingDevices || !navigator.mediaDevices?.enumerateDevices) return;
    refreshingDevices = true;
    void navigator.mediaDevices
      .enumerateDevices()
      .then((list) => {
        const inputs = list.filter((d) => d.kind === "audioinput");
        cachedDevices = inputs.map((d, i) => ({
          id: i + 1,
          deviceId: d.deviceId,
          name: d.label || `Microphone ${i + 1}`,
        }));
      })
      .catch(() => {})
      .finally(() => {
        refreshingDevices = false;
      });
  }

  function teardownMedia() {
    if (node) {
      node.port.onmessage = null;
      node.port.close();
      node.disconnect();
      node = undefined;
    }
    if (source) {
      source.disconnect();
      source = undefined;
    }
    if (sink) {
      sink.disconnect();
      sink = undefined;
    }
    if (stream) {
      for (const t of stream.getTracks()) {
        t.onended = null;
        t.stop();
      }
      stream = undefined;
    }
    if (context) {
      const ctx = context;
      context = undefined;
      void ctx.close().catch(() => {});
    }
    sampleRate = 0;
  }

  async function startCapture(gen: number, device: number) {
    try {
      const deviceEntry = device > 0 ? cachedDevices.find((d) => d.id === device) : undefined;
      const audioConstraints: MediaTrackConstraints = {
        echoCancellation: true,
        noiseSuppression: true,
        autoGainControl: true,
        channelCount: 1,
        sampleRate: 48000,
      };
      if (deviceEntry?.deviceId) {
        audioConstraints.deviceId = { exact: deviceEntry.deviceId };
      }
      const media = await navigator.mediaDevices.getUserMedia({ audio: audioConstraints, video: false });
      if (disposed || gen !== generation) {
        for (const t of media.getTracks()) t.stop();
        return;
      }
      stream = media;
      permission = "granted";
      refreshDevices();

      const track = media.getAudioTracks()[0];
      if (!track) {
        teardownMedia();
        state = STATE_LOST;
        fault = FAULT_NO_DEVICE;
        error = "no audio track returned";
        return;
      }
      track.enabled = !muted;
      track.onended = () => {
        if (gen === generation && state === STATE_OPEN) {
          teardownMedia();
          clearRing();
          state = STATE_LOST;
          error = "microphone track ended";
        }
      };

      const ctx = new AudioContext({ sampleRate: 48000, latencyHint: "interactive" });
      context = ctx;
      sampleRate = ctx.sampleRate;
      const url = URL.createObjectURL(
        new Blob([`(${installMic.toString()})();`], { type: "text/javascript" }),
      );
      try {
        await ctx.audioWorklet.addModule(url);
      } finally {
        URL.revokeObjectURL(url);
      }
      if (disposed || gen !== generation) {
        teardownMedia();
        return;
      }

      const worklet = new AudioWorkletNode(ctx, "sausage-mic", {
        numberOfInputs: 1,
        numberOfOutputs: 1,
        channelCount: 1,
      });
      worklet.port.postMessage({ muted });
      worklet.port.onmessage = ({ data }: MessageEvent<Float32Array>) => {
        if (gen === generation && data instanceof Float32Array) {
          pushSamples(data);
        }
      };
      worklet.onprocessorerror = () => {
        if (gen === generation && state === STATE_OPEN) {
          teardownMedia();
          clearRing();
          state = STATE_LOST;
          error = "AudioWorklet capture processor failed";
        }
      };

      const src = ctx.createMediaStreamSource(media);
      // Connect through a zero-gain node so browsers keep pulling the worklet graph without playing local echo.
      const silent = ctx.createGain();
      silent.gain.value = 0;
      src.connect(worklet);
      worklet.connect(silent);
      silent.connect(ctx.destination);

      source = src;
      node = worklet;
      sink = silent;
      if (ctx.state !== "running") {
        await ctx.resume().catch(() => {});
      }
      error = "";
    } catch (e) {
      if (disposed || gen !== generation) return;
      teardownMedia();
      clearRing();
      state = STATE_LOST;
      const name = (e as { name?: string })?.name ?? "";
      if (name === "NotFoundError" || name === "DevicesNotFoundError") {
        fault = FAULT_NO_DEVICE;
        permission = "unavailable";
      } else {
        fault = FAULT_REFUSED;
        permission = "denied";
      }
      error = String(e);
    }
  }

  function stats() {
    return {
      state: state === STATE_OPEN ? "open" : state === STATE_LOST ? "lost" : "closed",
      permission,
      sample_rate: sampleRate,
      muted,
      queued,
      dropped,
      captured,
      error,
    };
  }

  function close() {
    disposed = true;
    generation++;
    state = STATE_CLOSED;
    clearRing();
    teardownMedia();
  }

  function imports(memory: () => WebAssembly.Memory) {
    return {
      sausage_voice_devices(at: number, cap: number) {
        refreshDevices();
        const json = JSON.stringify(cachedDevices.map((d) => ({ id: d.id, name: d.name })));
        const bytes = encoder.encode(json);
        if (bytes.length > cap) return 0;
        new Uint8Array(memory().buffer, at >>> 0, cap).set(bytes);
        return bytes.length;
      },
      sausage_voice_open(device: number) {
        if (disposed) {
          fault = FAULT_NO_AUDIO;
          return 0;
        }
        if (!navigator.mediaDevices?.getUserMedia) {
          fault = FAULT_NO_AUDIO;
          permission = "unavailable";
          error = "navigator.mediaDevices.getUserMedia unavailable (needs HTTPS or localhost)";
          return 0;
        }
        if (device > 0 && cachedDevices.length > 0 && !cachedDevices.some((d) => d.id === device)) {
          fault = FAULT_BAD_DEVICE;
          return 0;
        }
        if (state === STATE_OPEN && activeDevice === device) {
          return 1;
        }
        generation++;
        teardownMedia();
        clearRing();
        activeDevice = device;
        muted = false;
        fault = FAULT_NONE;
        error = "";
        state = STATE_OPEN;
        permission = "prompt";
        void startCapture(generation, device);
        return 1;
      },
      sausage_voice_close(id: number) {
        if (id !== 1) return;
        generation++;
        state = STATE_CLOSED;
        clearRing();
        teardownMedia();
      },
      sausage_voice_mute(id: number, flag: number) {
        if (id !== 1) return;
        muted = flag !== 0;
        if (muted) clearRing();
        if (stream) {
          for (const t of stream.getAudioTracks()) t.enabled = !muted;
        }
        node?.port.postMessage({ muted });
      },
      sausage_voice_drain(id: number, at: number, len: number) {
        if (id !== 1 || state !== STATE_OPEN || muted || queued === 0 || len === 0) return 0;
        const n = Math.min(len, queued);
        const out = new Float32Array(memory().buffer, at >>> 0, n);
        for (let i = 0; i < n; i++) {
          out[i] = ring[read];
          read = (read + 1) % MIC_KEEPS;
        }
        queued -= n;
        return n;
      },
      sausage_voice_status(id: number, at: number) {
        const words = new Uint32Array(memory().buffer, at >>> 0, 4);
        if (id !== 1) {
          words.set([STATE_CLOSED, 0, 0, 0]);
          return;
        }
        words.set([state, muted ? 1 : 0, dropped >>> 0, Math.floor(dropped / 0x100000000) >>> 0]);
      },
      sausage_voice_fault() {
        return fault;
      },
      sausage_voice_inspect(at: number, cap: number) {
        const bytes = encoder.encode(JSON.stringify(stats()));
        if (bytes.length > cap) return 0;
        new Uint8Array(memory().buffer, at >>> 0, cap).set(bytes);
        return bytes.length;
      },
    };
  }

  return { imports, stats, close };
}
