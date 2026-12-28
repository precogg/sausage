#!/usr/bin/env bun
/**
 * Makes patty_broken_v1.txt: whole packs, and broken ones as changes to them, each with what a reader has to say of it (ADR 0099).
 * The test of the reader, patty_hostile_tests.blood, takes only that file. Nothing in it is written by hand: this makes it again, with the same bytes each time.
 *
 *     bun packages/assets/vectors/broken.ts [--check]        (--check writes nothing, and fails when the file is another)
 *
 * - The whole packs are in WHOLES, or come from patty_v1.txt. They are written here and not by the engine, so that a fault in its
 *   writer does not hide the same one in its reader.
 * - The changes are in broken.txt, by the names of the fields below. Those names are placed by the layout in here.
 *
 * For a new kind of file: a pack with one of them at the end of WHOLES. The others stay as they are, as the changes count entries.
 * For a change of the format: the layout and `writePack`, then this script, then that test. It names each pack whose verdict is
 * another one now. See which is right before you write it into broken.txt.
 */
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { parseArgs } from "node:util";
import { inflateRawSync } from "node:zlib";
import { fail } from "../../../tools/lib/run";

const GOLDEN = join(import.meta.dir, "patty_v1.txt");
const CHANGES = join(import.meta.dir, "broken.txt");
const MADE = join(import.meta.dir, "patty_broken_v1.txt");

// --- the layout ---

/** The fields of a record in their order, with their bytes. */
type Fields = Record<string, number>;
export const HEADER: Fields = { magic: 4, format_version: 2, header_flags: 2, block_size: 4, toc_codec: 1, reserved: 3, toc_offset: 8, toc_stored_len: 8, toc_uncomp_len: 8, toc_crc32c: 4, reserved_end: 20 };
export const TABLE: Fields = { toc_magic: 4, toc_version: 4, meta_off: 4, meta_len: 4, entries_off: 4, entry_count: 4, chunks_off: 4, chunk_count: 4, strings_off: 4, strings_len: 4, reserved: 8 };
export const ENTRY: Fields = { path_hash: 8, uncomp_size: 8, uncomp_hash: 8, uncomp_sha256: 32, name_off: 4, name_len: 4, chunk_first: 4, chunk_count: 4, wire_kind: 1, entry_flags: 1, reserved: 6 };
export const CHUNK: Fields = { file_offset: 8, stored_size: 4, uncomp_size: 4, crc32c: 4, codec: 1, reserved: 3, sha256: 32 };
const CODECS = { plain: 0, lz4: 1, deflate: 2 };
type Codec = keyof typeof CODECS;
export const CHUNK_BYTES = 65536;
const PAGE = 4096;

export const sizeOf = (f: Fields): number => Object.values(f).reduce((a, b) => a + b, 0);
export function placeOf(fields: Fields, name: string): number {
  let at = 0;
  for (const [field, size] of Object.entries(fields)) {
    if (field === name) return at;
    at += size;
  }
  throw new Error(`there is no field ${name}: ${Object.keys(fields).join(", ")}`);
}

/** The bytes of a record. A field that is not given is 0. */
function record(fields: Fields, values: Record<string, number | bigint | Uint8Array>): Buffer {
  const out = Buffer.alloc(sizeOf(fields));
  for (const [name, value] of Object.entries(values)) {
    const at = placeOf(fields, name);
    if (value instanceof Uint8Array) out.set(value, at);
    else for (let i = 0, left = BigInt(value); i < fields[name]; ++i, left >>= 8n) out[at + i] = Number(left & 255n);
  }
  return out;
}
/** A field of a record that starts at `at`. */
export function field(b: Buffer, at: number, fields: Fields, name: string): number {
  let out = 0;
  for (let i = fields[name] - 1; i >= 0; --i) out = out * 256 + b[at + placeOf(fields, name) + i];
  return out;
}

// --- hashes and packing ---

export const sha256 = (b: Uint8Array): Buffer => createHash("sha256").update(b).digest();

