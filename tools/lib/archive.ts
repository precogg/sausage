/**
 * Writes the archives of a release (ADR 0104): the same files give the same bytes on each machine, so nothing of the clock, the
 * user or the disk is in them. Only files, without folders of their own, as `sausage toolchain install` makes those itself.
 */
import { crc32, deflateRawSync, gzipSync } from "node:zlib";

export type Entry = { name: string; bytes: Uint8Array; run?: boolean };

/** What `packages/cli/src/archive.blood` takes at most. */
export const LIMITS = { files: 20_000, bytes: 512 * 1024 * 1024, name: 400 };

/** The same rule as `is_portable` in packages/cli/src/vendor.blood: one file below a folder, on every system. */
export function isPortable(path: string): boolean {
  return /^[\x20-\x7e]+$/.test(path) && !/[\\:*?"<>|]/.test(path) && path.split("/").every((part) => part !== "" && !/[. ]$/.test(part) && !/^(con|prn|aux|nul|com[1-9]|lpt[1-9])$/i.test(part.split(".")[0].trim()));
}

/** Sorted by name, or an error that names what an installer would refuse. */
export function checked(entries: Entry[]): Entry[] {
  const files = new Map<string, string>();
  const folders = new Map<string, string>();
  let bytes = 0;
  for (const { name, bytes: b } of entries) {
    if (!isPortable(name)) throw new Error(`this name does not work on every system: ${JSON.stringify(name)}`);
    if (name.length > LIMITS.name) throw new Error(`this name is too long: ${name}`);
    const key = name.toLowerCase();
    if (files.has(key)) throw new Error(`two files have one place: ${files.get(key)} and ${name}`);
    files.set(key, name);
    bytes += b.length;
    const parts = name.split("/");
    for (let i = 1; i < parts.length; i++) {
      const folder = parts.slice(0, i).join("/");
      const before = folders.get(folder.toLowerCase());
      if (before !== undefined && before !== folder) throw new Error(`two folders differ only in capitals: ${before} and ${folder}`);
      folders.set(folder.toLowerCase(), folder);
    }
  }
  for (const [key, name] of files) if (folders.has(key)) throw new Error(`a file is in the place of a folder: ${name}`);
  if (files.size > LIMITS.files || bytes > LIMITS.bytes) throw new Error(`${files.size} files of ${bytes} bytes are more than an installer takes`);
  return [...entries].sort((a, b) => (a.name < b.name ? -1 : 1));
}

/** USTAR, which every `tar` reads. It has 100 bytes for a name, and 155 more for the folders in front of it. */
function tarHeader({ name, bytes, run }: Entry): Buffer {
  let [folder, file] = ["", name];
  if (name.length > 100) {
    const cut = name.indexOf("/", name.length - 101);
    if (cut < 0 || cut > 155) throw new Error(`tar has no room for this name: ${name}`);
    [folder, file] = [name.slice(0, cut), name.slice(cut + 1)];
  }
  const h = Buffer.alloc(512);
  const octal = (n: number, at: number, length: number) => h.write(`${n.toString(8).padStart(length - 1, "0")}\0`, at, "latin1");
  h.write(file, 0, "latin1");
  octal(run ? 0o755 : 0o644, 100, 8);
  octal(0, 108, 8);
  octal(0, 116, 8);
  octal(bytes.length, 124, 12);
  octal(0, 136, 12);
  h.write("        0", 148, "latin1");
  h.write("ustar\0" + "00", 257, "latin1");
  h.write(folder, 345, "latin1");
  h.write(`${h.reduce((sum, b) => sum + b, 0).toString(8).padStart(6, "0")}\0 `, 148, "latin1");
  return h;
}

export function tarGz(entries: Entry[]): Buffer {
  const parts: Uint8Array[] = [];
  for (const e of checked(entries)) parts.push(tarHeader(e), e.bytes, Buffer.alloc((512 - (e.bytes.length % 512)) % 512));
  parts.push(Buffer.alloc(1024));
  const packed = gzipSync(Buffer.concat(parts), { level: 9 });
  // zlib writes the system that it was built for into the tenth byte. 255 is "unknown".
  packed[9] = 255;
  return packed;
}

/** 1980-01-01, midnight: the first day that a zip can tell. */
const ZIP_DATE = 0x0021;

export function zip(entries: Entry[]): Buffer {
  const [local, central]: [Uint8Array[], Uint8Array[]] = [[], []];
  let at = 0;
  const sorted = checked(entries);
  // More would need Zip64.
  if (sorted.length > 65_534) throw new Error(`${sorted.length} files are more than a zip holds`);
  for (const { name, bytes, run } of sorted) {
    const [file, packed] = [Buffer.from(name, "latin1"), deflateRawSync(bytes, { level: 9 })];
    const both = Buffer.alloc(26);
    both.writeUInt16LE(20, 0);
    both.writeUInt16LE(8, 4);
    both.writeUInt16LE(ZIP_DATE, 8);
    both.writeUInt32LE(crc32(bytes), 10);
    both.writeUInt32LE(packed.length, 14);
    both.writeUInt32LE(bytes.length, 18);
    both.writeUInt16LE(file.length, 22);
    local.push(Buffer.from("PK\x03\x04", "latin1"), both, file, packed);
    const head = Buffer.alloc(46);
    head.write("PK\x01\x02", 0, "latin1");
    // Made on Unix, so that its `tar` and `unzip` take the rights from here.
    head.writeUInt16LE((3 << 8) | 20, 4);
    both.copy(head, 6);
    head.writeUInt32LE(((0o100000 | (run ? 0o755 : 0o644)) << 16) >>> 0, 38);
    head.writeUInt32LE(at, 42);
    central.push(head, file);
    at += 30 + file.length + packed.length;
  }
  const size = central.reduce((n, b) => n + b.length, 0);
  const end = Buffer.alloc(22);
  end.write("PK\x05\x06", 0, "latin1");
  end.writeUInt16LE(sorted.length, 8);
  end.writeUInt16LE(sorted.length, 10);
  end.writeUInt32LE(size, 12);
  end.writeUInt32LE(at, 16);
  return Buffer.concat([...local, ...central, end]);
}
