#!/usr/bin/env python3
"""Fetch and build the pinned static C/C++ dependencies, then stage them where the Ring 2 packages link them.

    tools/build_deps.py                 SDL3, JoltPhysics, ENet, stb_vorbis and the Jolt shim
    tools/build_deps.py --shim-only     only the Jolt shim, after editing packages/jolt/csrc
    tools/build_deps.py --shadercross   the shader compiler, needed only to edit shaders/

Sources, builds and installs live in vendor/. Every step is skipped while its pin and flags are unchanged.
"""

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PACKAGES = ROOT / "packages"
VENDOR = ROOT / "vendor"
SRC = VENDOR / "src"
BUILD = VENDOR / "build"
INSTALL = VENDOR / "install"

# Commits, not tags: a tag can be moved.
PINS = {
    "SDL": ("https://github.com/libsdl-org/SDL.git", "4efb4a0d95e8187a77f2574d197e6843e483c5bf"),  # release-3.4.22
    "JoltPhysics": ("https://github.com/jrouwe/JoltPhysics.git", "cf16769bb0ede9c45d57d06068ff0689e9702f5c"),  # v5.7.0
    "enet": ("https://github.com/lsalzman/enet.git", "dc48f76192d0bf144f507c26625d2c6f4a106108"),  # v1.3.9
    "stb": ("https://github.com/nothings/stb.git", "21866938dc8288aec83f31bb02e655a0d3847cd7"),  # stb_vorbis 1.25, public domain or MIT
    # HLSL -> SPIR-V/DXIL/MSL. No tagged releases yet.
    "SDL_shadercross": ("https://github.com/libsdl-org/SDL_shadercross.git", "45ffcfb83004651755c816c196666d0d7456ee63"),
}

# Blood links against the MSVC ABI on Windows, so MinGW's gcc cannot build these there.
WINDOWS = sys.platform == "win32"
CC, CXX, AR = ("clang-cl", "clang-cl", "llvm-ar") if WINDOWS else ("gcc", "g++", "ar")


def lib_name(name: str) -> str:
    return f"{name}.lib" if WINDOWS else f"lib{name}.a"


SDL_LIB = lib_name("SDL3-static" if WINDOWS else "SDL3")

CMAKE_COMMON = [
    "-DCMAKE_BUILD_TYPE=Release",
    f"-DCMAKE_C_COMPILER={CC}",
    f"-DCMAKE_CXX_COMPILER={CXX}",
    "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
]
# A new Visual Studio's STL turns down the Clang releases before it, though they compile what Jolt uses.
STL_FLAGS = ["-DCMAKE_CXX_FLAGS_INIT=/D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH"] if WINDOWS else []
JOLT_FLAGS = [
    *STL_FLAGS,
    "-DTARGET_UNIT_TESTS=OFF",
    "-DTARGET_HELLO_WORLD=OFF",
    "-DTARGET_PERFORMANCE_TEST=OFF",
    "-DTARGET_SAMPLES=OFF",
    "-DTARGET_VIEWER=OFF",
    "-DENABLE_ALL_WARNINGS=OFF",
    "-DINTERPROCEDURAL_OPTIMIZATION=OFF",
    "-DDOUBLE_PRECISION=OFF",
    "-DJPH_PROFILE_ENABLED=OFF",
    "-DJPH_DEBUG_RENDERER=OFF",
    "-DGENERATE_DEBUG_SYMBOLS=OFF",
    "-DUSE_STATIC_MSVC_RUNTIME_LIBRARY=OFF",
]
SDL_FLAGS = [
    "-DSDL_SHARED=OFF",
    "-DSDL_STATIC=ON",
    "-DSDL_TESTS=OFF",
    "-DSDL_EXAMPLES=OFF",
    "-DSDL_INSTALL_TESTS=OFF",
    "-DSDL_X11_XSCRNSAVER=OFF",
]
SHADERCROSS_FLAGS = [
    "-DSDLSHADERCROSS_VENDORED=ON",
    "-DSDLSHADERCROSS_SHARED=OFF",
    "-DSDLSHADERCROSS_STATIC=ON",
    "-DSDLSHADERCROSS_CLI_STATIC=ON",
    "-DSDLSHADERCROSS_SPIRVCROSS_SHARED=OFF",
    "-DSDLSHADERCROSS_INSTALL=OFF",
    "-DCMAKE_BUILD_RPATH=$ORIGIN/../lib",
]
ENET_FLAGS = [
    "-O2", "-fPIC",
    "-DHAS_FCNTL=1", "-DHAS_POLL=1", "-DHAS_GETADDRINFO=1",
    "-DHAS_GETNAMEINFO=1", "-DHAS_GETHOSTBYNAME_R=1", "-DHAS_GETHOSTBYADDR_R=1",
    "-DHAS_INET_PTON=1", "-DHAS_INET_NTOP=1", "-DHAS_MSGHDR_FLAGS=1",
    "-DHAS_SOCKLEN_T=1",
]
if WINDOWS:
    ENET_FLAGS = ["/O2", "/MD"]  # enet's win32.c needs no HAS_* answers