const CRC = Array.from({ length: 256 }, (_, i) => {
  for (let k = 0; k < 8; ++k) i = i & 1 ? (i >>> 1) ^ 0x82f63b78 : i >>> 1;
  return i;
});
export function crc32c(b: Uint8Array): number {
  let crc = ~0;
  for (const x of b) crc = CRC[(crc ^ x) & 255] ^ (crc >>> 8);
  return ~crc >>> 0;
}

/** `std.hash.wyhash` with seed 0. */
export function wyhash(b: Buffer): bigint {
  const [p0, p1, p2, p3] = [0xa0761d6478bd642fn, 0xe7037ed1a0b428dbn, 0x8ebc6af09c88c6e3n, 0x589965cc75374cc3n];
  const low = (1n << 64n) - 1n;
  const mix = (x: bigint, y: bigint): bigint => ((x * y) & low) ^ ((x * y) >> 64n);
  let sum = mix(p0, p1);
  const whole = b.length & ~7;
  for (let at = 0; at < whole; at += 8) sum = mix(b.readBigUInt64LE(at) ^ p1, sum);
  let end = sum ^ ((BigInt(b.length) * p3) & low);
  if (whole < b.length) end = mix(Buffer.concat([b.subarray(whole)], 8).readBigUInt64LE() ^ p2, end);
  return mix(end ^ p0, p1);
}

/** One raw block of LZ4: the first match that a table of 4096 places finds, as liblz4 looks for them. */
function lz4(src: Buffer): Buffer {
  const out: number[] = [];
  const more = (n: number): void => {
    for (; n >= 255; n -= 255) out.push(255);
    out.push(n);
  };
  const literals = (from: number, to: number, match: number): void => {
    out.push((Math.min(to - from, 15) << 4) | Math.min(match, 15));
    if (to - from >= 15) more(to - from - 15);
    out.push(...src.subarray(from, to));
  };
  const seen = new Int32Array(4096).fill(-1);
  const slot = (at: number): number => Number((((src.readBigUInt64LE(at) << 24n) * 889523592379n) & ((1n << 64n) - 1n)) >> 52n);
  /** Where the four bytes at `at` were before, or -1. From now on `at` is the last place. */
  const before = (at: number): number => {
    const s = slot(at), was = seen[s];
    seen[s] = at;
    return was >= 0 && at - was <= 65535 && src.readUInt32LE(was) === src.readUInt32LE(at) ? was : -1;
  };
  const last = src.length - 12;
  let anchor = 0;
  if (src.length >= 32) {
    seen[slot(0)] = 0;
    let at = 1, match = -1;
    for (;;) {
      if (match < 0) {
        // Further apart, the longer nothing is found.
        for (let tries = 64, step = 1; ; ++tries) {
          if (at + step > last) break;
          match = before(at);
          if (match >= 0) break;
          at += step;
          step = tries >> 6;
        }
        if (match < 0) break;
        while (at > anchor && match > 0 && src[at - 1] === src[match - 1]) --at, --match;
      }
      let len = 4;
      while (at + len < src.length - 5 && src[at + len] === src[match + len]) ++len;
      literals(anchor, at, len - 4);
      out.push((at - match) & 255, (at - match) >> 8);
      if (len - 4 >= 15) more(len - 4 - 15);
      anchor = at += len;
      if (at > last) break;
      seen[slot(at - 2)] = at - 2;
      match = before(at);
      if (match < 0) ++at;
    }
  }
  literals(anchor, src.length, 0);
  return Buffer.from(out);
}

