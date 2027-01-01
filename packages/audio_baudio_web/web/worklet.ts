// Keep this function self-contained. The host serializes it into a Blob module.
declare class AudioWorkletProcessor {
  port: MessagePort;
}
declare function registerProcessor(name: string, processor: unknown): void;

export function installSink() {
  class StereoSink extends AudioWorkletProcessor {
    ring: Float32Array;
    read = 0;
    queued = 0;
    retired = 0;
    underruns = 0;
    overruns = 0;
    capture: boolean;
    ticks = 0;

    constructor({
      processorOptions,
    }: {
      processorOptions: { capacity: number; capture: boolean };
    }) {
      super();
      this.ring = new Float32Array(processorOptions.capacity * 2);
      this.capture = processorOptions.capture;
      this.port.onmessage = ({ data }: MessageEvent<Float32Array>) => {
        const frames = data.length / 2;
        const count = Math.min(frames, this.ring.length / 2 - this.queued);
        let at = (this.read + 2 * this.queued) % this.ring.length;
        for (let i = 0; i < count * 2; i++) {
          this.ring[at] = Number.isFinite(data[i]) ? data[i] : 0;
          at = (at + 1) % this.ring.length;
        }
        this.queued += count;
        if (count < frames) {
          this.overruns++;
          this.retired += frames - count;
        }
      };
    }

    process(_: unknown, [[left, right]]: Float32Array[][]) {
      const n = Math.min(left.length, this.queued);
      for (let i = 0; i < n; i++) {
        left[i] = this.ring[this.read++];
        right[i] = this.ring[this.read++];
        if (this.read === this.ring.length) this.read = 0;
      }
      if (n < left.length) {
        left.fill(0, n);
        right.fill(0, n);
        this.underruns++;
      }
      this.queued -= n;
      this.retired += n;
      // Only the proof requests a copy of the samples actually sent to the output.
      if (this.capture && n) {
        const pcm = new Float32Array(2 * n);
        for (let i = 0; i < n; i++) {
          pcm[2 * i] = left[i];
          pcm[2 * i + 1] = right[i];
        }
        this.port.postMessage(pcm, [pcm.buffer]);
      }
      if (++this.ticks >= 4 || (n && !this.queued)) {
        this.ticks = 0;
        this.port.postMessage({
          retired: this.retired,
          queued: this.queued,
          underruns: this.underruns,
          overruns: this.overruns,
        });
      }
      return true;
    }
  }
  registerProcessor("sausage-stereo", StereoSink);
}
