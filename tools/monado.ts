#!/usr/bin/env bun
/**
 * Builds what tools/openxr.test.ts needs, in a folder of its own outside of the repository, without root and without installing anything:
 * Monado, an OpenXR runtime, with its simulated devices, and the validation layers of Vulkan and OpenXR. Takes about 3 minutes.
 *
 *     bun tools/monado.ts            (into SAUSAGE_OPENXR, or ~/.cache/sausage-openxr)
 *
 * It is for Ubuntu 24.04 on x86-64, as the few development packages that Monado wants besides an ordinary desktop's come from there. They are
 * downloaded and unpacked, never installed. clang, cmake, ninja, git, pkg-config and python3 have to be there, and the headers of Vulkan, X11,
 * xcb, udev and libusb. Another system whose own packages have all that can build the same sources by the same flags.
 */
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readFileSync, readdirSync, rmSync, symlinkSync, writeFileSync } from "node:fs";
import { homedir } from "node:os";
import { join } from "node:path";
import { capture, fail, run } from "./lib/run";

const HOME = process.env.SAUSAGE_OPENXR ?? join(homedir(), ".cache/sausage-openxr");
const ROOT = join(HOME, "root"), USR = join(ROOT, "usr"), LIB = join(USR, "lib/x86_64-linux-gnu"), SYSTEM = "/usr/lib/x86_64-linux-gnu";
/** Where the parts are once they are built. */
export const MONADO = {
  home: HOME,
  runtime: join(HOME, "build/monado/openxr_monado-dev.json"),
  service: join(HOME, "build/monado/src/xrt/targets/service/monado-service"),
  libraries: LIB,
  vulkanLayers: join(USR, "share/vulkan/explicit_layer.d"),
  openxrValidation: join(HOME, "build/xr-layers/src/api_layers/libXrApiLayer_core_validation.so"),
};
export const monadoIsBuilt = (): boolean => [MONADO.runtime, MONADO.service, MONADO.vulkanLayers, MONADO.openxrValidation].every(p => existsSync(p));

// Name, version and SHA-256 of the file.
const PACKAGES = [
  ["glslang-tools", "15.1.0-2~ubuntu0.24.04.2", "8767bba0e4cc781a5de0da3e662f656664cc3b8de2399aef6755bac61137727e"],
  ["libeigen3-dev", "3.4.0-4build0.1", "56c05756bd5bf1e7d1c30ea545786a51684b3c796f8289b20cc803b2f1e6f754"],
  ["libx11-xcb-dev", "2:1.8.7-1ubuntu0.1", "466b007445b569a120ac33f68a1200d9013978b153e563a7970b57b23bb9ba0e"],
  ["libxcb-randr0-dev", "1.15-1ubuntu2", "cb3aaccc2d7252a1b48e7010a479f52798408c56216287319b6218ee8294e969"],
  ["libxcb-render0-dev", "1.15-1ubuntu2", "73eebcba4a6366cd3b1088f7c1f36d136cfbb3d5f396a2955f3929c6f3a995cc"],
  ["vulkan-validationlayers", "1.3.275.0-1", "3f5e9b53fbaabe32d770d3608912c04a33b8683385df9a5472fe062c16850746"],
];
// Where it comes from, the tag, and the commit that the tag has to be.
const SOURCES = {
  monado: ["https://gitlab.freedesktop.org/monado/monado.git", "v25.1.0", "3b450e37b624f5edea366492ee2d267d673a35aa"],
  "openxr-sdk-source": ["https://github.com/KhronosGroup/OpenXR-SDK-Source.git", "release-1.1.67", "6afb1ee7c8bb0b7421560842c923929e266bb5bd"],
};