/** Deflate in one block with codes of its own. They are not the shortest: all symbols of a set get codes of nearly one length. */
function deflate(src: Buffer): Buffer {
  type Code = { bits: number[]; code: number[] };
  const out: number[] = [];
  let count = 0;
  const bit = (x: number): void => {
    if (count % 8 === 0) out.push(0);
    out[count >> 3] |= x << (count & 7);
    ++count;
  };
  const number = (x: number, bits: number): void => { for (let i = 0; i < bits; ++i) bit((x >> i) & 1); };
  const codeOf = (used: Set<number>, all: number): Code => {
    // At least two, as a code of one symbol is a case of its own.
    for (let i = 0; used.size < 2; ++i) used.add(i);
    const symbols = [...used].sort((a, b) => a - b), long = Math.ceil(Math.log2(symbols.length)), short = 2 ** long - symbols.length;
    const bits: number[] = Array(all).fill(0), code: number[] = Array(all).fill(0);
    symbols.forEach((s, i) => { bits[s] = i < short ? long - 1 : long; });
    for (let len = 1, next = 0; len < 16; ++len, next *= 2) for (let s = 0; s < all; ++s) if (bits[s] === len) code[s] = next++;
    return { bits, code };
  };
  const put = (c: Code, symbol: number): void => { for (let i = c.bits[symbol] - 1; i >= 0; --i) bit((c.code[symbol] >> i) & 1); };
  // The base of each length and distance, and how many bits come after its code.
  const steps = (n: number, first: number, per: number): [number, number][] => {
    const all: [number, number][] = [];
    for (let i = 0, base = first; i < n; ++i) {
      const extra = i < 2 * per ? 0 : Math.floor(i / per) - 1;
      all.push([base, extra]);
      base += 2 ** extra;
    }
    return all;
  };
  const lengths = steps(28, 3, 4), distances = steps(30, 1, 2);
  const step = (of: [number, number][], x: number): number => of.findLastIndex(([base]) => base <= x);

  const words: [symbol: number, len: number, distance: number][] = [];
  for (let at = 0; at < src.length;) {
    let best = 0, from = 0;
    for (let k = at - 1; k >= 0; --k) {
      let len = 0;
      while (len < 257 && at + len < src.length && src[k + len] === src[at + len]) ++len;
      if (len > best) [best, from] = [len, at - k];
    }
    if (best >= 4) words.push([257 + step(lengths, best), best, from]);
    else words.push([src[at], 0, 0]);
    at += best >= 4 ? best : 1;
  }
  words.push([256, 0, 0]);
  const literal = codeOf(new Set(words.map(w => w[0])), 286);
  const distance = codeOf(new Set(words.filter(w => w[1]).map(w => step(distances, w[2]))), 30);

  // The lengths of both codes, where 16 repeats the last one 3 to 6 times, 17 is 3 to 10 zeros and 18 is 11 to 138 of them.
  const said: [symbol: number, extra: number, bits: number][] = [];
  const both = [...literal.bits, ...distance.bits];
  for (let i = 0; i < both.length;) {
    let n = 1;
    while (i + n < both.length && both[i + n] === both[i]) ++n;
    if (both[i] === 0 && n >= 3) {
      n = Math.min(n, 138);
      said.push(n > 10 ? [18, n - 11, 7] : [17, n - 3, 3]);
    } else if (i > 0 && both[i] === both[i - 1] && n >= 3) {
      n = Math.min(n, 6);
      said.push([16, n - 3, 2]);
    } else {
      n = 1;
      said.push([both[i], 0, 0]);
    }
    i += n;
  }
  const outer = codeOf(new Set(said.map(s => s[0])), 19);
  number(1, 1);
  number(2, 2);
  number(286 - 257, 5);
  number(30 - 1, 5);
  number(19 - 4, 4);
  for (const s of [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15]) number(outer.bits[s], 3);
  for (const [symbol, extra, bits] of said) put(outer, symbol), number(extra, bits);
  for (const [symbol, len, far] of words) {
    put(literal, symbol);
    if (!len) continue;
    number(len - lengths[symbol - 257][0], lengths[symbol - 257][1]);
    const d = step(distances, far);
    put(distance, d);
    number(far - distances[d][0], distances[d][1]);
  }
  return Buffer.from(out);
}