def run(cmd: list[str], cwd: Path | None = None) -> None:
    print(f"+ {' '.join(cmd)}", flush=True)
    subprocess.run(cmd, cwd=cwd, check=True)


def fetch(name: str) -> Path:
    url, commit = PINS[name]
    dst = SRC / name
    if not (dst / ".git").exists():
        dst.mkdir(parents=True, exist_ok=True)
        run(["git", "init", "--quiet"], cwd=dst)
        run(["git", "remote", "add", "origin", url], cwd=dst)
    head = subprocess.run(["git", "rev-parse", "--verify", "--quiet", "HEAD"], cwd=dst, capture_output=True, text=True)
    if head.stdout.strip() != commit:
        run(["git", "fetch", "--depth", "1", "origin", commit], cwd=dst)
        run(["git", "checkout", "--quiet", "--detach", commit], cwd=dst)
    return dst


class Step:
    """One dependency's build, skipped when `output` exists and was built from the same pin and flags."""

    def __init__(self, name: str, output: Path, flags: list[str]) -> None:
        self.name, self.output = name, output
        self.key = hashlib.sha256("\n".join([PINS[name][1], *flags]).encode()).hexdigest()
        self.stamp = INSTALL / "stamps" / name

    def fresh(self) -> bool:
        ok = self.output.exists() and self.stamp.exists() and self.stamp.read_text() == self.key
        if ok:
            print(f"[ok] {self.name} is up to date", flush=True)
        return ok

    def done(self) -> None:
        self.stamp.parent.mkdir(parents=True, exist_ok=True)
        self.stamp.write_text(self.key)


def cmake(src: Path, name: str, flags: list[str], target: str | None = None) -> Path:
    bdir = BUILD / name
    run(["cmake", "-S", str(src), "-B", str(bdir), "-G", "Ninja", *flags, f"-DCMAKE_PREFIX_PATH={INSTALL}", f"-DCMAKE_INSTALL_PREFIX={INSTALL}"])
    run(["cmake", "--build", str(bdir), "--parallel", *(["--target", target] if target else [])])
    return bdir


def build_with_cmake(name: str, lib: str, flags: list[str], subdir: str = ".") -> None:
    flags = CMAKE_COMMON + flags
    step = Step(name, INSTALL / "lib" / lib, flags)
    if step.fresh():
        return
    bdir = cmake(fetch(name) / subdir, name, flags)
    run(["cmake", "--install", str(bdir)])
    step.done()


def build_enet() -> None:
    step = Step("enet", INSTALL / "lib" / lib_name("enet"), ENET_FLAGS)
    if step.fresh():
        return
    src, bdir = fetch("enet"), BUILD / "enet"
    bdir.mkdir(parents=True, exist_ok=True)
    objs = []
    for c in sorted(src.glob("*.c")):
        if WINDOWS and c.name == "unix.c":
            continue  # POSIX only; win32.c takes its place
        obj = bdir / f"{c.stem}.o"
        run([CC, "-c", *ENET_FLAGS, f"-I{src / 'include'}", str(c), "-o", str(obj)])
        objs.append(str(obj))
    step.output.parent.mkdir(parents=True, exist_ok=True)
    step.output.unlink(missing_ok=True)
    run([AR, "rcs", str(step.output), *objs])
    copy_tree(src / "include" / "enet", INSTALL / "include" / "enet")
    step.done()


def fetch_stb() -> None:
    """One file, which packages/audio compiles."""
    step = Step("stb", INSTALL / "include" / "stb_vorbis.c", [])
    if step.fresh():
        return
    shutil.copy2(fetch("stb") / "stb_vorbis.c", step.output)
    step.done()


def add_windows_sdk_to_path() -> None:
    """DXC's build calls mc.exe, which is on PATH only in a Visual Studio prompt."""
    if shutil.which("mc"):
        return
    kits = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Windows Kits" / "10" / "bin"
    found = sorted(kits.glob("10.*/x64/mc.exe"), key=lambda p: [int(n) for n in p.parts[-3].split(".")])
    if not found:
        sys.exit("mc.exe not found; install a Windows 10 or 11 SDK with the Visual Studio Installer")
    os.environ["PATH"] += os.pathsep + str(found[-1].parent)


