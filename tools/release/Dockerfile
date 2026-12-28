# syntax=docker/dockerfile:1
# Where the archive for Linux is built and tried: `bun tools/release.ts package --container` (ADR 0104). Debian 11 has glibc 2.31, so what is
# built here runs, and links into games, on that and everything later. All of it is pinned: the image, the day of Debian's archive, and
# the SHA-256 of each download. LLVM 19 for Debian 11 gets no more changes. It is built from the repository's folder, of which .dockerignore
# lets it see the recipe of the native libraries, and images.yml pushes both stages (ADR 0111).
FROM debian:11@sha256:6f519a81440354a85eb592c5f32109ab80605f6b892455983a6f618bf87fabe9 AS player

# `player` is the machine of somebody who makes games: Blood, Clang and the C library, and none of the engine's own build tools.
# Besides them it has what `release.ts verify` itself uses.
# The last updates: soon after, Debian took the files of 11 out of its archive, and a later day has only their list.
ARG DEBIAN_DAY=20260901T000000Z
RUN rm -f /etc/apt/sources.list.d/* \
 && printf 'deb [check-valid-until=no] http://snapshot.debian.org/archive/%s\n' \
      "debian/$DEBIAN_DAY bullseye main" "debian/$DEBIAN_DAY bullseye-updates main" "debian-security/$DEBIAN_DAY bullseye-security main" > /etc/apt/sources.list \
 && printf 'Acquire::Retries "5";\nAPT::Install-Recommends "false";\n' > /etc/apt/apt.conf.d/90release \
 && apt-get update && apt-get install -y ca-certificates curl binutils libc6-dev git openssl unzip \
 && rm -rf /var/lib/apt/lists/*

ARG LLVM_SIGNED=8b2a587ffd672c4687e7581dad4b2f6c1bb2ad6b480cd9771ba2ff48e0b8c75d
RUN curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key -o /usr/share/keyrings/llvm.asc \
 && echo "$LLVM_SIGNED  /usr/share/keyrings/llvm.asc" | sha256sum -c \
 && echo 'deb [signed-by=/usr/share/keyrings/llvm.asc] https://apt.llvm.org/bullseye/ llvm-toolchain-bullseye-19 main' > /etc/apt/sources.list.d/llvm.list \
 && apt-get update && apt-get install -y clang-19 lld-19 llvm-19 \
 && rm -rf /var/lib/apt/lists/* \
 && for tool in clang clang++ ld.lld llvm-ar; do ln -s "../lib/llvm-19/bin/$tool" "/usr/bin/$tool"; done

# `release.ts check` compares this version with the pin of workspace.blood.
ARG BLOOD=0.0.25
ARG BLOOD_SHA256=0c5e90877eda2a174500dbe02f37b35b0c5e771a7e60919b3eb42cb517fd7e84
RUN curl -fsSL "https://github.com/anomalyco/blood/releases/download/v$BLOOD/blood-$BLOOD-linux-x86_64.tar.gz" -o /tmp/blood.tar.gz \
 && echo "$BLOOD_SHA256  /tmp/blood.tar.gz" | sha256sum -c \
 && mkdir -p "/opt/blood/toolchains/v$BLOOD" && tar -xzf /tmp/blood.tar.gz -C "/opt/blood/toolchains/v$BLOOD" --no-same-owner \
 && ln -s "/opt/blood/toolchains/v$BLOOD/blood" /usr/local/bin/blood && rm /tmp/blood.tar.gz

ARG BUN=1.5.0
ARG BUN_SHA256=a88270d43012c3dd0bf41f1977af753851c383b179c889ae1dba822c43533b8e
RUN curl -fsSL "https://github.com/oven-sh/bun/releases/download/bun-v$BUN/bun-linux-x64.zip" -o /tmp/bun.zip \
 && echo "$BUN_SHA256  /tmp/bun.zip" | sha256sum -c \
 && unzip -j /tmp/bun.zip '*/bun' -d /usr/local/bin && rm /tmp/bun.zip
# The user that owns a checkout on GitHub's runners.
RUN groupadd --gid 1001 runner && useradd --uid 1001 --gid 1001 --create-home --shell /bin/bash runner
WORKDIR /work

# `maker` builds the native libraries too. SDL opens the libraries of each window and sound system at run time, and has only those
# whose headers are here.
FROM player AS maker-tools
RUN apt-get update && apt-get install -y gcc g++ ninja-build pkg-config \
      libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols \
      libegl-dev libdrm-dev libgbm-dev libasound2-dev libpulse-dev libdbus-1-dev libudev-dev \
 && rm -rf /var/lib/apt/lists/*
# Debian's own is too old for Jolt.
ARG CMAKE=3.31.8
ARG CMAKE_SHA256=630615d8e98ac33eba7fbe472626dff5c899c85af3c024585ae109166a6909d0
RUN curl -fsSL "https://github.com/Kitware/CMake/releases/download/v$CMAKE/cmake-$CMAKE-linux-x86_64.tar.gz" -o /tmp/cmake.tar.gz \
 && echo "$CMAKE_SHA256  /tmp/cmake.tar.gz" | sha256sum -c \
 && tar -xzf /tmp/cmake.tar.gz -C /usr/local --strip-components 1 --no-same-owner && rm /tmp/cmake.tar.gz
# Its g++ is too old for Jolt as well. The C++ library is still that of g++.
ENV CXX=clang++

FROM maker-tools AS natives
WORKDIR /src
COPY tools tools
COPY packages/jolt/csrc packages/jolt/csrc
RUN bun tools/build_deps.ts --with voice

FROM maker-tools AS maker
COPY --from=natives /src/vendor/install /opt/sausage-vendor/install
# build_deps.ts starts from it where a checkout has no libraries yet.
ENV SAUSAGE_VENDOR_SEED=/opt/sausage-vendor/install
# A trial of CI, not to be merged.