/** What `packed` holds. Of what is made here and in patty_v1.txt only, so that nothing broken gets here. */
function unpack(codec: Codec, packed: Buffer): Buffer {
  if (codec === "plain") return packed;
  if (codec === "deflate") return inflateRawSync(packed);
  const out: number[] = [];
  for (let at = 0; at < packed.length;) {
    const token = packed[at++], more = (n: number): number => {
      if (n === 15) for (let x = 255; x === 255; n += x) x = packed[at++];
      return n;
    };
    for (let n = more(token >> 4); n; --n) out.push(packed[at++]);
    if (at === packed.length) break;
    const back = packed.readUInt16LE(at);
    at += 2;
    for (let n = more(token & 15) + 4; n; --n) out.push(out[out.length - back]);
  }
  return Buffer.from(out);
}

// --- whole packs ---

type Whole = { name: string; meta: string; files: [name: string, kind: number, text: string][]; codec?: Codec; toc?: Codec; like?: string };

/** Every ending that a kind has, by the number of the kind. Fixed, as the changes count the entries: see above for a new one. */
const ENDINGS: [number, string[]][] = [
  [1, [".png", ".jpg", ".jpeg"]], [2, [".mesh", ".glb", ".gltf"]], [3, [".saus.wgsl"]], [4, [".ogg", ".wav"]], [5, [".rig.toml"]], [6, [".font.toml", ".icons.toml"]],
  [7, [".vfx.toml", ".fx.toml", ".sfx.toml", ".synth.toml", ".mix.toml", ".buses.toml", ".cam.toml", ".look.toml", ".theme.toml", ".face.json", ".data.one"]],
  [8, [".glb#anim", ".gltf#anim"]], [9, [".glb#sockets", ".gltf#sockets"]], [10, [".bp.toml"]], [11, [".scene.toml", ".glb#scene", ".gltf#scene"]], [12, [".scope.toml"]], [13, [".scene.toml#nav/one"]],
];
const KIND_NAMES = ["Texture", "Mesh", "Surface", "Sound", "Rig", "Font", "Data", "Anim", "Sockets", "Blueprint", "Scene", "Scope", "Nav"];
const every: Pick<Whole, "meta" | "files"> = {
  meta: JSON.stringify({ id: "base", kind_versions: KIND_NAMES.map(kind => ({ kind, version: 1 })) }),
  files: ENDINGS.flatMap(([kind, ends]) => ends.map(end => [kind, end] as const)).map(([kind, end], i) => [`some/x${i}${end}`, kind, `something ${i} ${"ab".repeat(i)}`]),
};
const WHOLES: Whole[] = [
  { name: "kinds_plain", ...every },
  { name: "kinds_lz4", like: "kinds_plain", ...every, codec: "lz4", toc: "lz4" },
  // One name begins the other, among the files and in a list.
  { name: "names", meta: '{"id":"base","depends":["base_kit","base_kit_two"]}', files: [["hero.mesh", 2, "a mesh"], ["hero.mesh.png", 1, "its picture"], ["hero.mesh.ogg", 4, "its sound"]] },
  // A control character that has no short form, and all those that have one.
  { name: "escaped", meta: '{"id":"base","name":"a\\u0001b\\u001f","version":"\\b\\t\\n\\f\\r\\"\\\\"}', files: [["a.png", 1, "one"]] },
  { name: "own_codes", meta: '{"id":"base"}', files: every.files.slice(0, 6), toc: "deflate" },
];

export const upTo = (at: number, step: number): number => Math.ceil(at / step) * step;
export const byBytes = (a: string, b: string): number => Buffer.compare(Buffer.from(a), Buffer.from(b));

/** What a table has in it. */
export type Parts = { meta: Buffer; entries: Buffer[]; chunks: Buffer[]; names: Buffer };

