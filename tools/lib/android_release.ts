/**
 * What a release for Android is held to, without a device (ADR 0120, slice 4): its key, that it installs over the one before, and that a
 * crash in it gets its names back. Part of tools/android_proof.ts. All keys are made in a folder that goes away with this process.
 */
import { existsSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { fail } from "./run";

/** A folder for keys, gone when the script ends, however it does. */
export function keyFolder(): string {
  const dir = mkdtempSync(join(tmpdir(), "sausage-keys-"));
  process.on("exit", () => rmSync(dir, { recursive: true, force: true }));
  for (const s of ["SIGINT", "SIGTERM", "SIGHUP"] as const) process.on(s, () => process.exit(1));
  return dir;
}

/** `bin` has the NDK's programs, `tools` the SDK's. Of `env` the builds get all. */
export type Places = { cli: string; game: string; out: string; bin: string; tools: string; keys: string; env: Record<string, string | undefined> };
type Said = { ok: boolean; text: string };

export async function proveRelease(p: Places): Promise<void> {
  const secrets = ["own", "other", "wrong"].map((x) => `${x}-${crypto.randomUUID()}`);
  const toml = join(p.game, "sausage.toml");
  const usual = readFileSync(toml, "utf8");
  process.on("exit", () => { if (readFileSync(toml, "utf8") !== usual) writeFileSync(toml, usual); });
  const version = (n: number) => writeFileSync(toml, usual.replace(/^version_code = \d+$/m, `version_code = ${n}`));
  const own = { SAUSAGE_ANDROID_KEYSTORE: join(p.keys, "own.keystore"), SAUSAGE_ANDROID_KEY_ALIAS: "own", SAUSAGE_ANDROID_KEYSTORE_PASSWORD: secrets[0] };
  const other = { SAUSAGE_ANDROID_KEYSTORE: join(p.keys, "other.keystore"), SAUSAGE_ANDROID_KEY_ALIAS: "other", SAUSAGE_ANDROID_KEYSTORE_PASSWORD: secrets[1] };
  const debug = { SAUSAGE_ANDROID_KEYSTORE: join(p.keys, "debug.keystore"), SAUSAGE_ANDROID_KEY_ALIAS: "androiddebugkey", SAUSAGE_ANDROID_KEYSTORE_PASSWORD: "android" };

  // Whoever is on this machine can read the arguments of each process. `seen` counts those of apksigner, so that looking in vain shows.
  let seen = 0;
  const look = () => {
    for (const pid of readdirSync("/proc")) {
      if (!/^\d+$/.test(pid)) continue;
      let line = "";
      try { line = readFileSync(`/proc/${pid}/cmdline`, "utf8"); } catch { continue; }
      if (line.includes("apksigner.jar\0sign")) seen++;
      if (secrets.some((s) => line.includes(s))) fail(`a password is in the list of processes: ${line.replaceAll("\0", " ").slice(0, 60)}...`);
    }
  };
  async function told(cmd: string[], more: Record<string, string> = {}): Promise<Said> {
    const r = Bun.spawn(cmd, { cwd: p.game, env: { ...p.env, ...more }, stdout: "pipe", stderr: "pipe" });
    const watch = setInterval(look, 25);
    const [out, err, code] = await Promise.all([new Response(r.stdout).text(), new Response(r.stderr).text(), r.exited]);
    clearInterval(watch);
    const text = `${out}${err}`;
    if (secrets.some((s) => text.includes(s))) fail(`${cmd[1]} tells a password`);
    return { ok: code === 0, text };
  }
  async function good(cmd: string[], more?: Record<string, string>): Promise<string> {
    const r = await told(cmd, more);
    if (!r.ok) fail(`${cmd.join(" ")}\n${r.text}`);
    return r.text;
  }
  async function refused(why: string, apk: string, args: string[], more?: Record<string, string>): Promise<string> {
    const r = await told([p.cli, "build", "--target", "quest", "--release", "-o", apk, ...args], more);
    if (r.ok || !r.text.includes(`error[${why}]`)) fail(`expected ${why}, and got:\n${r.text}`);
    if (existsSync(apk)) fail(`${why}, and yet ${apk} is there`);
    return r.text;
  }
  const build = (apk: string, more: Record<string, string>, ...args: string[]) => good([p.cli, "build", "--target", "quest", "--release", "-o", apk, ...args], more);

  for (const k of [own, other])
    await good(["keytool", "-genkeypair", "-keystore", k.SAUSAGE_ANDROID_KEYSTORE, "-storepass:env", "SAUSAGE_ANDROID_KEYSTORE_PASSWORD", "-alias", k.SAUSAGE_ANDROID_KEY_ALIAS, "-keyalg", "RSA", "-validity", "10000", "-dname", `CN=Proof ${k.SAUSAGE_ANDROID_KEY_ALIAS}`], k);

  // 1. Two versions with one key. The SDK's tools say what is in them, and not the command that made them.
  const [first, second, stranger] = ["update_1", "update_2", "other_key"].map((x) => join(p.out, `${x}.apk`));
  for (const apk of [first, second, stranger]) rmSync(apk, { force: true });
  version(1);
  await build(first, own);
  version(2);
  const over = await build(second, own, "--over", first);
  if (!over.includes(`it installs over ${first}, which has version_code 1 and the same key`)) fail(over);
  const facts = async (apk: string) => {
    const certs = await good([join(p.tools, "apksigner"), "verify", "--print-certs", apk]);
    const badging = await good([join(p.tools, "aapt2"), "dump", "badging", apk]);
    if (badging.includes("application-debuggable")) fail(`${apk} can be debugged`);
    return { sha: /SHA-256 digest: ([0-9a-f]{64})/.exec(certs)?.[1] ?? fail(certs), name: /certificate DN: (.*)/.exec(certs)?.[1], id: /name='([^']+)'/.exec(badging)?.[1], code: Number(/versionCode='(\d+)'/.exec(badging)?.[1]) };
  };
  const [a, b] = [await facts(first), await facts(second)];
  if (a.sha !== b.sha || a.id !== b.id || a.code !== 1 || b.code !== 2 || a.name !== "CN=Proof own") fail(JSON.stringify([a, b]));
  version(3);
  await build(stranger, other);
  if ((await facts(stranger)).sha === a.sha) fail("two keys have one certificate");

  // 2. What may not go out.
  const none = join(p.keys, "none.apk");
  await refused("android.other_key", none, ["--over", second], other);
  await refused("android.debug_key", none, [], debug);
  await refused("android.no_key", none, []);
  const wrong = await refused("android.tool_failed", none, [], { ...own, SAUSAGE_ANDROID_KEYSTORE_PASSWORD: secrets[2] });
  if (!wrong.includes("keystore password was incorrect")) fail(wrong);
  for (const code of [1, 2]) {
    version(code);
    if (!(await refused("android.version_not_raised", none, ["--over", second], own)).includes("version_code = 3")) fail("no way out is told");
  }
  if (seen < 3) fail(`apksigner was seen ${seen} times among the processes, so nothing is known of its arguments`);
  console.log(`release: versions 1 and 2 have the key ${a.sha.slice(0, 12)}..., and the second installs over the first as far as its key, id and version go; another key, a debug key, no key and a version that is not higher are refused; no password was in an argument or a message`);

  // 3. The library in the APK has no names, and the symbols beside it are its own.
  const symbols = join(p.out, "update_2.symbols/libgame.so");
  const inside = join(p.keys, "inside");
  await good(["unzip", "-o", "-q", second, "lib/arm64-v8a/libgame.so", "-d", inside]);
  const notes = async (so: string) => await good([join(p.bin, "llvm-readelf"), "-SnW", so]);
  const [bare, whole] = [await notes(join(inside, "lib/arm64-v8a/libgame.so")), await notes(symbols)];
  const idOf = (x: string) => /Build ID: ([0-9a-f]{40})/.exec(x)?.[1] ?? fail("no build id");
  const id = idOf(bare);
  if (id !== idOf(whole)) fail("the symbols beside the APK are of another library");
  if (/\.(symtab|debug_\w+) /.test(bare) || !/\.eh_frame /.test(bare)) fail(`not stripped, or without what a device needs to walk the stack:\n${bare}`);
  if (!/\.symtab /.test(whole) || !/\.debug_line /.test(whole)) fail("no names or no lines in the symbols");

  // 4. A tombstone with addresses of that library. Names are held against the library's own table, and lines against words in the source.
  const source = readFileSync(join(p.game, "mistake/src/mistake.blood"), "utf8").split("\n");
  const table = await good([join(p.bin, "llvm-nm"), "--print-size", "--defined-only", symbols]);
  const at = (mark: string) => {
    const m = new RegExp(`^([0-9a-f]+) ([0-9a-f]+) [tT] .*${mark}.*$`, "m").exec(table) ?? fail(`no ${mark} in the library`);
    return { from: parseInt(m[1], 16), size: parseInt(m[2], 16) };
  };
  const lineOf = (words: string) => source.findIndex((l) => l.endsWith(`// ${words}`)) + 1 || fail(`no "${words}" in mistake.blood`);
  const spots = [
    { fn: at("mistake\\.pick"), name: "mistake.pick", line: lineOf("the wrong index") },
    { fn: at("mistake\\.poke"), name: "mistake.poke", line: lineOf("the wrong address") },
    { fn: at("ANativeActivity_onCreate"), name: "ANativeActivity_onCreate", line: 0 },
  ];
  const lines = [" *** *** *** *** ***", `pid: 77, tid: 78, name: sausage game  >>> ${a.id} <<<`, "signal 11 (SIGSEGV), code 1 (SEGV_MAPERR), fault addr 0x0000000000000010", "backtrace:"];
  const frames: { name: string }[] = [];
  for (const s of spots) for (let pc = s.fn.from; pc < s.fn.from + s.fn.size && pc < s.fn.from + 400; pc += 4) {
    lines.push(`      #${String(frames.length).padStart(2, "0")} pc ${pc.toString(16).padStart(16, "0")}  /data/app/~~x==/${a.id}-y==/base.apk!libgame.so (offset 0x4000) (BuildId: ${id})`);
    frames.push(s);
  }
  lines.push(`      #${frames.length} pc 00000000000526f4  /apex/com.android.runtime/lib64/bionic/libc.so (abort+164) (BuildId: 5b8e0f4c)`);
  const log = join(p.out, "crash.txt");
  writeFileSync(log, lines.map((l) => `01-01 10:00:00.123    77    78 F DEBUG   : ${l}\n`).join(""));
  type Place = { name: string; file: string; line: number; inlined: boolean };
  const crash = JSON.parse(await good([p.cli, "--json", "crash", log, "--symbols", join(p.out, "update_2.symbols")])) as { app: string; frames: { places: Place[]; told: string }[] };
  if (crash.app !== a.id || crash.frames.length !== frames.length + 1 || crash.frames.at(-1)!.told !== "abort+164") fail(JSON.stringify(crash).slice(0, 2000));
  frames.forEach((f, i) => { if (crash.frames[i].places.at(-1)?.name !== f.name) fail(`frame ${i} is ${JSON.stringify(crash.frames[i])} and not ${f.name}`); });
  for (const s of spots.slice(0, 2)) if (!crash.frames.some((f, i) => frames[i] === s && f.places.some((x) => x.file === "mistake/src/mistake.blood" && x.line === s.line))) fail(`no address of ${s.name} is at line ${s.line}`);

  // 5. Those of another build, which is the debug one of the same code.
  const strange = await told([p.cli, "crash", log, "--symbols", join(p.out, "debug.symbols")]);
  if (strange.ok || !strange.text.includes("error[android.other_symbols]") || !strange.text.includes(id)) fail(strange.text);
  console.log(`crash: ${frames.length} addresses of the stripped library became the names and lines of the code by build id ${id.slice(0, 12)}..., and the symbols of another build were refused`);
  writeFileSync(toml, usual);
}
