/** Optional packs that the game asks for while it runs. The game checks them: this only brings the bytes. */
export type Pack = { id: string; url: string };
type Memory = { bytes(at: number, n: number): Uint8Array; text(at: number, n: number): string };
type Fetching = { done?: Uint8Array[]; error?: string };

export function optionalPacks(base: URL, packs: Pack[], signal: AbortSignal, memory: Memory) {
  const requests = new Map<number, Fetching>();
  let tickets = 0;
  signal.addEventListener("abort", () => requests.clear(), { once: true });
  async function bring(id: string, cache: RequestCache) {
    const pack = packs.find((p) => p.id === id);
    if (!pack) throw Error("The manifest names no optional pack " + id);
    const response = await fetch(new URL(pack.url, base), { signal, cache });
    if (!response.ok) throw Error(response.url + " HTTP " + response.status);
    return new Uint8Array(await response.arrayBuffer());
  }
  return {
    sausage_web_pack_fetch(at: number, n: number, fresh: number) {
      const request: Fetching = {};
      const ticket = ++tickets;
      if (signal.aborted) return ticket;
      requests.set(ticket, request);
      const end = (how: Fetching) => {
        if (requests.get(ticket) === request) Object.assign(request, how);
      };
      Promise.all(
        memory
          .text(at, n)
          .split("\n")
          .map((id) => bring(id, fresh ? "reload" : "default")),
      ).then(
        (done) => end({ done }),
        (error) => end({ error: String(error) }),
      );
      return ticket;
    },
    sausage_web_pack_poll(ticket: number, sizes: number, room: number, at: number, n: number) {
      const { done, error } = requests.get(ticket) ?? {};
      if (error !== undefined) {
        requests.delete(ticket);
        return new TextEncoder().encodeInto(error, memory.bytes(at, n)).written + 2;
      }
      if (!done) return 0;
      memory.bytes(sizes, room * 4).set(new Uint8Array(Uint32Array.from(done, (d) => d.length).buffer));
      return 1;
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
