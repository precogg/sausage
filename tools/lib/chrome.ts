/** A headless Chrome of its own, with its own profile, driven over the DevTools protocol. It never touches the browser of whoever uses the machine. */
import { spawn } from "node:child_process";
import { existsSync, mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { homedir, tmpdir } from "node:os";
import { join } from "node:path";

/** `CHROME`, or the newest Chrome for Testing that Playwright has fetched. Undefined where there is none. */
export function findChrome(): string | undefined {
  if (process.env.CHROME) return process.env.CHROME;
  const cache = join(homedir(), ".cache/ms-playwright");
  if (!existsSync(cache)) return undefined;
  const all = readdirSync(cache).filter((x) => /^chromium-\d+$/.test(x));
  all.sort((a, b) => Number(b.split("-")[1]) - Number(a.split("-")[1]));
  return all.map((x) => join(cache, x, "chrome-linux64/chrome")).find((x) => existsSync(x));
}

const FLAGS = [
  "--headless=new",
  "--remote-debugging-port=0",
  "--no-first-run",
  "--no-default-browser-check",
  "--disable-background-networking",
  "--mute-audio",
  "--enable-unsafe-webgpu",
  "--ignore-gpu-blocklist",
  "--enable-features=Vulkan",
];
// A headless Chrome on a real driver draws, but what one reads back of a WebGPU canvas is empty. Its own software driver has the pixels, and
// needs half a second for a large frame.
const FAST = ["--use-angle=vulkan", "--disable-vulkan-surface"];
const PIXELS = ["--use-webgpu-adapter=swiftshader", "--use-vulkan=swiftshader", "--use-angle=swiftshader"];

type Json = Record<string, unknown>;

export class Page {
  #next = 0;
  #calls = new Map<number, { method: string; resolve: (x: any) => void; reject: (e: Error) => void }>();
  #waits: { method: string; resolve: (x: any) => void }[] = [];
  /** What the page said on its console, and what it threw. */
  readonly said: string[] = [];

  private constructor(
    readonly socket: WebSocket,
    readonly session: string,
  ) {}

  static async open(socket: WebSocket, session: string): Promise<Page> {
    const page = new Page(socket, session);
    socket.addEventListener("message", (event) => page.#hear(JSON.parse(String(event.data))));
    socket.addEventListener("close", () => page.#calls.forEach((c) => c.reject(Error("the browser is gone"))));
    await Promise.all([page.send("Page.enable"), page.send("Runtime.enable")]);
    return page;
  }

  #hear(m: any) {
    if (m.sessionId !== this.session) return;
    if (m.id !== undefined) {
      const call = this.#calls.get(m.id);
      this.#calls.delete(m.id);
      if (m.error) call?.reject(Error(`${call.method}: ${m.error.message}`));
      else call?.resolve(m.result);
      return;
    }
    if (m.method === "Runtime.consoleAPICalled") this.said.push(m.params.args.map((a: any) => a.value ?? a.description ?? "").join(" "));
    if (m.method === "Runtime.exceptionThrown") this.said.push(m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text);
    this.#waits = this.#waits.filter((w) => w.method !== m.method || (w.resolve(m.params), false));
  }

  send(method: string, params: Json = {}): Promise<any> {
    const id = ++this.#next;
    const { promise, resolve, reject } = Promise.withResolvers<any>();
    this.#calls.set(id, { method, resolve, reject });
    this.socket.send(JSON.stringify({ id, method, params, sessionId: this.session }));
    return promise;
  }

  next(method: string): Promise<any> {
    return new Promise((resolve) => this.#waits.push({ method, resolve }));
  }

  /** The value of an expression in the page; a promise is waited for. */
  async run<T = any>(expression: string): Promise<T> {
    const r = await this.send("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true });
    if (r.exceptionDetails) throw Error(r.exceptionDetails.exception?.description ?? r.exceptionDetails.text);
    return r.result.value;
  }

  /** Closes the tab. */
  async close(): Promise<void> {
    await this.send("Page.close");
  }
}

export type Chrome = { open(): Promise<Page>; close(): Promise<void> };

/** Always `close` it: it has processes and a folder. `pixels`: what it draws can be read, and it is slow. */
export async function startChrome(path: string, pixels = false): Promise<Chrome> {
  const profile = mkdtempSync(join(tmpdir(), "sausage-chrome-"));
  const child = spawn(path, [...FLAGS, ...(pixels ? PIXELS : FAST), "--user-data-dir=" + profile, "about:blank"], { detached: true, stdio: ["ignore", "ignore", "pipe"] });
  let logs = "";
  child.stderr.on("data", (chunk) => (logs = (logs + chunk).slice(-4000)));
  const gone = new Promise<void>((resolve) => child.once("exit", () => resolve()));
  let socket: WebSocket | undefined;
  // Also when whoever runs this loses patience.
  const end = () => {
    try {
      process.kill(-child.pid!, "SIGKILL");
    } catch {
      /* It went by itself. */
    }
    rmSync(profile, { force: true, recursive: true, maxRetries: 5, retryDelay: 100 });
  };
  const stop = () => {
    end();
    process.exit(1);
  };
  process.on("exit", end).on("SIGTERM", stop).on("SIGINT", stop);
  const close = async () => {
    process.off("exit", end).off("SIGTERM", stop).off("SIGINT", stop);
    socket?.close();
    if (child.pid && child.exitCode === null && child.signalCode === null) {
      try {
        process.kill(-child.pid, "SIGKILL");
      } catch {
        /* It went by itself. */
      }
      await gone;
    }
    rmSync(profile, { force: true, recursive: true, maxRetries: 5, retryDelay: 100 });
  };
  try {
    const file = join(profile, "DevToolsActivePort");
    for (let i = 0; !existsSync(file) || readFileSync(file, "utf8").split("\n").length < 2; i++) {
      if (i > 300 || child.exitCode !== null) throw Error("Chrome did not start: " + logs);
      await Bun.sleep(50);
    }
    const [port, at] = readFileSync(file, "utf8").split("\n");
    socket = new WebSocket(`ws://127.0.0.1:${port}${at}`);
    await new Promise((resolve, reject) => {
      socket!.addEventListener("open", resolve);
      socket!.addEventListener("error", () => reject(Error("Chrome takes no connection: " + logs)));
    });
  } catch (e) {
    await close();
    throw e;
  }
  let id = 1_000_000;
  const call = (method: string, params: Json) =>
    new Promise<any>((resolve, reject) => {
      const mine = ++id;
      const hear = (event: MessageEvent) => {
        const m = JSON.parse(String(event.data));
        if (m.id !== mine || m.sessionId) return;
        socket!.removeEventListener("message", hear);
        if (m.error) reject(Error(`${method}: ${m.error.message}`));
        else resolve(m.result);
      };
      socket!.addEventListener("message", hear);
      socket!.send(JSON.stringify({ id: mine, method, params }));
    });
  return {
    async open() {
      const { targetId } = await call("Target.createTarget", { url: "about:blank" });
      const { sessionId } = await call("Target.attachToTarget", { targetId, flatten: true });
      return Page.open(socket!, sessionId);
    },
    close,
  };
}
