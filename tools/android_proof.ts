/**
 * What can be shown of the Android target without a device (ADR 0120): the host's C against stand-ins, the APKs, a release with
 * its key, symbols and crashes, the sandbox's packs, saves and picture on this machine, and the APKs of a new game and of
 * examples/sandbox_touch (ADR 0122). Needs ANDROID_HOME with the NDK, a JDK, and clang. `--host` stops after the C, and `--apps` makes only
 * the APKs of the last two. The runs on a device are in examples/sandbox_android/README.md and examples/sandbox_touch/README.md. This never starts `adb`, and signs with keys of its own, which it
 * deletes at the end.
 */
import { cpSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { proveApps } from "./lib/android_apps";
import { keyFolder, proveRelease } from "./lib/android_release";
import { fail, ROOT } from "./lib/run";

const sdk = process.env.ANDROID_HOME ?? process.env.ANDROID_SDK_ROOT ?? fail("set ANDROID_HOME");
const newest = (dir: string) => join(dir, readdirSync(dir).filter((x) => /^[\d.]+$/.test(x)).sort(Bun.semver.order).at(-1) ?? fail(`nothing in ${dir}`));
const bin = join(newest(join(sdk, "ndk")), "toolchains/llvm/prebuilt/linux-x86_64");
const tools = newest(join(sdk, "build-tools"));
const out = join(ROOT, "build/android_proof");
mkdirSync(out, { recursive: true });
const env = { ...process.env, ANDROID_HOME: sdk, ANDROID_USER_HOME: "" };

function run(cmd: string[], { cwd = ROOT, more = {}, ok = true } = {}): string {
  const r = Bun.spawnSync(cmd, { cwd, env: { ...env, ...more }, stdout: "pipe", stderr: "pipe", timeout: 600_000 });
  const said = `${r.stdout}${r.stderr}`;
  if ((r.exitCode === 0) !== ok) fail(`${cmd.join(" ")}\n${said}\nended with ${r.signalCode ?? r.exitCode}`);
  return said;
}
function need(said: string, ...parts: (string | RegExp)[]): void {
  for (const p of parts) if (typeof p === "string" ? !said.includes(p) : !p.test(said)) fail(`no ${p} in:\n${said}`);
}

const game = join(ROOT, "examples/sandbox_android");
const app = join(out, "app");
// `--compare FILE`: how far the picture that a device has written is from this machine's. Needs a run without it before.
const asked = process.argv.indexOf("--compare");
if (asked > 0) {
  const r = Bun.spawnSync([app, "--compare", resolve(process.argv[asked + 1] ?? fail("--compare FILE"))], { cwd: game, stdout: "inherit", stderr: "inherit" });
  process.exit(r.exitCode ?? 1);
}

const keys = (env.ANDROID_USER_HOME = keyFolder());
const cli = join(ROOT, process.platform === "win32" ? "build/sausage.exe" : "build/sausage");
const buildCli = () => { if (!process.argv.includes("--no-cli")) run(["blood", "build", "packages/cli", "-o", cli]); };
if (process.argv.includes("--apps")) {
  buildCli();
  await proveApps({ cli, out, bin: join(bin, "bin"), tools, env });
  process.exit(0);
}

// 1. The callbacks, with stand-ins for the system. The NDK's headers need a few words that only its own libc has.
const host = join(ROOT, "packages/android_host");
const inc = join(out, "inc");
rmSync(inc, { recursive: true, force: true });
mkdirSync(join(inc, "sys"), { recursive: true });
cpSync(join(bin, "sysroot/usr/include/android"), join(inc, "android"), { recursive: true });
cpSync(join(bin, "sysroot/usr/include/jni.h"), join(inc, "jni.h"));
writeFileSync(join(inc, "sys/system_properties.h"), "#pragma once\n#define PROP_VALUE_MAX 92\nint __system_property_get(const char *, char *);\n");
for (const name of ["activity", "packs"]) writeFileSync(join(out, `${name}_here.c`), readFileSync(join(host, `csrc/${name}.c`), "utf8").replace(/dlopen\("lib\w+\.so", RTLD_NOW\)/g, "dlopen(NULL, RTLD_NOW)"));
const words = ["_GNU_SOURCE", "__ANDROID__", "__ANDROID_API__=35", "__INTRODUCED_IN(x)=", "__BEGIN_DECLS=", "__END_DECLS=", "__NDK_FPABI__=", "__RENAME_IF_FILE_OFFSET64(x)="].map((x) => `-D${x}`);
const java = new Set<string>();
for (const sanitizer of ["", "thread", "address,undefined"]) {
  const exe = join(out, `activity_${sanitizer.split(",")[0] || "plain"}`);
  const compile = (to: string, files: string[]) =>
    run(["clang", "-g", "-w", "-rdynamic", ...words, `-I${inc}`, `-I${join(host, "csrc")}`, ...(sanitizer ? [`-fsanitize=${sanitizer}`] : []), "-o", to, ...files, "-lpthread", "-ldl"]);
  compile(exe, [join(host, "tests/activity.c"), join(out, "activity_here.c"), join(host, "csrc/queue.c"), join(host, "csrc/log.c"), join(host, "csrc/input.c"), join(host, "csrc/system.c")]);
  if (sanitizer !== "thread") {
    compile(`${exe}_packs`, [join(host, "tests/packs.c"), join(out, "packs_here.c")]);
    const told = run([`${exe}_packs`]);
    need(told, "20 packs opened and closed, a compressed one refused, no file left open");
    if (/Sanitizer|runtime error/.test(told)) fail(told);
  }
  const said = run([exe]);
  need(said, "30 windows went, none was used after that");
  for (const m of said.matchAll(/^java (\S+) (\S+) (\S+)$/gm)) java.add(m.slice(1).join(" "));
  if (/Sanitizer|runtime error/.test(said)) fail(said);
  if (!sanitizer) need(run([exe, "fault"], { ok: false }), "7 sausage: the game stopped with a fault: made on purpose");
}
console.log("activity: 30 windows went and came in 3 activities, also under the thread and address sanitizers, and a fault is in the log");

// The system's classes have no source here, but the SDK has their signatures: a wrong letter in one would only show on a device.
const platforms = join(sdk, "platforms");
for (const level of ["android-32", "android-33", "android-34", "android-35", "android-36"]) {
  const jar = join(platforms, level, "android.jar");
  if (!existsSync(jar)) { console.log(`no ${level} here to look up what is asked of Java`); continue; }
  const asked = [...java].map((x) => x.split(" ").map((w) => w.replace("android/app/NativeActivity", "android/content/Context")));
  const classes = [...new Set(asked.map((a) => a[0].replaceAll("/", ".")))];
  const sections = run(["javap", "-s", "-cp", jar, ...classes]).split("Compiled from ");
  for (const [owner, name, type] of asked) {
    const dotted = owner.replaceAll("/", ".");
    const section = sections.find((x) => ["class", "interface"].some((w) => x.includes(`${w} ${dotted.replaceAll("$", ".")} `) || x.includes(`${w} ${dotted} `))) ?? fail(`${level} has no ${dotted}`);
    // A field has no parentheses, neither in its type nor behind its name.
    const ok = name === "<init>" ? section.includes(`descriptor: ${type}`) : new RegExp(`[ .]${name}${type.startsWith("(") ? "\\([^\n]*" : ";"}\n +descriptor: ${type.replace(/[()[$/]/g, "\\$&")}(\n|$)`).test(section);
    if (!ok) fail(`${level}: ${dotted} has no ${name}${type}`);
  }
}
if (java.size < 15) fail(`only ${java.size} methods were asked for`);
console.log(`java: ${java.size} methods are in the SDK as they are called, and a throw in any call is got over`);
if (process.argv.includes("--host")) process.exit(0);

// 2. The APKs of the example, looked at by the SDK's own tools and not by the command that made them.
buildCli();
const store = join(keys, "release.keystore");
run(["keytool", "-genkeypair", "-keystore", store, "-storepass", "proof-only", "-alias", "proof", "-keyalg", "RSA", "-validity", "10000", "-dname", "CN=Proof"]);
const key = { SAUSAGE_ANDROID_KEYSTORE: store, SAUSAGE_ANDROID_KEY_ALIAS: "proof", SAUSAGE_ANDROID_KEYSTORE_PASSWORD: "proof-only" };
run([cli, "sync"], { cwd: game });
for (const release of [false, true]) {
  const apk = join(out, release ? "release.apk" : "debug.apk");
  rmSync(apk, { force: true });
  const made = run([cli, "build", "--target", "quest", ...(release ? ["--release"] : []), "-o", apk], { cwd: game, more: release ? key : {} });
  need(made, release ? "signed with the key proof" : "which a store refuses");
  const badging = run([join(tools, "aapt2"), "dump", "badging", apk]);
  need(badging, "package: name='com.example.sandbox_android' versionCode='1' versionName='0.1.0'", /minSdkVersion:'32'/, "targetSdkVersion:'34'", "native-code: 'arm64-v8a'", "launchable-activity: name='android.app.NativeActivity'", /application-icon-640:/);
  if (badging.includes("application-debuggable") === release) fail(badging);
  need(run([join(tools, "aapt2"), "dump", "xmltree", "--file", "AndroidManifest.xml", apk]), /hasCode\(\w+\)=false/, /extractNativeLibs\(\w+\)=false/, /enableOnBackInvokedCallback\(\w+\)=false/, '"android.app.lib_name"');
  need(run([join(tools, "zipalign"), "-c", "-v", "-P", "16", "4", apk]), "Verification successful");
  need(run([join(tools, "apksigner"), "verify", "--print-certs", apk]), release ? "CN=Proof" : "CN=Android Debug");
  const names = run(["unzip", "-v", apk]);
  need(names, /Stored .*lib\/arm64-v8a\/libgame\.so/, /Stored .*assets\/boot\.patty/, "assets/licenses/bgpu-LICENSE", "assets/licenses/baudio-LICENSE", "assets/licenses/blood.txt");
  if (names.includes("classes.dex")) fail("there is Java in it");
  run(["unzip", "-o", "-q", apk, "lib/arm64-v8a/libgame.so", "-d", out]);
  const elf = run([join(bin, "bin/llvm-readelf"), "-lW", "--dyn-syms", "-d", join(out, "lib/arm64-v8a/libgame.so")]);
  need(elf, /FUNC +GLOBAL DEFAULT +\d+ ANativeActivity_onCreate/);
  for (const line of elf.split("\n").filter((l) => /^ +LOAD /.test(l))) if (!/0x4000$/.test(line.trim())) fail(`not aligned to 16 KB: ${line}`);
  const needed = [...elf.matchAll(/\(NEEDED\).*\[(.+)\]/g)].map((m) => m[1]);
  console.log(`${release ? "release" : "debug"}: ${(Bun.file(apk).size / 1e6).toFixed(1)} MB, needs ${needed.join(", ")}`);
}
await proveRelease({ cli, game, out, bin: join(bin, "bin"), tools, keys, env });
await proveApps({ cli, out, bin: join(bin, "bin"), tools, env });

// 3. What the app does with its packs and saves, by the same code on this machine. A zip says where each file begins.
function places(apk: string): string[] {
  const b = readFileSync(apk);
  const end = b.lastIndexOf(Buffer.from("PK\x05\x06", "latin1"));
  const out: string[] = [];
  for (let at = b.readUInt32LE(end + 16), left = b.readUInt16LE(end + 10); left > 0; left--) {
    const [method, bytes, name_len, more, note, from] = [b.readUInt16LE(at + 10), b.readUInt32LE(at + 24), b.readUInt16LE(at + 28), b.readUInt16LE(at + 30), b.readUInt16LE(at + 32), b.readUInt32LE(at + 42)];
    const name = b.toString("utf8", at + 46, at + 46 + name_len);
    if (name.endsWith(".patty")) {
      if (method !== 0) fail(`${name} is compressed in ${apk}`);
      out.push(`${name.slice("assets/".length, -".patty".length)}:${from + 30 + b.readUInt16LE(from + 26) + b.readUInt16LE(from + 28)}:${bytes}`);
    }
    at += 46 + name_len + more + note;
  }
  return out;
}
run(["blood", "build", "app", "-o", app], { cwd: game });
console.log(run([app], { cwd: game }).trim());
const shot = join(out, "shot.png");
run([app, "--shot", shot], { cwd: game });
need(run([app, "--compare", shot], { cwd: game }), "0 of 57600 pixels differ");

// 150 MB that do not pack, for this machine and for the run on a device.
const ballast = join(game, "assets/ballast");
const big = join(out, "big.apk");
try {
  mkdirSync(ballast, { recursive: true });
  for (let i = 0; i < 30; i++) {
    const some = new Uint8Array(5_000_000);
    for (let at = 0; at < some.length; at += 65536) crypto.getRandomValues(some.subarray(at, at + 65536));
    writeFileSync(join(ballast, `${i}.data.bin`), some);
  }
  run([cli, "build", "--target", "quest", "-o", big], { cwd: game });
} finally {
  rmSync(ballast, { recursive: true, force: true });
  run([cli, "cook"], { cwd: game });
}
for (const apk of [join(out, "debug.apk"), big]) console.log(run([app, "--packs", apk, ...places(apk)], { cwd: game }).trim());

// The same app with a pack that is compressed, which the host has to refuse on a device.
const small = join(out, "compressed.apk");
const parts = join(out, "parts");
rmSync(parts, { recursive: true, force: true });
run(["unzip", "-o", "-q", join(out, "debug.apk"), "assets/base.patty", "-d", parts]);
cpSync(join(out, "debug.apk"), `${small}.next`);
run(["jar", "-uMf", `${small}.next`, "-C", parts, "assets/base.patty"]);
run([join(tools, "zipalign"), "-P", "16", "-f", "4", `${small}.next`, small]);
run([join(tools, "apksigner"), "sign", "--ks", join(keys, "debug.keystore"), "--ks-pass", "pass:android", "--v4-signing-enabled", "false", small]);
rmSync(`${small}.next`);
need(run(["unzip", "-v", small]), /Defl.*assets\/base\.patty/, /Stored .*assets\/boot\.patty/, /Stored .*libgame\.so/);

// A save that was told of is there, whenever the program is killed.
const saves = join(out, "saves");
rmSync(saves, { recursive: true, force: true });
let last = 0;
for (let round = 1; round <= 20; round++) {
  const p = Bun.spawn([app, "--save", saves], { stdout: "pipe", stderr: "inherit" });
  setTimeout(() => p.kill("SIGKILL"), 60 + Math.random() * 80);
  const told = Number((await new Response(p.stdout).text()).split("\n").slice(0, -1).at(-1) ?? last);
  await p.exited;
  const kept = JSON.parse(run([app, "--kept", saves]));
  // One more may have been written and not been told.
  if (kept.writes < told || kept.writes > told + 1 || kept.starts < 1) fail(`round ${round}: told ${told}, kept ${JSON.stringify(kept)}`);
  last = kept.writes;
}
console.log(`saves: killed 20 times while it wrote, and the last of ${last} saves was whole each time`);
console.log("Not shown here: that it runs. See examples/sandbox_android/README.md for the run on a headset.");
