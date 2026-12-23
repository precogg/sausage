#!/usr/bin/env python3
"""Fetch and build pinned static C/C++ dependencies (SDL3, JoltPhysics, ENet) into vendor/."""

import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
VENDOR = ROOT / "vendor"
SRC = VENDOR / "src"
BUILD = VENDOR / "build"
INSTALL = VENDOR / "install"

DEPS = {
    "SDL": ("https://github.com/libsdl-org/SDL.git", "release-3.4.22"),
    "JoltPhysics": ("https://github.com/jrouwe/JoltPhysics.git", "v5.7.0"),
    "enet": ("https://github.com/lsalzman/enet.git", "v1.3.9"),
}

# Shader compiler (HLSL -> SPIR-V/DXIL/MSL), a build tool for tools/build_shaders.py. No tagged releases yet, so pin a commit.
SHADERCROSS = ("https://github.com/libsdl-org/SDL_shadercross.git", "45ffcfb83004651755c816c196666d0d7456ee63")


def run(cmd: list[str], cwd: Path | None = None) -> None:
    print(f"+ {' '.join(cmd)}", flush=True)
    subprocess.run(cmd, cwd=cwd, check=True)


def fetch(name: str, url: str, tag: str) -> Path:
    dst = SRC / name
    if (dst / ".git").exists():
        print(f"[ok] {name} already cloned at {dst}", flush=True)
        return dst
    dst.parent.mkdir(parents=True, exist_ok=True)
    run(["git", "clone", "--depth", "1", "--branch", tag, url, str(dst)])
    return dst


def build_jolt(src: Path) -> None:
    lib = INSTALL / "lib" / "libJolt.a"
    if lib.exists():
        print(f"[ok] Jolt already built at {lib}", flush=True)
        return
    bdir = BUILD / "jolt"
    run([
        "cmake", "-S", str(src / "Build"), "-B", str(bdir), "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=gcc",
        "-DCMAKE_CXX_COMPILER=g++",
        "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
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
        "-DUSE_STATIC_MSVC_RUNTIME_LIBRARY=OFF",
        f"-DCMAKE_INSTALL_PREFIX={INSTALL}",
    ])
    run(["cmake", "--build", str(bdir), "--parallel"])
    run(["cmake", "--install", str(bdir)])


def build_sdl3(src: Path) -> None:
    lib = INSTALL / "lib" / "libSDL3.a"
    if lib.exists():
        print(f"[ok] SDL3 already built at {lib}", flush=True)
        return
    bdir = BUILD / "sdl3"
    run([
        "cmake", "-S", str(src), "-B", str(bdir), "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=gcc",
        "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
        "-DSDL_SHARED=OFF",
        "-DSDL_STATIC=ON",
        "-DSDL_TESTS=OFF",
        "-DSDL_EXAMPLES=OFF",
        "-DSDL_INSTALL_TESTS=OFF",
        "-DSDL_X11_XSCRNSAVER=OFF",
        f"-DCMAKE_INSTALL_PREFIX={INSTALL}",
    ])
    run(["cmake", "--build", str(bdir), "--parallel"])
    run(["cmake", "--install", str(bdir)])


def build_enet(src: Path) -> None:
    lib = INSTALL / "lib" / "libenet.a"
    if lib.exists():
        print(f"[ok] ENet already built at {lib}", flush=True)
        return
    bdir = BUILD / "enet"
    bdir.mkdir(parents=True, exist_ok=True)
    inc = src / "include"
    c_files = sorted(src.glob("*.c"))
    objs: list[str] = []
    flags = [
        "-O2", "-fPIC",
        "-DHAS_FCNTL=1", "-DHAS_POLL=1", "-DHAS_GETADDRINFO=1",
        "-DHAS_GETNAMEINFO=1", "-DHAS_GETHOSTBYNAME_R=1", "-DHAS_GETHOSTBYADDR_R=1",
        "-DHAS_INET_PTON=1", "-DHAS_INET_NTOP=1", "-DHAS_MSGHDR_FLAGS=1",
        "-DHAS_SOCKLEN_T=1",
        f"-I{inc}",
    ]
    for cf in c_files:
        obj = bdir / (cf.stem + ".o")
        run(["clang", "-c", *flags, str(cf), "-o", str(obj)])
        objs.append(str(obj))
    (INSTALL / "lib").mkdir(parents=True, exist_ok=True)
    run(["ar", "rcs", str(lib), *objs])
    dst_inc = INSTALL / "include" / "enet"
    if dst_inc.exists():
        shutil.rmtree(dst_inc)
    shutil.copytree(inc / "enet", dst_inc)


