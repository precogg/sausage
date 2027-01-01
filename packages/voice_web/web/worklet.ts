// Keep this function self-contained. The host serializes it into a Blob module.
declare class AudioWorkletProcessor {
  port: MessagePort;
}
declare const sampleRate: number;
declare function registerProcessor(name: string, processor: unknown): void;

export function installMic() {
  const TARGET_RATE = 48000;

  class MicCapture extends AudioWorkletProcessor {
    muted = false;
    phase = 0;
    prev = 0;

    constructor() {
      super();
      this.port.onmessage = ({ data }: MessageEvent<{ muted?: boolean }>) => {
        if (typeof data?.muted === "boolean") this.muted = data.muted;
      };
    }

    process(inputs: Float32Array[][]) {
      const channel = inputs[0]?.[0];
      if (!channel || !channel.length || this.muted) return true;

      if (sampleRate === TARGET_RATE) {
        const out = new Float32Array(channel.length);
        for (let i = 0; i < channel.length; i++) {
          const x = channel[i];
          out[i] = Number.isFinite(x) ? x : 0;
        }
        this.port.postMessage(out, [out.buffer]);
        return true;
      }

      // Linear resample from device sampleRate to 48000 Hz with phase continuity.
      const step = sampleRate / TARGET_RATE;
      const estimated = Math.ceil((channel.length - this.phase) / step) + 1;
      const buf = new Float32Array(Math.max(0, estimated));
      let written = 0;
      let pos = this.phase;
      while (pos < channel.length) {
        const i0 = Math.floor(pos);
        const frac = pos - i0;
        const s0 = i0 < 0 ? this.prev : Number.isFinite(channel[i0]) ? channel[i0] : 0;
        const i1 = i0 + 1;
        const s1 = i1 < channel.length ? (Number.isFinite(channel[i1]) ? channel[i1] : 0) : s0;
        buf[written++] = s0 + (s1 - s0) * frac;
        pos += step;
      }
      this.phase = pos - channel.length;
      const last = channel[channel.length - 1];
      this.prev = Number.isFinite(last) ? last : 0;
      if (written > 0) {
        const out = written === buf.length ? buf : buf.slice(0, written);
        this.port.postMessage(out, [out.buffer]);
      }
      return true;
    }
  }

  registerProcessor("sausage-mic", MicCapture);
}
