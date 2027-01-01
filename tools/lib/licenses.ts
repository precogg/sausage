/** The licence texts that go beside a game (ADR 0074), each read from the pinned source of its library. */
import { readFileSync, readdirSync } from "node:fs";
import { join } from "node:path";
import { ROOT, fail } from "./run";
import type { Dependency } from "./sources";

const read = (...path: string[]) => readFileSync(join(...path), "utf8").replaceAll("\r\n", "\n").trim();

/** The first comment near the top of a file that names a copyright, without its stars and slashes; "" when there is none. */
export function notice(text: string): string {
  const top = text.replaceAll("\r\n", "\n");
  for (const m of top.matchAll(/\/\*([\s\S]*?)\*\/|(?:^[ \t]*\/\/.*\n?)+/gm)) {
    if (m.index > 3000) return "";
    if (!/copyright/i.test(m[0])) continue;
    const lines = (m[1] ?? m[0]).split("\n").map((l) => l.replace(/^\s*(?:\/\/+|\*+(?!\w))?/, "").replace(/^ /, "").trimEnd());
    return lines.filter((l) => l === "" || !/^[\s=*/-]+$/.test(l)).join("\n").trim();
  }
  return "";
}

function files(dir: string): string[] {
  return readdirSync(dir, { withFileTypes: true, recursive: true })
    .filter((e) => e.isFile())
    .map((e) => join(e.parentPath, e.name).slice(dir.length + 1).replaceAll("\\", "/"))
    .sort();
}

/** Notices, each with the files it came from. */
type Notices = Map<string, string[]>;
const add = (found: Notices, said: string, file: string) => found.set(said, [...(found.get(said) ?? []), file]);
const listed = (found: Notices) => [...found].map(([said, from]) => `${"-".repeat(78)}\n${from.join("\n")}\n\n${said}`).join("\n\n");

/** The notices at the top of the C files in a folder of a source, but for those that `leave_out` matches by path or by text. */
function noticesIn(src: string, folder: string, leave_out: { path?: RegExp; text?: RegExp } = {}): Notices {
  const found: Notices = new Map();
  for (const file of files(join(src, folder))) {
    if (!/\.(c|cc|cpp|h|m|S)$/.test(file) || leave_out.path?.test(file)) continue;
    const said = notice(read(src, folder, file));
    if (said && !leave_out.text?.test(said)) add(found, said, `${folder}/${file}`);
  }
  return found;
}

/** What SDL's license does not cover: code of others inside of it, by the notices in its files. A new pin brings its own. */
function insideSdl(src: string): string {
  // Tools and tests of hidapi, and systems that no game of ours runs on.
  const left_out = /(^|\/)(testgui|hidtest|m4|test|android|ios|netbsd|qnx|ngage|psp|vita|ps2|n3ds|emscripten|haiku|riscos|openvr)\//;
  const found = noticesIn(src, "src", { path: left_out, text: /Sam Lantinga/ });
  for (const file of files(join(src, "wayland-protocols"))) {
    const said = /<copyright>([\s\S]*?)<\/copyright>/.exec(read(src, "wayland-protocols", file))?.[1];
    if (said) add(found, said.split("\n").map((l) => l.trim()).join("\n").trim(), `wayland-protocols/${file}`);
  }
  // Those whose terms are in a file of their own, or at the end.
  add(found, read(src, "src/video/yuv2rgb/LICENSE"), "src/video/yuv2rgb");
  add(found, read(src, "src/hidapi/LICENSE-orig.txt"), "src/hidapi, which leaves the choice of three licences; this is the one taken");
  for (const [file, mark] of [["src/video/stb_image.h", "This software is available under 2 licenses"], ["src/video/miniz.h", "This is free and unencumbered software"]]) {
    const text = read(src, file);
    const at = text.lastIndexOf(mark);
    if (at < 0) fail(`${file} of SDL no longer has its terms at the end; see tools/lib/licenses.ts`);
    add(found, text.slice(at).replace(/\*\/[\s\S]*$/, "").trim(), file);
  }
  if (found.size < 10) fail(`only ${found.size} notices found inside SDL; see tools/lib/licenses.ts`);
  return listed(found);
}

/** The same for libsodium. Its SHA-512, which the seal uses, and its scrypt are BSD: their notices have to come along. */
function insideSodium(src: string): string {
  const found = noticesIn(src, "src/libsodium");
  for (const file of ["crypto_hash/sha512/cp/hash_sha512_cp.c", "crypto_pwhash/scryptsalsa208sha256/crypto_scrypt.h"]) {
    if (![...found.values()].flat().includes(`src/libsodium/${file}`)) fail(`no notice found in ${file} of libsodium; see tools/lib/licenses.ts`);
  }
  return listed(found);
}

/** By dependency: the text, from the folder of its source. */
export const LICENSES: Record<Dependency, (src: string) => string> = {
  SDL: (src) => `SDL3 (https://libsdl.org)\n\n${read(src, "LICENSE.txt")}\n\nSDL has code of others in it, with these notices:\n\n${insideSdl(src)}\n`,
  JoltPhysics: (src) => `Jolt Physics (https://github.com/jrouwe/JoltPhysics)\n\n${read(src, "LICENSE")}\n`,
  enet: (src) => `ENet (http://enet.bespin.org)\n\n${read(src, "LICENSE")}\n`,
  // Its LICENSE is a comment of C.
  sodium: (src) => `libsodium (https://libsodium.org)\n\n${notice(read(src, "LICENSE"))}\n\nlibsodium has code of others in it, with these notices:\n\n${insideSodium(src)}\n`,
  stb: (src) => `stb_vorbis (https://github.com/nothings/stb)\n\n${read(src, "LICENSE")}\n`,
  opus: (src) => `Opus (https://opus-codec.org)\n\n${read(src, "COPYING")}\n`,
  openxr: (src) => `OpenXR loader (https://github.com/KhronosGroup/OpenXR-SDK)\nCopyright (c) 2017-2026 The Khronos Group Inc. and others\n\n${read(src, "LICENSE")}\n\n${"-".repeat(78)}\nThe loader has JsonCpp (https://github.com/open-source-parsers/jsoncpp) in it, with this notice:\n\n${read(src, "src/external/jsoncpp/LICENSE")}\n`,
};

/** The C++ runtime that Linux games have in them is the compiler's own, so its text is in the repository. */
export const GCC_LICENSE = join(ROOT, "tools/licenses/gcc-runtime.txt");
