import { createStepHost } from "../../../third_party/bgpu/pkg/bgpu-hal/web/bgpu.js";
import { createAudioHost } from "../../audio_baudio_web/web/bridge";
import { createNetHost, createHiddenTickDriver } from "../../net_web/web/bridge";
import { createVoiceHost } from "../../voice_web/web/bridge";
import { inputs } from "./input";
import { optionalPacks, type Pack } from "./packs";
import { openStorage } from "./storage";

/** `optional` has packs that the game may ask for later. Without `game_id` nothing is saved. */
type Game = {
  game_id?: string;
  wasm: string;
  packs: Pack[];
  optional?: Pack[];
  rendezvous?: string;
  relay_only?: boolean;
};
export type StartOptions = {
  rendezvousUrl?: string;
  relay_only?: boolean;
  tickHz?: number;
  imports?: (memory: () => WebAssembly.Memory) => Record<string, WebAssembly.ImportValue>;
};
type Program = {
  memory: WebAssembly.Memory;
  __wasm_call_ctors?(): void;
  sausage_start(): bigint;
  sausage_frame(handle: bigint, now: number): void;
  sausage_tick(handle: bigint, now: number): void;
  sausage_stop(handle: bigint): void;
};
const encoder = new TextEncoder();
async function get(url: URL) {
  const response = await fetch(url);
  if (!response.ok) throw Error(url.href + " HTTP " + response.status);
  return response;
}