/** The table with these parts, each where it belongs. */
export function tableOf({ meta, entries, chunks, names }: Parts): Buffer {
  const first = sizeOf(TABLE), entriesOff = upTo(first + meta.length, 8), chunksOff = entriesOff + entries.length * sizeOf(ENTRY), stringsOff = chunksOff + chunks.length * sizeOf(CHUNK);
  const head = record(TABLE, { toc_magic: Buffer.from("PTOC"), toc_version: 1, meta_off: first, meta_len: meta.length, entries_off: entriesOff, entry_count: entries.length, chunks_off: chunksOff, chunk_count: chunks.length, strings_off: stringsOff, strings_len: names.length });
  return Buffer.concat([head, meta, Buffer.alloc(entriesOff - first - meta.length), ...entries, ...chunks, names]);
}

/** As `write_pack` with `bucket_align: 0`, for files that differ and are smaller than a chunk. */
function writePack({ meta, files, codec = "plain", toc = "plain" }: Whole): Buffer {
  const parts: Buffer[] = [], chunks: Buffer[] = [];
  let at = sizeOf(HEADER);
  const entries = [...files].sort((a, b) => byBytes(a[0], b[0])).map(([name, kind, text]) => {
    const bytes = Buffer.from(text), packed = codec === "lz4" && !/\.(ogg|png|jpe?g)$/i.test(name) ? lz4(bytes) : bytes;
    // LZ4 only where it saves a tenth.
    const small = (bytes.length - packed.length) * 10 >= bytes.length, stored = small ? packed : bytes;
    const start = upTo(at, 64);
    parts.push(Buffer.alloc(start - at), stored);
    at = start + stored.length;
    chunks.push(record(CHUNK, { file_offset: start, stored_size: stored.length, uncomp_size: bytes.length, crc32c: crc32c(stored), codec: CODECS[small ? "lz4" : "plain"], sha256: sha256(stored) }));
    return { name, hash: wyhash(Buffer.from(name)), fields: { path_hash: wyhash(Buffer.from(name)), uncomp_size: bytes.length, uncomp_hash: wyhash(bytes), uncomp_sha256: sha256(bytes), chunk_first: chunks.length - 1, chunk_count: 1, wire_kind: kind } };
  });
  entries.sort((a, b) => (a.hash < b.hash ? -1 : a.hash > b.hash ? 1 : byBytes(a.name, b.name)));
  let named = 0;
  const records = entries.map(e => record(ENTRY, { ...e.fields, name_off: (named += e.name.length) - e.name.length, name_len: e.name.length }));
  const table = tableOf({ meta: Buffer.from(meta), entries: records, chunks, names: Buffer.from(entries.map(e => e.name).join("")) });
  const stored = { plain: (b: Buffer) => b, lz4, deflate }[toc](table), offset = upTo(at, PAGE);
  if (!unpack(toc, stored).equals(table)) throw new Error(`the table of ${toc} does not unpack to what it was`);
  const header = record(HEADER, { magic: Buffer.from("PATY"), format_version: 1, header_flags: toc === "plain" ? 0 : 1, block_size: CHUNK_BYTES, toc_codec: CODECS[toc], toc_offset: offset, toc_stored_len: stored.length, toc_uncomp_len: table.length, toc_crc32c: crc32c(stored) });
  return Buffer.concat([header, ...parts, Buffer.alloc(offset - at), stored]);
}

