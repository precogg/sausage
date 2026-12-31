/** Optional packs that the game asks for while it runs. The game checks them: this only brings the bytes. */
export type Pack = { id: string; url: string; bytes?: number };
type Memory = { bytes(at: number, n: number): Uint8Array; text(at: number, n: number): string };
type Fetching = {
  controller: AbortController;
  progress: Uint32Array; // decoded bytes received and expected for each file
  done?: Uint8Array[];
  error?: string;
};

export function optionalPacks(base: URL, packs: Pack[], signal: AbortSignal, memory: Memory) {
  const requests = new Map<number, Fetching>();
  let tickets = 0;
  function cancel(ticket: number) {
    requests.get(ticket)?.controller.abort();
    requests.delete(ticket);
  }
  signal.addEventListener("abort", () => {
    for (const ticket of requests.keys()) cancel(ticket);
  }, { once: true });

  async function bring(id: string, cache: RequestCache, request: Fetching, offset: number) {
    const pack = packs.find((p) => p.id === id);
    if (!pack) throw Error("The manifest names no optional pack " + id);
    const { progress, controller } = request;
    const response = await fetch(new URL(pack.url, base), { signal: controller.signal, cache });
    if (!response.ok || !response.body) throw Error(response.url + " HTTP " + response.status);
    // Fetch decodes compressed bodies. Their wire length is not a count of pack bytes.
    const length = response.headers.has("Content-Encoding") ? 0 : Number(response.headers.get("Content-Length"));
    const expected = length || pack.bytes || 0;
    if (Number.isSafeInteger(expected) && expected > 0 && expected <= 0xffffffff) progress[offset + 1] = expected;
    const reader = response.body.getReader();
    const chunks: Uint8Array[] = [];
    let size = 0;
    try {
      for (;;) {
        const { value, done } = await reader.read();
        if (done) break;
        size += value.length;
        if (size > 0xffffffff) throw Error("Pack exceeds the WASM address space: " + id);
        chunks.push(value);
        progress[offset] = size;
      }
    } finally {
      reader.releaseLock();
    }
    progress[offset + 1] = size;
    if (chunks.length === 1) return chunks[0];
    const data = new Uint8Array(size);
    let at = 0;
    for (const chunk of chunks) {
      data.set(chunk, at);
      at += chunk.length;
    }
    return data;
  }
  return {
    sausage_web_pack_cancel: cancel,
    sausage_web_pack_fetch(at: number, n: number, fresh: number) {
      const ids = memory.text(at, n).split("\n");
      const request: Fetching = { controller: new AbortController(), progress: new Uint32Array(ids.length * 2) };
      const ticket = ++tickets;
      if (signal.aborted) return ticket;
      requests.set(ticket, request);
      Promise.all(ids.map((id, i) => bring(id, fresh ? "reload" : "default", request, i * 2))).then(
        (done) => { request.done = done; },
        (error) => {
          request.error = String(error);
          request.controller.abort();
        },
      );
      return ticket;
    },
    sausage_web_pack_poll(ticket: number, sizes: number, room: number, at: number, n: number) {
      const request = requests.get(ticket);
      if (!request) return 0;
      const { done, error, progress } = request;
      if (error !== undefined) {
        requests.delete(ticket);
        return new TextEncoder().encodeInto(error, memory.bytes(at, n)).written + 2;
      }
      const words = memory.bytes(sizes, room * 4);
      if (room === progress.length) words.set(new Uint8Array(progress.buffer));
      // Older WASM asks for final sizes only.
      else if (done) words.set(new Uint8Array(Uint32Array.from(done, (d) => d.length).buffer));
      return done ? 1 : 0;
    },
    sausage_web_pack_take(ticket: number, i: number, at: number, n: number) {
      const done = requests.get(ticket)?.done;
      if (!done) return;
      memory.bytes(at, n).set(done[i]);
      done[i] = new Uint8Array();
      if (i === done.length - 1) requests.delete(ticket);
    },
  };
}
