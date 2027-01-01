import { expect, test } from "bun:test";
import { optionalPacks } from "./packs";

test("optional downloads are lazy, report each chunk and release completed and cancelled tickets", async () => {
  const original = globalThis.fetch;
  const page = new AbortController();
  const signals: AbortSignal[] = [];
  const streams: ReadableStreamDefaultController<Uint8Array>[] = [];
  globalThis.fetch = (async (_url, init) => {
    signals.push(init!.signal!);
    return new Response(new ReadableStream({ start(c) { streams.push(c); } }), {
      headers: signals.length === 1 ? { "Content-Length": "3" } : {},
    });
  }) as typeof fetch;
  try {
    const memory = new Uint8Array(128);
    const api = optionalPacks(new URL("https://example.org/game/"), [
      { id: "a", url: "a.patty" }, { id: "b", url: "b.patty", bytes: 2 },
    ], page.signal, { text: () => "a\nb", bytes: (at, n) => memory.subarray(at, at + n) });
    expect(signals.length).toBe(0);
    const ticket = api.sausage_web_pack_fetch(0, 3, 0);
    const poll = () => api.sausage_web_pack_poll(ticket, 0, 4, 32, 96);
    streams[0].enqueue(Uint8Array.of(1, 2));
    streams[1].enqueue(Uint8Array.of(4));
    await Bun.sleep(0);
    expect(poll()).toBe(0);
    expect([...new Uint32Array(memory.buffer, 0, 4)]).toEqual([2, 3, 1, 2]);
    streams[0].enqueue(Uint8Array.of(3));
    streams[1].enqueue(Uint8Array.of(5));
    streams[0].close();
    streams[1].close();
    await Bun.sleep(0);
    expect(poll()).toBe(1);
    api.sausage_web_pack_take(ticket, 0, 16, 3);
    api.sausage_web_pack_take(ticket, 1, 19, 2);
    expect([...memory.slice(16, 21)]).toEqual([1, 2, 3, 4, 5]);
    expect(poll()).toBe(0);
    const pending = api.sausage_web_pack_fetch(0, 3, 0);
    api.sausage_web_pack_cancel(pending);
    expect(signals[2].aborted && signals[3].aborted).toBe(true);
    const failed = api.sausage_web_pack_fetch(0, 3, 0);
    streams[4].error(Error("offline"));
    await Bun.sleep(0);
    expect(api.sausage_web_pack_poll(failed, 0, 4, 32, 96)).toBeGreaterThan(2);
    expect(signals[5].aborted).toBe(true);
    api.sausage_web_pack_fetch(0, 3, 0);
    page.abort();
    expect(signals[6].aborted).toBe(true);
  } finally {
    globalThis.fetch = original;
  }
});
