/**
 * What can be shown of the Android target without a device (ADR 0120). Needs ANDROID_HOME with the NDK, a JDK, and clang.
 * The run on a device is in examples/sandbox_android/README.md. This never starts `adb`, and signs with keys of its own under build/.
 */
import { cpSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { fail, ROOT } from "./lib/run";

const sdk = process.env.ANDROID_HOME ?? process.env.ANDROID_SDK_ROOT ?? fail("set ANDROID_HOME");
const newest = (dir: string) => join(dir, readdirSync(dir).filter((x) => /^[\d.]+$/.test(x)).sort(Bun.semver.order).at(-1) ?? fail(`nothing in ${dir}`));
const bin = join(newest(join(sdk, "ndk")), "toolchains/llvm/prebuilt/linux-x86_64");
const tools = newest(join(sdk, "build-tools"));
const out = join(ROOT, "build/android_proof");
mkdirSync(out, { recursive: true });
const env = { ...process.env, ANDROID_HOME: sdk, ANDROID_USER_HOME: join(out, "user") };

function run(cmd: string[], { cwd = ROOT, more = {}, ok = true } = {}): string {
  const r = Bun.spawnSync(cmd, { cwd, env: { ...env, ...more }, stdout: "pipe", stderr: "pipe", timeout: 600_000 });
  const said = `${r.stdout}${r.stderr}`;
  if ((r.exitCode === 0) !== ok) fail(`${cmd.join(" ")}\n${said}\nended with ${r.signalCode ?? r.exitCode}`);
  return said;
}
function need(said: string, ...parts: (string | RegExp)[]): void {
  for (const p of parts) if (typeof p === "string" ? !said.includes(p) : !p.test(said)) fail(`no ${p} in:\n${said}`);
}

// 1. The callbacks, with stand-ins for the system. The NDK's headers need a few words that only its own libc has.
const host = join(ROOT, "packages/android_host");
const inc = join(out, "inc");
rmSync(inc, { recursive: true, force: true });
mkdirSync(join(inc, "sys"), { recursive: true });
cpSync(join(bin, "sysroot/usr/include/android"), join(inc, "android"), { recursive: true });
cpSync(join(bin, "sysroot/usr/include/jni.h"), join(inc, "jni.h"));
writeFileSync(join(inc, "sys/system_properties.h"), "#pragma once\n#define PROP_VALUE_MAX 92\nint __system_property_get(const char *, char *);\n");
writeFileSync(join(out, "activity_here.c"), readFileSync(join(host, "csrc/activity.c"), "utf8").replace(/dlopen\("lib\w+\.so", RTLD_NOW\)/g, "dlopen(NULL, RTLD_NOW)"));
const words = ["_GNU_SOURCE", "__ANDROID__", "__ANDROID_API__=35", "__INTRODUCED_IN(x)=", "__BEGIN_DECLS=", "__END_DECLS=", "__NDK_FPABI__=", "__RENAME_IF_FILE_OFFSET64(x)="].map((x) => `-D${x}`);
const java = new Set<string>();
for (const sanitizer of ["", "thread", "address,undefined"]) {
  const exe = join(out, `activity_${sanitizer.split(",")[0] || "plain"}`);
  const files = [join(host, "tests/activity.c"), join(out, "activity_here.c"), join(host, "csrc/queue.c"), join(host, "csrc/log.c"), join(host, "csrc/input.c"), join(host, "csrc/system.c")];
  run(["clang", "-g", "-w", "-rdynamic", ...words, `-I${inc}`, `-I${join(host, "csrc")}`, ...(sanitizer ? [`-fsanitize=${sanitizer}`] : []), "-o", exe, ...files, "-lpthread", "-ldl"]);
  const said = run([exe]);
  need(said, "30 windows went, none was used after that");
  for (const m of said.matchAll(/^java (\S+) (\S+) (\S+)$/gm)) java.add(m.slice(1).join(" "));
  if (/Sanitizer|runtime error/.test(said)) fail(said);
  if (!sanitizer) need(run([exe, "fault"], { ok: false }), "7 sausage: the game stopped with a fault: made on purpose");
}
console.log("activity: 30 windows went and came in 3 activities, also under the thread and address sanitizers, and a fault is in the log");

// The system's classes have no source here, but the SDK has their signatures: a wrong letter in one would only show on a device.
const platforms = join(sdk, "platforms");
for (const level of ["android-32", "android-34", "android-36"]) {
  const jar = join(platforms, level, "android.jar");
  if (!existsSync(jar)) { console.log(`no ${level} here to look up what is asked of Java`); continue; }
  const asked = [...java].map((x) => x.split(" ").map((w) => w.replace("android/app/NativeActivity", "android/content/Context")));
  const classes = [...new Set(asked.map((a) => a[0].replaceAll("/", ".")))];
  const sections = run(["javap", "-s", "-cp", jar, ...classes]).split("Compiled from ");
  for (const [owner, name, type] of asked) {
    const dotted = owner.replaceAll("/", ".");
    const section = sections.find((x) => x.includes(`class ${dotted.replaceAll("$", ".")} `) || x.includes(`class ${dotted} `)) ?? fail(`${level} has no ${dotted}`);
    const ok = name === "<init>" ? section.includes(`descriptor: ${type}`) : new RegExp(`[ .]${name}\\([^\n]*\n +descriptor: ${type.replace(/[()[$/]/g, "\\$&")}(\n|$)`).test(section);
    if (!ok) fail(`${level}: ${dotted} has no ${name}${type}`);
  }
}
if (java.size < 15) fail(`only ${java.size} methods were asked for`);
console.log(`java: ${java.size} methods are in the SDK as they are called, and a throw in any call is got over`);

// 2. The APKs of the example, looked at by the SDK's own tools and not by the command that made them.
const cli = join(ROOT, process.platform === "win32" ? "build/sausage.exe" : "build/sausage");
if (!process.argv.includes("--no-cli")) run(["blood", "build", "packages/cli", "-o", cli]);
const game = join(ROOT, "examples/sandbox_android");
const store = join(out, "release.keystore");
if (!existsSync(store))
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
  need(run([join(tools, "aapt2"), "dump", "xmltree", "--file", "AndroidManifest.xml", apk]), /hasCode\(\w+\)=false/, /extractNativeLibs\(\w+\)=false/, '"android.app.lib_name"');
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
console.log("Not shown here: that it runs. See examples/sandbox_android/README.md for the run on a headset.");