def build_shadercross() -> None:
    """Build the shadercross CLI. Opt-in: it compiles DXC (a fork of clang), several minutes on a big machine."""
    exe = INSTALL / "bin" / "shadercross"
    if exe.exists():
        print(f"[ok] shadercross already built at {exe}", flush=True)
        return
    url, commit = SHADERCROSS
    src = SRC / "SDL_shadercross"
    if not (src / ".git").exists():
        run(["git", "clone", "--no-checkout", url, str(src)])
    run(["git", "checkout", "--detach", commit], cwd=src)
    run(["git", "submodule", "update", "--init", "--recursive", "--depth", "1"], cwd=src)
    bdir = BUILD / "shadercross"
    run([
        "cmake", "-S", str(src), "-B", str(bdir), "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=gcc",
        "-DCMAKE_CXX_COMPILER=g++",
        "-DSDLSHADERCROSS_VENDORED=ON",
        "-DSDLSHADERCROSS_SHARED=OFF",
        "-DSDLSHADERCROSS_STATIC=ON",
        "-DSDLSHADERCROSS_CLI_STATIC=ON",
        "-DSDLSHADERCROSS_SPIRVCROSS_SHARED=OFF",
        "-DSDLSHADERCROSS_INSTALL=OFF",
        "-DCMAKE_BUILD_RPATH=$ORIGIN/../lib",
        f"-DCMAKE_PREFIX_PATH={INSTALL}",
    ])
    run(["cmake", "--build", str(bdir), "--target", "shadercross", "--parallel"])
    exe.parent.mkdir(parents=True, exist_ok=True)
    for lib in (bdir / "external" / "DirectXShaderCompiler" / "lib").glob("libdxcompiler.so*"):
        shutil.copy2(lib, INSTALL / "lib" / lib.name)
    shutil.copy2(bdir / "shadercross", exe)


def build_jolt_shim() -> None:
    """Compile jolt/csrc/jolt_shim.cpp via CMake so it inherits Jolt's exact ABI defines."""
    shim_dir = ROOT / "jolt" / "csrc"
    if not (shim_dir / "CMakeLists.txt").exists():
        return
    bdir = BUILD / "jolt_shim"
    run([
        "cmake", "-S", str(shim_dir), "-B", str(bdir), "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_CXX_COMPILER=g++",
        f"-DCMAKE_PREFIX_PATH={INSTALL}",
    ])
    run(["cmake", "--build", str(bdir), "--parallel"])
    (INSTALL / "lib").mkdir(parents=True, exist_ok=True)
    shutil.copy2(bdir / "libjolt_shim.a", INSTALL / "lib" / "libjolt_shim.a")


def stage_package_libs() -> None:
    """Stage built static libs & headers inside each package's vendor/ dir (Blood forbids ../ in Link)."""
    # jolt/vendor/lib
    jolt_lib = ROOT / "jolt" / "vendor" / "lib"
    jolt_lib.mkdir(parents=True, exist_ok=True)
    for name in ("libJolt.a", "libjolt_shim.a"):
        shutil.copy2(INSTALL / "lib" / name, jolt_lib / name)
    if sys.platform.startswith("linux"):
        stdcxx = subprocess.check_output(["g++", "-print-file-name=libstdc++.so"], text=True).strip()
        if stdcxx and Path(stdcxx).exists():
            dst_cxx = jolt_lib / "libstdc++.so"
            if dst_cxx.exists() or dst_cxx.is_symlink():
                dst_cxx.unlink()
            dst_cxx.symlink_to(Path(stdcxx).resolve())

    # enet/vendor/{lib,include}
    enet_lib = ROOT / "enet" / "vendor" / "lib"
    enet_inc = ROOT / "enet" / "vendor" / "include" / "enet"
    enet_lib.mkdir(parents=True, exist_ok=True)
    shutil.copy2(INSTALL / "lib" / "libenet.a", enet_lib / "libenet.a")
    if enet_inc.exists():
        shutil.rmtree(enet_inc)
    shutil.copytree(INSTALL / "include" / "enet", enet_inc)

    # sdl3/vendor/{lib,include}
    sdl_lib = ROOT / "sdl3" / "vendor" / "lib"
    sdl_inc = ROOT / "sdl3" / "vendor" / "include" / "SDL3"
    sdl_lib.mkdir(parents=True, exist_ok=True)
    shutil.copy2(INSTALL / "lib" / "libSDL3.a", sdl_lib / "libSDL3.a")
    if sdl_inc.exists():
        shutil.rmtree(sdl_inc)
    shutil.copytree(INSTALL / "include" / "SDL3", sdl_inc)


def main() -> None:
    only_shim = "--shim-only" in sys.argv
    if only_shim:
        build_jolt_shim()
        stage_package_libs()
        return

    INSTALL.mkdir(parents=True, exist_ok=True)
    if "--shadercross" in sys.argv:
        if not (INSTALL / "lib" / "libSDL3.a").exists():
            build_sdl3(fetch("SDL", *DEPS["SDL"]))
        build_shadercross()
        return

    paths = {name: fetch(name, url, tag) for name, (url, tag) in DEPS.items()}
    build_enet(paths["enet"])
    build_jolt(paths["JoltPhysics"])
    build_sdl3(paths["SDL"])
    build_jolt_shim()
    stage_package_libs()
    print("\nAll native dependencies built and staged.")


if __name__ == "__main__":
    main()
