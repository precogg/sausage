import { expect, test } from "bun:test";
import { runInNewContext } from "node:vm";
import { installSink } from "./worklet";

test("worklet wraps stereo, drops overflow, retires credits and silences invalid or missing samples", () => {
  const reports: unknown[] = [];
  const port = {
    postMessage: (message: unknown) => reports.push(message),
    onmessage: (_message: { data: Float32Array }) => {},
  };
  // Load exactly the Blob source with an isolated processor global.
  const Processor = runInNewContext(
    `function registerProcessor(name, ctor) { processor = ctor; } (${installSink.toString()})(); processor`,
    {
      AudioWorkletProcessor: class {
        port = port;
      },
      processor: undefined,
    },
  );
  const sink = new Processor({ processorOptions: { capacity: 3 } });
  const write = (...pcm: number[]) => port.onmessage({ data: Float32Array.from(pcm) });
  const read = (frames: number) => {
    const channels = [new Float32Array(frames).fill(NaN), new Float32Array(frames).fill(NaN)];
    expect(sink.process([], [channels])).toBe(true);
    return channels.map((c) => [...c]);
  };
  write(1, -1, 2, -2);
  expect(read(1)).toEqual([[1], [-1]]);
  write(3, NaN, Infinity, -4, 5, -5);
  expect(read(4)).toEqual([
    [2, 3, 0, 0],
    [-2, 0, -4, 0],
  ]);
  expect(reports).toEqual([{ queued: 0, retired: 5, underruns: 1, overruns: 1 }]);
});