function unpack(): void {
  const debs = join(HOME, "debs");
  mkdirSync(debs, { recursive: true });
  for (const [name, version, sha256] of PACKAGES) {
    const file = join(debs, `${name}.deb`);
    if (!existsSync(file)) {
      // It is checked against the archive's own signed list, and then against this one.
      const into = join(debs, `${name}.new`);
      mkdirSync(into, { recursive: true });
      run(["apt-get", "download", `${name}=${version}`], { cwd: into, echo: true });
      run(["mv", join(into, readdirSync(into)[0]), file]);
      rmSync(into, { recursive: true });
    }
    const got = createHash("sha256").update(readFileSync(file)).digest("hex");
    if (got !== sha256) fail(`${file} is another file than ${name} ${version}: its SHA-256 is ${got}, not ${sha256}`);
    run(["dpkg-deb", "-x", file, ROOT]);
  }
  const link = (to: string, at: string) => { rmSync(at, { force: true }); symlinkSync(to, at); };
  link("glslang", join(USR, "bin/glslangValidator"));
  // The links that point at libraries, and headers that name each other, are there for a system where the package was installed.
  for (const name of ["libX11-xcb.so.1", "libxcb-randr.so.0", "libxcb-render.so.0"]) link(join(SYSTEM, name), join(LIB, name.replace(/\.\d+$/, "")));
  for (const name of readdirSync("/usr/include/xcb")) if (!existsSync(join(USR, "include/xcb", name))) link(join("/usr/include/xcb", name), join(USR, "include/xcb", name));
  for (const dir of [join(LIB, "pkgconfig"), join(USR, "share/pkgconfig")])
    for (const name of readdirSync(dir)) writeFileSync(join(dir, name), readFileSync(join(dir, name), "utf8").replace(/^prefix=.*$/m, `prefix=${USR}`));
}

function source(name: keyof typeof SOURCES): string {
  const dir = join(HOME, "src", name), [url, tag, commit] = SOURCES[name];
  if (!existsSync(dir)) run(["git", "-c", "advice.detachedHead=false", "clone", "--quiet", "--depth", "1", "--branch", tag, url, dir], { echo: true });
  const got = capture(["git", "-C", dir, "rev-parse", "HEAD"]);
  if (got !== commit) fail(`${dir} is at ${got}, not at ${commit}, which ${tag} was: delete the folder and run this again, or look into why the tag moved`);
  return dir;
}

const env = { PATH: `${join(USR, "bin")}:${process.env.PATH}`, LD_LIBRARY_PATH: LIB, PKG_CONFIG_PATH: [join(LIB, "pkgconfig"), join(USR, "share/pkgconfig")].join(":") };
function build(name: string, from: string, flags: string[], targets: string[]): void {
  const into = join(HOME, "build", name);
  run(["cmake", "-S", from, "-B", into, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo", ...flags], { env, echo: true });
  run(["nice", "ninja", "-C", into, ...targets], { env, echo: true });
}

function monado(): void {
  const dir = source("monado");
  // Its simulated devices take commands over TCP from anyone, unless it is told to listen to this machine alone.
  const hub = join(dir, "src/xrt/drivers/remote/r_hub.c"), text = readFileSync(hub, "utf8");
  if (!text.includes("htonl(INADDR_LOOPBACK)")) {
    if (!text.includes("htonl(INADDR_ANY)")) fail(`${hub} has no INADDR_ANY to change`);
    writeFileSync(hub, text.replace("htonl(INADDR_ANY)", "htonl(INADDR_LOOPBACK)"));
  }
  build("monado", dir, [
    "-DBUILD_TESTING=OFF", "-DXRT_FEATURE_STEAMVR_PLUGIN=OFF", "-DXRT_MODULE_MONADO_GUI=OFF", "-DXRT_FEATURE_SERVICE_SYSTEMD=OFF",
    `-DEigen3_DIR=${join(USR, "share/eigen3/cmake")}`, `-DCMAKE_PREFIX_PATH=${USR}`, ...["EXE", "SHARED", "MODULE"].map(k => `-DCMAKE_${k}_LINKER_FLAGS=-L${LIB}`),
  ], []);
}

function validation(): void {
  // Only the layer is built. The library for X's video modes is for a program of its tests, and anything that exists will do.
  build("xr-layers", source("openxr-sdk-source"), [
    "-DBUILD_TESTS=OFF", "-DBUILD_CONFORMANCE_TESTS=OFF", "-DBUILD_LOADER=OFF", "-DBUILD_API_LAYERS=ON", "-DBUILD_WITH_SYSTEM_JSONCPP=OFF",
    `-DX11_Xxf86vm_LIB=${join(SYSTEM, "libX11.so")}`, "-DX11_Xxf86vm_INCLUDE_PATH=/usr/include",
  ], ["XrApiLayer_core_validation"]);
}

if (import.meta.main) {
  if (process.platform !== "linux" || process.arch !== "x64") fail("this builds Monado on Linux for x86-64 only");
  if (process.getuid?.() === 0) fail("do not run this as root: nothing here needs it");
  mkdirSync(HOME, { recursive: true });
  unpack();
  monado();
  validation();
  if (!monadoIsBuilt()) fail("something is missing after the build");
  console.log(`ok: Monado ${SOURCES.monado[1]} is in ${HOME}`);
}