/** `4032*00+ff`, or `-` for nothing. `9@names:4` is 9 bytes of `pack`, from that place on. */
export function unhex(s: string, pack: Buffer = Buffer.alloc(0)): Buffer {
  if (s === "-") return Buffer.alloc(0);
  return Buffer.concat(s.split("+").map(piece => {
    const copy = /^(\d+)@(.+)$/.exec(piece);
    if (copy) return pack.subarray(placed(pack, copy[2]), placed(pack, copy[2]) + Number(copy[1]));
    const [bytes, times] = piece.split("*").reverse();
    if (!/^([0-9a-f]{2})+$/.test(bytes)) throw new Error(`these are no bytes: ${piece}`);
    return Buffer.concat(Array<Buffer>(Number(times ?? 1)).fill(Buffer.from(bytes, "hex")));
  }));
}
/** The other way round, with what `pack` has already as a copy. `name` says how a place in it is written. */
export function hex(b: Buffer, pack: Buffer = Buffer.alloc(0), name: (at: number) => string = String): string {
  const out: string[] = [];
  let plain = "";
  const add = (piece: string): void => {
    if (plain) out.push(plain);
    out.push(piece);
    plain = "";
  };
  for (let i = 0; i < b.length;) {
    let same = 1, copy = 0, from = 0;
    while (b[i + same] === b[i]) ++same;
    for (let len = 8; i + len <= b.length; len = copy + 1) {
      const at = pack.indexOf(b.subarray(i, i + len));
      if (at < 0) break;
      for (copy = len, from = at; i + copy < b.length && b[i + copy] === pack[from + copy];) ++copy;
    }
    const one = b[i].toString(16).padStart(2, "0"), n = copy > same + 4 ? copy : same >= 5 ? same : 1;
    if (n === 1) plain += one;
    else add(n === copy && copy > same + 4 ? `${n}@${name(from)}` : `${n}*${one}`);
    i += n;
  }
  if (plain) out.push(plain);
  return out.join("+") || "-";
}

/** All whole packs by name, each with the one that it is written as a change to. Those of patty_v1.txt are only named, as they are there already. */
export function wholes(): Map<string, { bytes: Buffer; like?: string }> {
  const all = new Map<string, { bytes: Buffer; like?: string }>();
  for (const line of readFileSync(GOLDEN, "utf8").split("\n")) {
    const [what, name, , bytes] = line.split(" ");
    // That one has 2.5 MB, and no more in it than "dense".
    if (what === "patty" && name !== "plain") all.set(name, { bytes: unhex(bytes), like: "v1" });
  }
  for (const w of WHOLES) all.set(w.name, { bytes: writePack(w), like: w.like });
  return all;
}

/** The hash of each asset, by what the table says, and `-` for one that only hides another. */
function assetsOf(b: Buffer): string {
  const at = field(b, 0, HEADER, "toc_offset"), codec = (Object.keys(CODECS) as Codec[])[field(b, 0, HEADER, "toc_codec")];
  const toc = unpack(codec, b.subarray(at, at + field(b, 0, HEADER, "toc_stored_len")));
  if (toc.length !== field(b, 0, HEADER, "toc_uncomp_len")) throw new Error("a whole pack has a table that does not unpack");
  const from = field(toc, 0, TABLE, "entries_off"), out: string[] = [];
  for (let i = 0; i < field(toc, 0, TABLE, "entry_count"); ++i) {
    const at = from + i * sizeOf(ENTRY), hash = at + placeOf(ENTRY, "uncomp_hash");
    out.push(field(toc, at, ENTRY, "entry_flags") ? "-" : toc.readBigUInt64LE(hash).toString(16).padStart(16, "0"));
  }
  return out.join(",") || "none";
}

// --- changes ---

export type Change = { at: number; cut: number; bytes: Buffer };

/**
 * Where a place is: a field of `header`, `table`, `entry3` or `chunk3`, or `meta`, `names`, `stored` (the table as it lies in the
 * file) or `pack`. `:5` after it is the byte 5 further on. A pack that is itself broken still has its table where its header says.
 */
export function placed(pack: Buffer, place: string): number {
  const got = /^([a-z]+)(\d*)(?:\.([a-z0-9_]+))?(?::(\d+))?$/.exec(place);
  if (!got) throw new Error(`this is no place: ${place}`);
  const [, part, index, name, further] = got, more = Number(further ?? 0);
  if (part === "pack") return more;
  if (part === "header") return placeOf(HEADER, name) + more;
  const toc = field(pack, 0, HEADER, "toc_offset"), word = (n: string): number => toc + field(pack, toc, TABLE, n);
  if (part === "stored") return toc + more;
  if (part === "table") return toc + placeOf(TABLE, name) + more;
  if (part === "meta") return word("meta_off") + more;
  if (part === "names") return word("strings_off") + more;
  if (part === "entry") return word("entries_off") + Number(index) * sizeOf(ENTRY) + placeOf(ENTRY, name) + more;
  if (part === "chunk") return word("chunks_off") + Number(index) * sizeOf(CHUNK) + placeOf(CHUNK, name) + more;
  throw new Error(`there is no part ${part} in a pack`);
}

