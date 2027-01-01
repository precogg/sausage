/**
 * The apps for fingers, without a device (ADR 0122, slice 7): a new game of `sausage new --android` and examples/sandbox_touch as APKs, and
 * what their manifests tell each version of Android about Back and about turning. Part of tools/android_proof.ts.
 */
import { appendFileSync, mkdirSync, rmSync } from "node:fs";
import { join } from "node:path";
import { fail, ROOT } from "./run";

type Places = { cli: string; out: string; bin: string; tools: string; env: Record<string, string | undefined> };

/** The number of `android:screenOrientation` in a manifest: userLandscape and userPortrait. */
const LANDSCAPE = 11;

export async function proveApps(p: Places): Promise<void> {
  async function run(cmd: string[], cwd = ROOT): Promise<string> {
    const r = Bun.spawn(cmd, { cwd, env: p.env, stdout: "pipe", stderr: "pipe" });
    const [out, err, code] = await Promise.all([new Response(r.stdout).text(), new Response(r.stderr).text(), r.exited]);
    if (code !== 0) fail(`${cmd.join(" ")}\n${out}${err}\nended with ${code}`);
    return `${out}${err}`;
  }
  async function build(cwd: string, name: string, target: string, want: { sdk: number; back: boolean; turned?: number }): Promise<void> {
    const apk = join(p.out, `${name}.apk`);
    rmSync(apk, { force: true });
    await run([p.cli, "build", "--target", target, "-o", apk], cwd);
    const [badging, tree] = await Promise.all([
      run([join(p.tools, "aapt2"), "dump", "badging", apk]),
      run([join(p.tools, "aapt2"), "dump", "xmltree", "--file", "AndroidManifest.xml", apk]),
      run([join(p.tools, "apksigner"), "verify", apk]),
      run([join(p.tools, "zipalign"), "-c", "-P", "16", "4", apk]),
      run(["unzip", "-o", "-q", apk, "lib/arm64-v8a/libgame.so", "-d", join(p.out, name)]),
    ]);
    if (!badging.includes(`targetSdkVersion:'${want.sdk}'`)) fail(`${name}: not for ${want.sdk}\n${badging}`);
    const back = /enableOnBackInvokedCallback\(\w+\)=(\w+)/.exec(tree)?.[1];
    if (back !== (want.back ? "false" : undefined)) fail(`${name}: the manifest says ${back} about Back\n${tree}`);
    const turned = /screenOrientation\(\w+\)=(\d+)/.exec(tree)?.[1];
    if (turned !== want.turned?.toString()) fail(`${name}: the manifest says ${turned} about turning\n${tree}`);
    // Else a turn would end the activity, and the round with it.
    const changes = Number(/configChanges\(\w+\)=(0x[0-9a-f]+)/.exec(tree)?.[1] ?? 0);
    for (const [name, bit] of [["orientation", 0x80], ["screenSize", 0x400], ["density", 0x1000]] as const) if (!(changes & bit)) fail(`${name}: ${name} starts the activity again`);
    const names = await run([join(p.bin, "llvm-readelf"), "--dyn-syms", "-W", join(p.out, name, "lib/arm64-v8a/libgame.so")]);
    if (!/FUNC +GLOBAL DEFAULT +\d+ ANativeActivity_onCreate/.test(names)) fail(`${name}: Android finds no start in it`);
    console.log(`${name}: ${(Bun.file(apk).size / 1e6).toFixed(1)} MB for Android ${want.sdk}`);
  }

  async function template(): Promise<void> {
    const home = join(p.out, "new");
    rmSync(home, { recursive: true, force: true });
    mkdirSync(home, { recursive: true });
    await run([p.cli, "new", "orchard", "--android"], home);
    const game = join(home, "orchard");
    // An SDK before 33 does not know the word for Back, and would refuse the manifest.
    appendFileSync(join(game, "sausage.toml"), '\n[targets.older]\npackage = "android_app"\nplatform = "android"\n[targets.older.android]\nid = "com.example.older"\nversion_code = 1\ntarget_sdk = 32\norientation = "landscape"\n');
    await build(game, "template", "phone", { sdk: 36, back: true });
    await build(game, "template_32", "older", { sdk: 32, back: false, turned: LANDSCAPE });
  }
  async function sandbox(): Promise<void> {
    const game = join(ROOT, "examples/sandbox_touch");
    await run([p.cli, "sync"], game);
    await build(game, "sandbox_touch", "phone", { sdk: 36, back: true });
  }
  await Promise.all([template(), sandbox()]);
}
