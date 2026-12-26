#!/usr/bin/env bun
/**
 * Looks for broken `.patty` packs that our reader handles badly (ADR 0099). It changes the whole packs of broken.ts in ways that know the
 * format, and examples/pack_finder opens, lists and reads each one, as a pack of the game and as one of a stranger:
 *
 *     bun packages/assets/vectors/find.ts [--seconds 60 | --tries N] [--seed S]
 *     bun packages/assets/vectors/find.ts --seed S --try N          that one again
 *
 * The same seed makes the same packs, in the same order. A finding is
 *
 * - a trap, or no answer for 5 seconds;
 * - more memory than MOST_MEMORY says;
 * - bytes that the whole pack does not have, or a pack that passes as the whole one and is another;
 * - a read past the end of the file, or a refusal that is not a whole diagnostic: see examples/pack_finder/src/main.blood.
 *
 * What it does not see: a pack that should be refused and is not, when all that is read from it is right. Those are for broken.txt.
 *
 * Of each kind of finding the first one is made as small as it gets. Its pack goes to build/pack_finder.found/, and this prints a line for broken.txt.
 *
 * To keep a finding: mend the reader, put that line at the end of broken.txt with the right verdict for VERDICT (ADR 0099 and the head of
 * patty_broken_v1.txt have them) and a few words on what is wrong, then `bun packages/assets/vectors/broken.ts` and
 * `blood test packages/assets -k "each broken pack"`. A reader that still traps ends that test.
 */
import { mkdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { parseArgs } from "node:util";
import { Random } from "../../../tools/lib/random";
import { ROOT, fail, program, run } from "../../../tools/lib/run";
import { CHUNK, CHUNK_BYTES, ENTRY, HEADER, TABLE, byBytes, changed, crc32c, field, hex, named, placeOf, readChange, sha256, sizeOf, tableOf, wholes, wyhash, type Change, type Fields, type Parts } from "./broken";

const READER = join(ROOT, "build", program("pack_finder"));
const FOUND = join(ROOT, "build/pack_finder.found");
const BATCH = 500;
const SILENCE_MS = 5_000;
/** Where a pack that hangs is made smaller, as each step waits for so long. */
const SHORT_SILENCE_MS = 2_000;
/** What all the opening and reading of a pack may ask the heap for, in all. */
const MOST_MEMORY = (bytes: number): number => 8_000_000 + 200 * bytes;

// --- how a pack is broken ---

type Step = { name: string; seed: number };
/** `start` is where the pack lies in its file. */
type Try = { whole: Whole; bytes: Buffer; start: number };
type Whole = { name: string; bytes: Buffer; assets: Set<string>; digest: string };

const pick = <T>(r: Random, all: readonly T[]): T => all[r.int(0, all.length - 1)];
const NAMES = ["", "/", "..", "../", "./", "\\", ":", "#", "#a", "A", "a", ".png", ".mesh", ".data.txt", "assets/", "__sausage/", "__sausage/catalog.json", "\0", "\x1b[2J", "\x7f", "\u0085", "é", "x".repeat(513)].map(s => Buffer.from(s)).concat([Buffer.from([0xff]), Buffer.from([0xc2]), Buffer.from([0xed, 0xa0, 0x80])]);
const META = ["", "{", "}", "[", "]", '"', ",", ":", "\\", "\\u0000", "\\ud800", "\0", "\x1b", "é", " ", "0", "1e999", "-1", "null", ',"depends":["a","b"]', ',"conflicts":[""]', ',"name":""', ',"version":"1.0.0"', ',"kind_versions":[{"kind":"Mesh","version":4294967296}]', '"id":"base",', "[".repeat(2000)].map(s => Buffer.from(s)).concat([Buffer.from([0xff])]);

/** Where the table is, if it is there and not packed. */
function tableAt(b: Buffer): number | undefined {
  if (b.length < sizeOf(HEADER)) return undefined;
  const at = field(b, 0, HEADER, "toc_offset");
  return !field(b, 0, HEADER, "toc_codec") && at >= sizeOf(HEADER) && at + sizeOf(TABLE) <= b.length ? at : undefined;
}
/** Where the records of a kind are, as far as they are there. */
function records(b: Buffer, kind: "entry" | "chunk"): number[] {
  const toc = tableAt(b), fields = kind === "entry" ? ENTRY : CHUNK;
  if (toc === undefined) return [];
  const from = toc + field(b, toc, TABLE, kind === "entry" ? "entries_off" : "chunks_off"), count = field(b, toc, TABLE, `${kind}_count`), size = sizeOf(fields);
  return Array.from({ length: Math.max(0, Math.min(count, Math.floor((b.length - from) / size))) }, (_, i) => from + i * size);
}
/** Where the name of an entry is, if it is there. */
function nameOf(b: Buffer, entry: number): Buffer | undefined {
  const toc = tableAt(b)!, at = toc + field(b, toc, TABLE, "strings_off") + field(b, entry, ENTRY, "name_off"), len = field(b, entry, ENTRY, "name_len");
  return at + len <= b.length ? b.subarray(at, at + len) : undefined;
}
function partsOf(b: Buffer): Parts | undefined {
  const toc = tableAt(b);
  if (toc === undefined) return undefined;
  const part = (from: string, len: string): Buffer => { const at = toc + field(b, toc, TABLE, from); return b.subarray(at, at + field(b, toc, TABLE, len)); };
  const cut = (kind: "entry" | "chunk", size: number): Buffer[] => records(b, kind).map(at => Buffer.from(b.subarray(at, at + size)));
  return { meta: part("meta_off", "meta_len"), entries: cut("entry", sizeOf(ENTRY)), chunks: cut("chunk", sizeOf(CHUNK)), names: part("strings_off", "strings_len") };
}
/** The pack with another table, of the right length. */
function withTable(b: Buffer, parts: Parts): Buffer {
  const table = tableOf(parts), out = Buffer.concat([b.subarray(0, tableAt(b)!), table]);
  for (const name of ["toc_stored_len", "toc_uncomp_len"]) out.writeBigUInt64LE(BigInt(table.length), placeOf(HEADER, name));
  return out;
}
/** `text` with something of `words` in it, or without some of its bytes. */
function edited(r: Random, text: Buffer, words: Buffer[]): Buffer {
  const at = r.int(0, text.length), cut = r.int(0, 2) ? 0 : r.int(0, Math.min(8, text.length - at));
  return Buffer.concat([text.subarray(0, at), pick(r, words), text.subarray(at + cut)]);
}

/** A number that a field may not expect. `like` is where the same field of another record is. */
function odd(r: Random, b: Buffer, at: number, size: number, like: number): Buffer {
  const out = Buffer.from(b.subarray(at, at + size)), small = Math.min(size, 8);
  const put = (x: bigint): void => { for (let i = 0; i < small; ++i, x >>= 8n) out[i] = Number(x & 255n); };
  switch (r.int(0, 8)) {
    case 0: out.fill(0); break;
    case 1: out.fill(255); break;
    case 2: put(BigInt(r.int(0, 100))); break;
    case 3: put(1n << BigInt(r.int(0, 8 * small - 1))); break;
    case 4: put(BigInt(out.readUIntLE(0, Math.min(small, 6))) + BigInt(pick(r, [-1, 1, -8, 8, 64, -64]))); break;
    case 5: b.copy(out, 0, like, like + size); break;
    case 6: put(BigInt(pick(r, [CHUNK_BYTES, CHUNK_BYTES - 1, CHUNK_BYTES + 1, b.length, b.length - 1, tableAt(b) ?? 64, 0xffff_ffff, 0x7fff_ffff]))); break;
    default: out[r.int(0, size - 1)] = r.int(0, 255);
  }
  return out;
}
function oddField(r: Random, b: Buffer, fields: Fields, at: number, other: number): Buffer {
  const name = pick(r, Object.keys(fields)), place = placeOf(fields, name), size = fields[name];
  if (at + place + size <= b.length && other + place + size <= b.length) odd(r, b, at + place, size, other + place).copy(b, at + place);
  return b;
}

/** Each gets a copy of the pack, and gives it back changed, or another one. */
const STEPS: Record<string, (r: Random, b: Buffer) => Buffer> = {
  header: (r, b) => oddField(r, b, HEADER, 0, 0),
  table: (r, b) => oddField(r, b, TABLE, tableAt(b) ?? 0, tableAt(b) ?? 0),
  entry: (r, b) => { const all = records(b, "entry"); return all.length ? oddField(r, b, ENTRY, pick(r, all), pick(r, all)) : b; },
  chunk: (r, b) => { const all = records(b, "chunk"); return all.length ? oddField(r, b, CHUNK, pick(r, all), pick(r, all)) : b; },
  /** A record of the table is gone, there twice, or in another place. */
  record: (r, b) => {
    const parts = partsOf(b), all = r.int(0, 1) ? parts?.entries : parts?.chunks;
    if (!parts || !all?.length) return b;
    const [one] = all.splice(r.int(0, all.length - 1), r.int(0, 3) ? 1 : 0).concat(pick(r, all.length ? all : [Buffer.alloc(0)]));
    if (one.length) for (let n = r.int(0, 2); n; --n) all.splice(r.int(0, all.length), 0, Buffer.from(one));
    return withTable(b, parts);
  },
  name: (r, b) => {
    const parts = partsOf(b);
    if (!parts?.entries.length) return b;
    const i = r.int(0, parts.entries.length - 1), names = records(b, "entry").map(at => nameOf(b, at) ?? Buffer.alloc(0));
    names[i] = r.int(0, 4) ? edited(r, names[i], NAMES) : Buffer.from(pick(r, names).toString("latin1").replace(/[a-z]/g, c => (r.int(0, 3) ? c : c.toUpperCase())), "latin1");
    let at = 0;
    parts.entries.forEach((e, k) => { e.writeUInt32LE(at, placeOf(ENTRY, "name_off")); e.writeUInt32LE(names[k].length, placeOf(ENTRY, "name_len")); at += names[k].length; });
    return withTable(b, { ...parts, names: Buffer.concat(names) });
  },
  meta: (r, b) => { const parts = partsOf(b); return parts ? withTable(b, { ...parts, meta: edited(r, parts.meta, META) }) : b; },
  /** Bytes anywhere, half of the time in the table. */
  noise: (r, b) => {
    const toc = b.length >= sizeOf(HEADER) ? Math.min(field(b, 0, HEADER, "toc_offset"), b.length - 1) : 0;
    for (let n = r.int(1, 6); n && b.length; --n) b[r.int(r.int(0, 1) ? toc : 0, b.length - 1)] = r.int(0, 255);
    return b;
  },
  /** The stored bytes of a chunk: other ones, or the same some bytes further on. */
  payload: (r, b) => {
    const all = records(b, "chunk");
    if (!all.length) return b;
    const c = pick(r, all), at = field(b, c, CHUNK, "file_offset"), len = field(b, c, CHUNK, "stored_size");
    if (!len || at + len > b.length) return b;
    if (r.int(0, 3) === 0) b.copy(b, at + r.int(0, len - 1), at, at + r.int(0, len));
    else for (let n = r.int(1, 4); n; --n) b[at + (r.int(0, 1) ? r.int(0, len - 1) : r.int(0, Math.min(len, 16) - 1))] = pick(r, [0, 1, 15, 16, 240, 255, r.int(0, 255)]);
    return b;
  },
  end: (r, b) => (r.int(0, 1) ? b.subarray(0, r.int(0, b.length)) : Buffer.concat([b, Buffer.alloc(r.int(1, 100), r.int(0, 1))])),

  // What somebody who means harm makes right again. The checksum of the table is always one of them, but for `careless`.
  mendNames: (_, b) => {
    const all = records(b, "entry");
    const sorted = all.map(at => { const e = Buffer.from(b.subarray(at, at + sizeOf(ENTRY))), name = nameOf(b, at) ?? Buffer.alloc(0); e.writeBigUInt64LE(wyhash(name)); return { e, name }; })
      .sort((x, y) => { const [i, k] = [x.e.readBigUInt64LE(), y.e.readBigUInt64LE()]; return i < k ? -1 : i > k ? 1 : byBytes(x.name.toString("latin1"), y.name.toString("latin1")); });
    all.forEach((at, i) => sorted[i].e.copy(b, at));
    return b;
  },
  mendChunks: (_, b) => {
    for (const c of records(b, "chunk")) {
      const at = field(b, c, CHUNK, "file_offset"), len = field(b, c, CHUNK, "stored_size");
      if (at + len > b.length || len > 2 * CHUNK_BYTES) continue;
      const stored = b.subarray(at, at + len);
      b.writeUInt32LE(crc32c(stored), c + placeOf(CHUNK, "crc32c"));
      sha256(stored).copy(b, c + placeOf(CHUNK, "sha256"));
    }
    return b;
  },
  careless: (_, b) => b,
};
/** Of a pack whose table is packed, the rest finds nothing to change. */
const BREAKS = ["header", "table", "entry", "entry", "entry", "chunk", "chunk", "chunk", "record", "name", "name", "meta", "noise", "payload", "payload", "end"], PACKED = ["header", "noise", "noise", "noise", "end"];

/** What try `n` does, and to which pack. */
function stepsOf(seed: number, n: number, packs: Whole[]): { whole: Whole; steps: Step[]; start: number } {
  const r = new Random(seed * 1e9 + n), whole = pick(r, packs), from = tableAt(whole.bytes) === undefined ? PACKED : BREAKS;
  const names = Array.from({ length: pick(r, [1, 1, 1, 2, 2, 3, 5]) }, () => pick(r, from));
  if (from === BREAKS && r.int(0, 3)) names.push("mendNames");
  if (from === BREAKS && r.int(0, 1)) names.push("mendChunks");
  if (r.int(0, 31) === 0) names.push("careless");
  return { whole, steps: names.map(name => ({ name, seed: r.int(0, 2 ** 31 - 1) })), start: n % 2 ? 4099 : 0 };
}
function broken(whole: Whole, steps: Step[]): Buffer {
  const b = steps.reduce((b, s) => STEPS[s.name](new Random(s.seed), Buffer.from(b)), whole.bytes);
  return changed(b, [], !steps.some(s => s.name === "careless"));
}

// --- what the reader does with it ---

/** What is wrong with what the reader did, for each pack, or nothing. */
/** How often each answer came, which shows how far the changes get. */
const answers = new Map<string, number>();
async function judge(packs: Try[], silence = SILENCE_MS): Promise<(string | undefined)[]> {
  const out: (string | undefined)[] = [];
  while (out.length < packs.length) {
    const { lines, end } = await read(packs.slice(out.length), silence);
    for (const line of lines) { const p = packs[out.length]; out.push(faultOf(line, p.whole, p.bytes)); }
    if (end && out.length < packs.length) out.push(end);
    else if (out.length < packs.length) throw new Error("the reader ended before its last pack, and said nothing");
  }
  return out;
}

/** One run of the reader. `end` is why it stopped at the pack after the last line. */
async function read(packs: Pick<Try, "bytes" | "start">[], silence = SILENCE_MS): Promise<{ lines: string[]; end?: string }> {
  const input = Buffer.concat(packs.flatMap(({ bytes, start }) => { const head = Buffer.alloc(8); head.writeUInt32LE(bytes.length); head.writeUInt32LE(start, 4); return [head, bytes]; }));
  const reader = Bun.spawn([READER], { stdin: input, stdout: "pipe", stderr: "pipe" });
  let hangs = false, text = "";
  const silent = (): Timer => setTimeout(() => { hangs = true; reader.kill("SIGKILL"); }, silence);
  let timer = silent();
  const said = new Response(reader.stderr).text(), decoder = new TextDecoder();
  for await (const some of reader.stdout) { clearTimeout(timer); timer = silent(); text += decoder.decode(some, { stream: true }); }
  const code = await reader.exited;
  clearTimeout(timer);
  const lines = text.split("\n").slice(0, -1);
  if (hangs) return { lines, end: `it hangs: no answer for ${silence / 1000} seconds` };
  return code ? { lines, end: `it stops the program (${reader.signalCode ?? `exit code ${code}`}): ${(await said).split(/\n\s*backtrace/)[0].trim().replace(/\s*\n\s*/g, " | ").replace(/#[0-9a-f]{64}/g, "")}` } : { lines };
}

const EMPTY = wyhash(Buffer.alloc(0)).toString(16).padStart(16, "0");
function faultOf(line: string, whole: Whole, bytes: Buffer): string | undefined {
  const [said, wrong] = line.split(" ! "), words = said.split(" "), memory = Number(words.at(-1));
  answers.set(words[0], (answers.get(words[0]) ?? 0) + 1);
  if (wrong) return wrong;
  if (memory > MOST_MEMORY(bytes.length)) return `it asks for too much memory: ${memory} bytes, for a pack of ${bytes.length}`;
  if (words[0] !== "ok") return undefined;
  const [, digest, verdict, quick, full] = words;
  if ([...listed(quick), ...listed(full)].some(h => h !== EMPTY && !whole.assets.has(h))) return "it gives bytes that are in no whole pack";
  if (digest === whole.digest && verdict === "clean" && !bytes.equals(whole.bytes)) return "it takes another file for the whole pack";
  return undefined;
}
const listed = (s: string): string[] => (s === "none" ? [] : s.split(",").filter(h => h !== "x" && h !== "-"));
/** Findings with the same first fault, but for its numbers, are of one kind. */
const kindOf = (fault: string): string => fault.split("; ")[0].replace(/0x[0-9a-f]+|\d+/g, "N");

// --- what is told of a finding ---

/** The list without all that is not needed for `bad`: halves first, then less and less. */
async function shrink<T>(all: T[], bad: (some: T[]) => Promise<boolean>): Promise<T[]> {
  for (let size = Math.ceil(all.length / 2); size; size = size > 1 ? Math.ceil(size / 2) : 0)
    for (let at = 0; at < all.length;) {
      const less = all.toSpliced(at, size);
      if (await bad(less)) all = less;
      else at += size;
    }
  return all;
}

/** How `b` differs from the whole pack: field by field when both are as long, and else with what was put in or taken away. */
function differences(whole: Buffer, b: Buffer): Change[] {
  const out: Change[] = [], shifts = whole.length !== b.length;
  const meet = (x: number, y: number): boolean => (x === whole.length && y === b.length) || (x + 8 <= whole.length && y + 8 <= b.length && whole.compare(b, y, y + 8, x, x + 8) === 0);
  /** How much of both is skipped until they are the same again. */
  const skip = (x: number, y: number): [number, number] => {
    for (let d = 1; d < 3000; ++d) {
      if (!shifts && d === named(whole, x).left) return [d, d];
      for (const [i, k] of shifts ? [[d, d], [0, d], [d, 0]] : [[d, d]]) if (x + i <= whole.length && y + k <= b.length && meet(x + i, y + k)) return [i, k];
    }
    return [whole.length - x, b.length - y];
  };
  for (let x = 0, y = 0; x < whole.length || y < b.length;) {
    if (x < whole.length && y < b.length && whole[x] === b[y]) { ++x; ++y; continue; }
    const [i, k] = skip(x, y);
    out.push({ at: x, cut: i, bytes: b.subarray(y, y + k) });
    x += i;
    y += k;
  }
  return out;
}
const lineOf = (whole: Buffer, changes: Change[]): string => changes.map(c => {
  const bytes = hex(c.bytes, whole, at => named(whole, at).place), { place } = named(whole, c.at);
  return c.cut === c.bytes.length ? `${place}=${bytes}` : `${place}-${c.cut}${c.bytes.length ? `+${bytes}` : ""}`;
}).join(",") || "-";

async function tell({ whole, steps, start }: ReturnType<typeof stepsOf>, fault: string, again: string): Promise<void> {
  const same = async (bytes: Buffer): Promise<boolean> => { const [now] = await judge([{ whole, bytes, start }], SHORT_SILENCE_MS); return now !== undefined && kindOf(now) === kindOf(fault); };
  console.log(`\nfound: ${fault}\n  again: ${again}`);
  if (!(await same(broken(whole, steps)))) return console.log("  alone, this pack does no harm: what was read before it matters, or how busy the machine is");
  // At the start of its file, if it is as bad there: broken.txt has them all so.
  const middle = start;
  start = 0;
  if (!(await same(broken(whole, steps)))) start = middle;
  const fewer = await shrink(steps, some => same(broken(whole, some)));
  let bytes = broken(whole, fewer);
  // The checksum of the table is made right by broken.ts, unless it was wrong on purpose.
  const crc = placeOf(HEADER, "toc_crc32c"), all = differences(whole.bytes, bytes), rest = all.filter(c => c.at < crc || c.at >= crc + 4);
  const own: Change = { at: crc, cut: 4, bytes: bytes.subarray(crc, crc + 4) }, mended = bytes.length < crc + 4 || changed(whole.bytes, rest).equals(bytes);
  const make = (some: Change[]): Buffer => (mended ? changed(whole.bytes, some) : changed(whole.bytes, [...some, own].sort((a, b) => a.at - b.at), false));
  const least = await shrink(rest, async some => { try { return await same(make(some)); } catch { return false; } });
  bytes = make(least);
  const id = new Bun.CryptoHasher("sha1").update(bytes).digest("hex").slice(0, 8), file = join(FOUND, `${id}.patty`);
  const line = lineOf(whole.bytes, mended ? least : [...least, own].sort((a, b) => a.at - b.at));
  const back = line === "-" ? bytes : changed(whole.bytes, line.split(",").map(c => readChange(whole.bytes, c)), mended);
  mkdirSync(FOUND, { recursive: true });
  writeFileSync(file, bytes);
  console.log(`  by ${fewer.map(s => s.name).join(", ") || "no change at all"}: ${file}\n${start ? `  only when it starts at byte ${start} of its file, and the test for broken.txt has it at byte 0\n` : ""}  for broken.txt${back.equals(bytes) ? "" : " (NOT THE SAME PACK, a fault of find.ts)"}:\n${id} ${whole.name} VERDICT ${line} ABOUT`);
}

// --- the run ---

const { values } = parseArgs({ options: { seconds: { type: "string" }, tries: { type: "string" }, seed: { type: "string", default: "1" }, try: { type: "string" } } });
const number = (name: "seconds" | "tries" | "seed" | "try", most: number): number | undefined => {
  const x = values[name] === undefined ? undefined : Number(values[name]);
  if (x !== undefined && !(Number.isInteger(x) && x >= 0 && x <= most)) fail(`--${name} takes a whole number up to ${most}`, 2);
  return x;
};
const seed = number("seed", 9_000_000)!, one = number("try", 999_999_999), tries = number("tries", 999_999_999) ?? Infinity, seconds = number("seconds", 1_000_000) ?? (tries < Infinity ? Infinity : 60);

run(["blood", "build", "examples/pack_finder", "--release", "-o", READER], { cwd: ROOT });
const packs: Whole[] = [...wholes()].map(([name, { bytes }]) => ({ name, bytes, assets: new Set<string>(), digest: "" }));
// The reader's own answers to the whole packs are what the broken ones are compared with. That those are right is for the tests.
const { lines, end } = await read(packs.map(({ bytes }) => ({ bytes, start: 0 })));
packs.forEach((p, i) => {
  const [ok, digest, verdict, , full] = (lines[i] ?? "").split(" ");
  if (ok !== "ok" || verdict !== "clean" || lines[i].includes(" ! ") || full.includes("x")) fail(`the whole pack ${p.name} is not read: ${lines[i] ?? end}`);
  Object.assign(p, { digest, assets: new Set(listed(full)) });
});

const kinds = new Map<string, number>(), started = performance.now(), spent = (): number => (performance.now() - started) / 1000;
let n = one ?? 0, bad = 0;
const until = one === undefined ? tries : one + 1;
type Batch = { from: number; plans: ReturnType<typeof stepsOf>[]; tries: Try[] };
const batchFrom = (from: number): Batch => {
  const plans = Array.from({ length: Math.max(0, Math.min(BATCH, until - from)) }, (_, i) => stepsOf(seed, from + i, packs));
  return { from, plans, tries: plans.map(({ whole, steps, start }) => ({ whole, start, bytes: broken(whole, steps) })) };
};
for (let batch = batchFrom(n); batch.tries.length && spent() < seconds;) {
  // The next ones are made while the reader has these.
  const reading = judge(batch.tries), next = batchFrom(batch.from + batch.tries.length), faults = await reading;
  n += batch.tries.length;
  for (const [i, fault] of faults.entries()) {
    if (!fault) continue;
    ++bad;
    const kind = kindOf(fault), before = kinds.get(kind) ?? 0;
    kinds.set(kind, before + 1);
    if (before) continue;
    console.log(`\nafter ${batch.from + i + 1 - (one ?? 0)} packs and ${spent().toFixed(1)} seconds`);
    await tell(batch.plans[i], fault, `bun packages/assets/vectors/find.ts --seed ${seed} --try ${batch.from + i}`);
  }
  batch = next;
}
console.log(`\n${n - (one ?? 0)} broken packs in ${spent().toFixed(1)} seconds, from seed ${seed}: ${bad} handled badly, in ${kinds.size} ways`);
console.log(`the reader said: ${[...answers].sort((a, b) => b[1] - a[1]).map(([answer, n]) => `${answer} ${n}`).join(", ")}`);
process.exit(bad ? 1 : 0);