export async function start(
  canvas = document.querySelector("canvas")!,
  manifest = "game.json",
  options: StartOptions = {},
) {
  const base = new URL(manifest, location.href);
  const game: Game = await (await get(base)).json();
  const [module, packs] = await Promise.all([
    get(new URL(game.wasm, base)).then(async (r) => WebAssembly.compile(await r.arrayBuffer())),
    Promise.all(
      game.packs.map(async (p) => {
        const id = encoder.encode(p.id);
        if (!id.length || id.length > 255 || id.includes(0)) throw Error("Invalid pack id " + p.id);
        return { id, data: new Uint8Array(await (await get(new URL(p.url, base))).arrayBuffer()) };
      }),
    ),
  ]);
  // A canvas can begin hidden. A zero-sized surface cannot be configured.
  while (!canvas.clientWidth || !canvas.clientHeight) await new Promise(requestAnimationFrame);
  const host = await createStepHost();
  const storage = await openStorage(game.game_id);
  const audio = createAudioHost();
  const voice = createVoiceHost();
  const query = new URLSearchParams(location.search);
  const net = createNetHost({
    rendezvousUrl: options.rendezvousUrl ?? query.get("rendezvous") ?? game.rendezvous ?? "",
    relay_only: options.relay_only ?? game.relay_only ?? false,
  });
  const controller = new AbortController();
  const { signal } = controller;
  let program: Program,
    handle = 0n,
    raf = 0,
    stopHidden: (() => void) | undefined,
    completed = 0;
  let stats = {},
    lastLog = "";
  const traps = Object.fromEntries(
    ["adapter", "device", "read_buffer", "wait", "wait_for_idle", "next_frame"].map((x) => ["bgpu_web_" + x, 0]),
  );
  function shutdown(trapped: boolean) {
    if (signal.aborted) return;
    controller.abort();
    cancelAnimationFrame(raf);
    stopHidden?.();
    stopHidden = undefined;
    try {
      if (!trapped && handle) program.sausage_stop(handle);
    } finally {
      voice.close();
      void audio.close();
      net.close();
      storage.close();
      host.close();
    }
  }
  const stop = () => shutdown(false);
  function abort(error: unknown): never {
    // A failed export may still own a leased Blood box. Never re-enter it.
    try {
      shutdown(true);
    } catch (cleanup) {
      console.error(cleanup);
    }
    throw error;
  }
  try {
    canvas.dataset.rawHandle = "1";
    const words = (at: number, n: number) => new Uint32Array(program.memory.buffer, at >>> 0, n);
    const size = () => {
      const w = canvas.clientWidth,
        h = canvas.clientHeight;
      return [Math.round(w * devicePixelRatio), Math.round(h * devicePixelRatio), w, h];
    };
    const env = host.imports();
    // Generated UI effects take derivatives behind per-primitive flags. Dawn cannot infer
    // that those flags are flat across each quad. Keep the diagnostic on for game shaders.
    const shader = env.bgpu_web_shader;
    env.bgpu_web_shader = (device, label, l, at, n) => {
      const code = host.text(at, n);
      if (
        (code.includes("fn covered(") && code.includes("fn dress(")) ||
        (code.includes("fn edge_px_at(") && code.includes("fn plain("))
      ) {
        return host.keep(
          host.device.createShaderModule({
            label: host.text(label, l),
            code: code.replace(
              /^fn (covered|plain|screen_scale|edge_px_at|texel)\(/gm,
              "@diagnostic(off, derivative_uniformity)\n$&",
            ),
          }),
        );
      }
      return shader(device, label, l, at, n);
    };
    const submit = env.bgpu_web_submit;
    env.bgpu_web_submit = (...args) => {
      submit(...args);
      const serial = host.frame;
      host.submitted.then(() => {
        completed = Math.max(completed, serial);
      });
    };
    for (const name of Object.keys(traps))
      env[name] = () => {
        traps[name]++;
        throw Error("Suspending import " + name);
      };
    const info = host.adapter.info ?? {};
    const adapter =
      info.description || [info.vendor, info.architecture, info.device].filter(Boolean).join(" ") || "WebGPU";
    const memory = () => program.memory;
    Object.assign(
      env,
      inputs(canvas, signal, words, size),
      storage.imports(host),
      optionalPacks(base, game.optional ?? [], signal, host),
      audio.imports(memory),
      voice.imports(memory),
      net.imports(memory),
      options.imports ? options.imports(memory) : {},
      {
      sausage_web_now_ms: () => performance.now(),
      sausage_web_wall_ms: () => Date.now(),
      sausage_web_canvas_size(at: number, n: number) {
        words(at, n).set(size());
      },
      sausage_web_pack_count: () => packs.length,
      sausage_web_pack_info(i: number, at: number, n: number) {
        host.bytes(at, n).set(packs[i].id);
        return packs[i].data.length;
      },
      sausage_web_pack_copy(i: number, at: number, n: number) {
        if (n !== packs[i].data.length) throw Error("Pack length changed");
        host.bytes(at, n).set(packs[i].data);
        packs[i].data = new Uint8Array();
      },
      sausage_web_random(at: number, n: number) {
        for (let i = 0; i < n; i += 65536) crypto.getRandomValues(host.bytes(at + i, Math.min(65536, n - i)));
      },
      sausage_web_log(at: number, n: number) {
        lastLog = host.text(at, n);
        console.error(lastLog);
      },
      sausage_web_stats(at: number, n: number, name: number, room: number, json: number, len: number) {
        if (len) {
          stats = JSON.parse(host.text(json, len));
          return 0;
        }
        let pending = 0;
        for (const t of host.tickets.values()) if (!t.state) pending++;
        words(at, n).set([program.memory.buffer.byteLength, host.frame, completed, pending, host.droppedErrors]);
        return encoder.encodeInto(adapter, host.bytes(name, room)).written;
      },
    });
    const instance = await WebAssembly.instantiate(module, { env });
    host.program = program = instance.exports as unknown as Program;
    program.__wasm_call_ctors?.();
    handle = program.sausage_start();
    if (!handle) throw Error(lastLog || "sausage_start failed");
    const api = {
      stop,
      storage: storage.state,
      audio: audio.stats,
      voice: voice.stats,
      net: net.stats,
      stats: () => structuredClone({ ...stats, traps, lastLog }),
    };
    Object.assign(window, { sausage: api });
    window.addEventListener("pagehide", stop, { signal });
    function frame(now: number) {
      const [w, h] = size();
      if (w && h && !document.hidden) {
        try {
          program.sausage_frame(handle, now);
        } catch (error) {
          abort(error);
        }
      }
      if (!signal.aborted) raf = requestAnimationFrame(frame);
    }
    raf = requestAnimationFrame(frame);
    stopHidden = createHiddenTickDriver((now) => {
      try {
        program.sausage_tick(handle, now);
      } catch (error) {
        abort(error);
      }
    }, options.tickHz ?? 60);
    return { ...api, host, program, handle, module };
  } catch (error) {
    abort(error);
  }
}