/** The other way round: the field at `at`, and how many bytes there are from there to its end. For a pack whose table is whole, and not packed. */
export function named(pack: Buffer, at: number): { place: string; left: number } {
  const toc = field(pack, 0, HEADER, "toc_offset"), word = (n: string): number => field(pack, toc, TABLE, n);
  const within = (part: string, fields: Fields, from: number): { place: string; left: number } => {
    for (const [name, size] of Object.entries(fields)) {
      if (from < size) return { place: `${part}.${name}${from ? `:${from}` : ""}`, left: size - from };
      from -= size;
    }
    throw new Error(`${part} is not so long`);
  };
  if (at < sizeOf(HEADER)) return within("header", HEADER, at);
  if (at < toc || field(pack, 0, HEADER, "toc_codec")) return at < toc ? { place: `pack:${at}`, left: toc - at } : { place: `stored${at > toc ? `:${at - toc}` : ""}`, left: pack.length - at };
  if (at < toc + sizeOf(TABLE)) return within("table", TABLE, at - toc);
  for (const [part, fields, from, count] of [["entry", ENTRY, "entries_off", "entry_count"], ["chunk", CHUNK, "chunks_off", "chunk_count"]] as const) {
    const i = Math.floor((at - toc - word(from)) / sizeOf(fields));
    if (i >= 0 && i < word(count)) return within(`${part}${i}`, fields, at - toc - word(from) - i * sizeOf(fields));
  }
  for (const [part, from, len] of [["meta", "meta_off", "meta_len"], ["names", "strings_off", "strings_len"]]) {
    const on = at - toc - word(from);
    if (on >= 0 && on < word(len)) return { place: `${part}${on ? `:${on}` : ""}`, left: word(len) - on };
  }
  return { place: `pack:${at}`, left: 1 };
}

/** The pack with its changes, which all count from the pack as it was. The checksum of the table is made right, as somebody who means harm would, unless it is one of them. */
export function changed(pack: Buffer, changes: Change[], mend = true): Buffer {
  const out: Uint8Array[] = [];
  let from = 0;
  for (const c of changes) {
    if (c.at < from || c.at + c.cut > pack.length) throw new Error(`the changes are not in order, or past the end: ${c.at}`);
    out.push(pack.subarray(from, c.at), c.bytes);
    from = c.at + c.cut;
  }
  const b = Buffer.concat([...out, pack.subarray(from)]);
  if (!mend || b.length < sizeOf(HEADER)) return b;
  const at = field(b, 0, HEADER, "toc_offset"), len = field(b, 0, HEADER, "toc_stored_len");
  if (at + len <= b.length) b.writeUInt32LE(crc32c(b.subarray(at, at + len)), placeOf(HEADER, "toc_crc32c"));
  return b;
}

/** `entry3.wire_kind=0e` puts bytes over others, `names:4-2+6162` takes 2 away and puts others there. */
export function readChange(pack: Buffer, s: string): Change {
  const got = /^([^=-]+)(?:=(.+)|-(\d+)(?:\+(.+))?)$/.exec(s);
  if (!got) throw new Error(`this is no change: ${s}`);
  const bytes = unhex(got[2] ?? got[4] ?? "-", pack);
  return { at: placed(pack, got[1]), cut: got[2] ? bytes.length : Number(got[3]), bytes };
}
const told = (c: Change, pack: Buffer): string => (c.cut === c.bytes.length ? `${c.at}=${hex(c.bytes, pack)}` : `${c.at}-${c.cut}${c.bytes.length ? `+${hex(c.bytes, pack)}` : ""}`);

