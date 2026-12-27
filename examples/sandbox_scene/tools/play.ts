/** What the proofs of this example share: a copy of it, a `sausage dev` that plays the copy with no window, and a list of checks. */
import { cpSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { inflateSync } from "node:zlib";
import { ROOT, program } from "../../../tools/lib/run";

const HERE = resolve(import.meta.dir, "..");
export const SAUSAGE = join(ROOT, "build", program("sausage"));

export type Json = any;
type Check = { ok: boolean; what: string; seen: unknown };
const checks: Check[] = [];
export const numbers: Record<string, number> = {};
export const pictures: Record<string, string> = {};
export function check(what: string, ok: boolean, seen: unknown = ""): void {
  checks.push({ ok, what, seen: ok && typeof seen === "string" && seen.length > 300 ? `${seen.slice(0, 300)}...` : seen });
  console.error(`${ok ? "ok  " : "FAIL"} ${what}${ok ? "" : `: ${typeof seen === "string" ? seen : JSON.stringify(seen)}`}`);
}
/** Runs a proof to its end, prints what came of it, and exits with 1 when a check failed. */
export async function prove(main: () => Promise<void>): Promise<never> {
  const from = performance.now();
  try {
    if (!existsSync(SAUSAGE)) throw new Error("build it first: blood build packages/cli -o build/sausage");
    await main();
  } catch (e) { check("the proof runs to its end", false, (e as Error).message); }
  numbers.seconds = Math.round((performance.now() - from) / 1000);
  const ok = checks.every((c) => c.ok);
  console.log(JSON.stringify({ ok, passed: checks.filter((c) => c.ok).length, failed: checks.filter((c) => !c.ok).length, numbers, pictures, checks }, null, 1));
  process.exit(ok ? 0 : 1);
}

export function replaced(text: string, from: string, to: string): string {
  if (!text.includes(from)) throw new Error(`nothing says ${from}`);
  return text.replace(from, to);
}

export type Picture = { w: number; h: number; step: number; bytes: Uint8Array };
/** A PNG with 8 bits to a color, as the engine writes them. */
export function png(path: string): Picture {
  const all = readFileSync(path);
  const [w, h, kind] = [all.readUInt32BE(16), all.readUInt32BE(20), all[25]];
  const parts: Buffer[] = [];
  for (let at = 8; at < all.length; at += all.readUInt32BE(at) + 12) if (all.toString("latin1", at + 4, at + 8) === "IDAT") parts.push(all.subarray(at + 8, at + 8 + all.readUInt32BE(at)));
  const [raw, step] = [inflateSync(Buffer.concat(parts)), kind === 6 ? 4 : 3];
  const bytes = new Uint8Array(w * h * step);
  for (let y = 0; y < h; y++) {
    const filter = raw[y * (w * step + 1)];
    for (let i = 0; i < w * step; i++) {
      const to = y * w * step + i;
      const left = i >= step ? bytes[to - step] : 0;
      const up = y > 0 ? bytes[to - w * step] : 0;
      const corner = i >= step && y > 0 ? bytes[to - w * step - step] : 0;
      const [a, b, c] = [Math.abs(up - corner), Math.abs(left - corner), Math.abs(left + up - 2 * corner)];
      const guess = [0, left, up, (left + up) >> 1, a <= b && a <= c ? left : b <= c ? up : corner][filter];
      bytes[to] = raw[y * (w * step + 1) + 1 + i] + guess;
    }
  }
  return { w, h, step, bytes };
}
/** The share of pixels in which a color differs by more than a little. */
export function differs(a: Picture, b: Picture): number {
  if (a.w !== b.w || a.h !== b.h) return 1;
  let n = 0;
  for (let i = 0; i < a.w * a.h; i++) if ([0, 1, 2].some((k) => Math.abs(a.bytes[i * a.step + k] - b.bytes[i * b.step + k]) > 6)) n++;
  return n / (a.w * a.h);
}

const lines = (path: string): string => readFileSync(path, "utf8").replaceAll("\r\n", "\n");

export type Ran = { code: number; out: string; err: string };
/** A copy of the example in `dir`, which is edited in its place. */
export class Copy {
  constructor(readonly dir: string) { this.fresh(); }
  /** The example's own files again, beside what was built of the last ones, so that a second run is quick. */
  fresh(): void {
    mkdirSync(this.dir, { recursive: true });
    for (const name of readdirSync(this.dir)) if (name !== ".sausage" && name !== ".blood") rmSync(join(this.dir, name), { recursive: true });
    for (const name of readdirSync(HERE)) {
      if (![".sausage", ".blood", "build", "tools", "smoke.png"].includes(name)) cpSync(join(HERE, name), join(this.dir, name), { recursive: true });
    }
    this.change("sausage.toml", (t) => t.replace('path = "../.."', `path = ${JSON.stringify(ROOT.replaceAll("\\", "/"))}`));
  }
  /** Where a file of assets/ is. */
  asset(name: string): string { return join(this.dir, "assets", name); }
  /** Its text with LF. Git may have made it CRLF on Windows. */
  read(name: string): string { return lines(this.asset(name)); }
  /** Changes a file that is not in assets/. */
  change(name: string, by: (text: string) => string): void {
    const path = join(this.dir, name);
    writeFileSync(path, by(lines(path)));
  }
  async sausage(...args: string[]): Promise<Ran> {
    const p = Bun.spawn([SAUSAGE, ...args], { cwd: this.dir, stdin: "ignore", stdout: "pipe", stderr: "pipe" });
    const [out, err] = await Promise.all([new Response(p.stdout).text(), new Response(p.stderr).text()]);
    return { code: await p.exited, out, err };
  }
  async must(...args: string[]): Promise<string> {
    const r = await this.sausage(...args);
    if (r.code !== 0) throw new Error(`sausage ${args.join(" ")} failed with ${r.code}: ${r.out}${r.err}`);
    return r.out;
  }
  /** What the running game answers to a request. */
  async ask(...words: string[]): Promise<Json> { return JSON.parse(await this.must("--json", "request", ...words)); }
}

/** The running game. */
export class Dev {
  private child;
  private events: Json[] = [];
  private wake: () => void = () => {};
  private closed = false;

  constructor(private copy: Copy) {
    this.child = Bun.spawn([SAUSAGE, "dev", "--headless", "--jsonl"], { cwd: copy.dir, stdin: "ignore", stdout: "pipe", stderr: "ignore" });
    void this.listen();
  }
  private async listen(): Promise<void> {
    const words = new TextDecoder();
    let left = "";
    for await (const chunk of this.child.stdout) {
      left += words.decode(chunk, { stream: true });
      const lines = left.split("\n");
      left = lines.pop()!;
      for (const l of lines) if (l.trim()) this.events.push(JSON.parse(l));
      this.wake();
    }
    this.closed = true;
    this.wake();
  }
  /** The next event of that name. Those before it are dropped. */
  async wait(name: string): Promise<Json> {
    const until = Date.now() + 120_000;
    const passed: string[] = [];
    for (;;) {
      while (this.events.length > 0) {
        const e = this.events.shift();
        if (e.event === name) return e;
        passed.push(JSON.stringify(e).slice(0, 600));
      }
      if (this.closed || Date.now() > until) throw new Error(`no '${name}', only: ${passed.join("\n")}`);
      await new Promise<void>((done) => { this.wake = done; setTimeout(done, 1000); });
    }
  }
  /** Saves files at once and waits until the game has them. */
  async give(files: Record<string, string>): Promise<Json> {
    const from = performance.now();
    for (const [name, text] of Object.entries(files)) writeFileSync(this.copy.asset(name), text);
    const e = await this.wait("assets");
    numbers.edit_ms = Math.max(numbers.edit_ms ?? 0, Math.round(performance.now() - from));
    return e;
  }
  /** The events so far count for nothing. */
  forget(): void { this.events = []; }
  /** Without a signal, as Windows has none. */
  async stop(): Promise<number> {
    await this.copy.sausage("dev", "--stop", "--force");
    return await this.child.exited;
  }
}
