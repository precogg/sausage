# syntax=docker/dockerfile:1
# What the Linux jobs on GitHub run in, but for the archives of a release, which tools/release/Dockerfile makes (ADR 0111). Clang, Mesa's
# software driver for Vulkan, PowerShell, Bun and Blood, with Blood's packages and the native libraries ready. `.github/actions/ci-setup` puts those
# into a checkout. `bun tools/images.ts` names it by what it is made of, and images.yml pushes it. Build it here with:
#
#     docker build -f tools/ci/Dockerfile -t sausage-ci .
FROM ubuntu:24.04@sha256:541f4bc68ba6724c7bbf055e3f8e9fd1be134f690a5521a22e7904249ed82f09 AS base
RUN printf 'Acquire::Retries "5";\nAPT::Install-Recommends "false";\n' > /etc/apt/apt.conf.d/90ci \
 && apt-get update && apt-get install -y \
      ca-certificates curl git openssl unzip xz-utils procps libarchive-tools ffmpeg \
      clang lld llvm gcc g++ cmake ninja-build pkg-config \
      libvulkan1 mesa-vulkan-drivers libicu74 \
      libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxtst-dev libxkbcommon-dev libwayland-dev \
      libegl-dev libdrm-dev libgbm-dev libasound2-dev libpulse-dev libdbus-1-dev libudev-dev \
      libvulkan-dev libnss3 libatk1.0-0t64 libatk-bridge2.0-0t64 libcups2t64 libxcomposite1 libxdamage1 \
 && rm -rf /var/lib/apt/lists/*

# `release.ts check` compares this version with the pin of workspace.blood.
ARG BLOOD=0.0.30
ARG BLOOD_SHA256=634709a5df3dcea0b6922ad6d48c426cfe92987f1457c4a13e678ab4915cf1ab
RUN curl -fsSL "https://github.com/anomalyco/blood/releases/download/v$BLOOD/blood-$BLOOD-linux-x86_64.tar.gz" -o /tmp/blood.tar.gz \
 && echo "$BLOOD_SHA256  /tmp/blood.tar.gz" | sha256sum -c \
 && mkdir -p "/opt/blood/toolchains/v$BLOOD" && tar -xzf /tmp/blood.tar.gz -C "/opt/blood/toolchains/v$BLOOD" --no-same-owner \
 && ln -s "/opt/blood/toolchains/v$BLOOD/blood" /usr/local/bin/blood && rm /tmp/blood.tar.gz

ARG BUN=1.5.0
ARG BUN_SHA256=a88270d43012c3dd0bf41f1977af753851c383b179c889ae1dba822c43533b8e
RUN curl -fsSL "https://github.com/oven-sh/bun/releases/download/bun-v$BUN/bun-linux-x64.zip" -o /tmp/bun.zip \
 && echo "$BUN_SHA256  /tmp/bun.zip" | sha256sum -c \
 && unzip -j /tmp/bun.zip '*/bun' -d /usr/local/bin && rm /tmp/bun.zip

# For the tests of install.ps1.
ARG PWSH=7.7.1
ARG PWSH_SHA256=a65a8c81e51dbc4d4f492c737b0a0c635444107748bfb470b04819932dde79eb
RUN curl -fsSL "https://github.com/PowerShell/PowerShell/releases/download/v$PWSH/powershell-$PWSH-linux-x64.tar.gz" -o /tmp/pwsh.tar.gz \
 && echo "$PWSH_SHA256  /tmp/pwsh.tar.gz" | sha256sum -c \
 && mkdir -p /opt/pwsh && tar -xzf /tmp/pwsh.tar.gz -C /opt/pwsh --no-same-owner \
 && chmod 755 /opt/pwsh/pwsh && ln -s /opt/pwsh/pwsh /usr/local/bin/pwsh && rm /tmp/pwsh.tar.gz

# Chrome for Testing, for the tests of games in a browser. Its sandbox needs rights that a container does not give, and /dev/shm is small
# here, so `CHROME` names a script that says so to it. The pages are our own.
ARG CHROME_VERSION=160.0.8195.19
ARG CHROME_SHA256=ba295919382ff9695960754ef033405f1143183b7e2801aeafa73371850e7e88
RUN curl -fsSL "https://storage.googleapis.com/chrome-for-testing-public/$CHROME_VERSION/linux64/chrome-linux64.zip" -o /tmp/chrome.zip \
 && echo "$CHROME_SHA256  /tmp/chrome.zip" | sha256sum -c \
 && unzip -q /tmp/chrome.zip -d /opt && chmod -R a+rX /opt/chrome-linux64 && rm /tmp/chrome.zip \
 && printf '#!/bin/sh\nexec /opt/chrome-linux64/chrome --no-sandbox --disable-dev-shm-usage "$@"\n' > /usr/local/bin/chrome && chmod 755 /usr/local/bin/chrome
ENV CHROME=/usr/local/bin/chrome

# The user that owns a checkout on GitHub's runners. As root, the tests of what a file's rights forbid have nothing to test.
RUN groupadd --gid 1001 runner && useradd --uid 1001 --gid 1001 --create-home --shell /bin/bash runner

FROM base AS natives
WORKDIR /src
COPY tools tools
COPY packages/jolt/csrc packages/jolt/csrc
RUN bun tools/build_deps.ts --all

FROM base AS packages
WORKDIR /src
COPY package.lock .
# A workspace of little but the pin, so that another member makes no other image. Its one package asks for what package.lock
# gives capabilities, as Blood fetches such a package only for one that grants them. Blood keeps what it fetches to its user,
# and here others copy it.
RUN printf 'Workspace {\n    members: ["seed"]\n    toolchain: "%s"\n}\n' "$BLOOD" > workspace.blood \
 && mkdir -p seed/src && echo 'namespace seed' > seed/src/seed.blood \
 && awk 'BEGIN { print "Package {\n    name: \"seed\"\n    version: \"0.0.0\"\n    src: \"src\"\n    deps: [" } \
      $1 == "name:" { name = $2 } $1 == "url:" { url = $2 } $1 == "path:" { path = $2 } \
      $1 == "ref:" { tag = $2; sub("refs/tags/", "", tag) } \
      $1 == "caps:" { print "        Dep { name: " name ", source: .Git { url: " url ", tag: " tag ", path: " path " }, " $0 " }" } \
      END { print "    ]\n}" }' package.lock > seed/package.blood \
 && XDG_CACHE_HOME=/tmp/cache blood pkg fetch \
 && chmod -R a+rX /tmp/cache/blood/v1/pkgs

FROM base AS ci
COPY --from=packages /tmp/cache/blood/v1/pkgs /opt/sausage-pkgs
COPY --from=natives /src/vendor/install /opt/sausage-vendor/install
# build_deps.ts starts from it where a checkout has no libraries yet.
ENV SAUSAGE_VENDOR_SEED=/opt/sausage-vendor/install
WORKDIR /work