const ABOUT = `# Made by broken.ts from broken.txt. Never change it by hand: \`bun packages/assets/vectors/broken.ts\`.
# Broken packs, and what a reader of \`.patty\` has to say of each (ADR 0099). packages/assets/src/patty_hostile_tests.blood reads them.
# One to a line, its words apart by a space.
#
#   whole NAME FROM ASSETS CHANGES
#       FROM      \`v1\` for the pack that patty_v1.txt has under the same name, \`-\` for nothing, or as below
#       ASSETS    the hash of each asset in the order of the table, \`-\` for one that only hides another, or \`none\`
#   broken ID FROM VERDICT CHANGES ABOUT
#       FROM      the pack, further up, that the changes are made to
#       VERDICT   why it is refused, both as a pack of the game and as one that did not come with it. Or \`ok:\` and a letter for each asset:
#                 \`=\` is that of the whole pack, \`g\` that too but only in a pack of the game, \`x\` cannot be read, and \`-\` hides another
#       ABOUT     what is wrong with it, up to the end of the line
#
# CHANGES are apart by commas, or \`-\` for none: AT=BYTES puts bytes over others, AT-N+BYTES takes N away and puts others there. All
# places count from FROM as it was. BYTES are as in patty_v1.txt, and N@AT is N bytes of FROM.
`;

/** What patty_broken_v1.txt has to be. */
export function make(): string {
  const packs = new Map([...wholes()].map(([name, w]) => [name, w.bytes]));
  const out = [...wholes()].map(([name, { bytes, like }]) => {
    const from = (like && packs.get(like)) ?? Buffer.alloc(0);
    return `whole ${name} ${like ?? "-"} ${assetsOf(bytes)} ${like === "v1" ? "-" : told({ at: 0, cut: from.length, bytes }, from)}`;
  });
  readFileSync(CHANGES, "utf8").split("\n").forEach((line, i) => {
    if (!line || line.startsWith("#")) return;
    try {
      const [id, from, verdict, changes, ...about] = line.split(" ");
      const pack = packs.get(from);
      if (!pack) throw new Error(`there is no pack ${from} before this one`);
      if (packs.has(id)) throw new Error(`there is a pack ${id} already`);
      if (!about.length) throw new Error("it does not say what it is about");
      const crc = placeOf(HEADER, "toc_crc32c"), list = changes.split(",").map(c => readChange(pack, c)), own = list.some(c => c.at <= crc && crc < c.at + c.cut);
      const broken = changed(pack, list, !own);
      packs.set(id, broken);
      // The readers' tests only put bytes in their places, so the checksum is a change too.
      const sum = broken.subarray(crc, crc + 4);
      if (!own && broken.length >= sizeOf(HEADER) && !sum.equals(pack.subarray(crc, crc + 4))) {
        const k = list.findIndex(c => c.at > crc);
        list.splice(k < 0 ? list.length : k, 0, { at: crc, cut: 4, bytes: sum });
      }
      if (!changed(pack, list, false).equals(broken)) throw new Error("the changes do not make the same pack");
      out.push(`broken ${id} ${from} ${verdict} ${list.map(c => told(c, pack)).join(",")} ${about.join(" ")}`);
    } catch (e) {
      throw new Error(`${CHANGES}:${i + 1}: ${(e as Error).message}`);
    }
  });
  return `${ABOUT}${out.join("\n")}\n`;
}

if (import.meta.main) {
  const { check } = parseArgs({ options: { check: { type: "boolean" } } }).values;
  const text = make();
  if (check) checkMade(text);
  else writeFileSync(MADE, text);
  console.log(`${text.match(/^whole /gm)!.length} whole packs and ${text.match(/^broken /gm)?.length ?? 0} broken ones, ${text.length} bytes`);
}

/** Stops when the file is not what this script makes. */
function checkMade(text: string): void {
  if (readFileSync(MADE, "utf8") !== text) fail(`${MADE} is not what its script makes: bun packages/assets/vectors/broken.ts`);
}
