#!/bin/sh
# Linux, with the native archives from tools/build_deps.py. Optional CFLAGS for sanitizers.
set -eu
cd "$(dirname "$0")/.."
binary=$(mktemp)
trap 'rm -f "$binary"' EXIT
${CC:-clang} -O2 -g -Wall -Wextra -Werror ${CFLAGS:-} -Ivendor/include tests/rack.c csrc/decode.c \
    -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free \
    -Lvendor/lib -lSDL3 -lm -ldl -lpthread -o "$binary"
"$binary"