def build_shadercross() -> None:
    """Opt-in: this compiles DXC, a fork of clang."""
    flags = CMAKE_COMMON + STL_FLAGS + SHADERCROSS_FLAGS
    exe = INSTALL / "bin" / ("shadercross.exe" if WINDOWS else "shadercross")
    step = Step("SDL_shadercross", exe, flags)
    if step.fresh():
        return
    if WINDOWS:
        add_windows_sdk_to_path()
    src = fetch("SDL_shadercross")
    run(["git", "submodule", "update", "--init", "--recursive", "--depth", "1"], cwd=src)
    bdir = cmake(src, "SDL_shadercross", flags, target="shadercross")
    exe.parent.mkdir(parents=True, exist_ok=True)
    dxc = bdir / "external" / "DirectXShaderCompiler"
    if WINDOWS:  # which looks for libraries next to the program
        for lib in (dxc / "bin").glob("dx*.dll"):
            shutil.copy2(lib, exe.parent / lib.name)
    for lib in (dxc / "lib").glob("libdxcompiler.so*"):
        shutil.copy2(lib, INSTALL / "lib" / lib.name)
    shutil.copy2(bdir / exe.name, exe)
    step.done()


def build_jolt_shim() -> None:
    """Through CMake, so the shim gets the exact ABI defines Jolt was built with. Ninja skips it when unchanged."""
    if not (INSTALL / "lib" / lib_name("Jolt")).exists():
        sys.exit("JoltPhysics is not built yet: run tools/build_deps.py without --shim-only first")
    bdir = cmake(PACKAGES / "jolt" / "csrc", "jolt_shim", CMAKE_COMMON + STL_FLAGS)
    shutil.copy2(bdir / lib_name("jolt_shim"), INSTALL / "lib" / lib_name("jolt_shim"))


def copy_tree(src: Path, dst: Path) -> None:
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(src, dst)


def stage(package: str, libs: list[Path], headers: str | None = None) -> None:
    """Into the package's own vendor/: Blood refuses a Link path that leaves the package."""
    vendor = PACKAGES / package / "vendor"
    (vendor / "lib").mkdir(parents=True, exist_ok=True)
    for lib in libs:
        # SDL's static library has another name on Windows; the manifests say SDL3 everywhere.
        shutil.copy2(lib, vendor / "lib" / lib.name.replace("SDL3-static", "SDL3"))
    if headers:
        copy_tree(INSTALL / "include" / headers, vendor / "include" / headers)


def gcc_archive(name: str) -> Path:
    path = Path(subprocess.check_output(["g++", f"-print-file-name={name}"], text=True).strip())
    if not path.is_absolute():
        sys.exit(f"g++ has no {name}; install the static C++ runtime (libstdc++-dev)")
    return path


def stage_jolt() -> None:
    libs = [INSTALL / "lib" / lib_name("Jolt"), INSTALL / "lib" / lib_name("jolt_shim")]
    if sys.platform.startswith("linux"):
        # Archives, so a shipped game does not need the player's libstdc++.
        libs += [gcc_archive("libstdc++.a"), gcc_archive("libgcc_eh.a")]
    stage("jolt", libs)


def stage_audio() -> None:
    stage("audio", [INSTALL / "lib" / SDL_LIB], headers="SDL3")
    shutil.copy2(INSTALL / "include" / "stb_vorbis.c", PACKAGES / "audio" / "vendor" / "include" / "stb_vorbis.c")


def main() -> None:
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    only = args.add_mutually_exclusive_group()
    only.add_argument("--shim-only", action="store_true")
    only.add_argument("--shadercross", action="store_true")
    opts = args.parse_args()

    if opts.shim_only:
        build_jolt_shim()
        stage_jolt()
        return
    build_with_cmake("SDL", SDL_LIB, SDL_FLAGS)
    if opts.shadercross:
        build_shadercross()
        return
    build_enet()
    fetch_stb()
    build_with_cmake("JoltPhysics", lib_name("Jolt"), JOLT_FLAGS, subdir="Build")
    build_jolt_shim()
    stage("net", [INSTALL / "lib" / lib_name("enet")], headers="enet")
    stage("sdl3", [INSTALL / "lib" / SDL_LIB], headers="SDL3")
    stage_audio()
    stage_jolt()
    print("\nNative dependencies are built and staged.")


if __name__ == "__main__":
    main()
