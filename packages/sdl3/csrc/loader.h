#pragma once
// Reads cooked files, checks them and decodes PNG, away from the main thread (ADR 0027). A loader needs no window. Use it from
// one thread.
#include "sdl3_shim.h"

typedef struct SgLoaded {
    uint64_t token;
    uint64_t bytes; // what sausage_sdl_loader_take gives: the file, its pixels, or why there is neither
    uint32_t ok;
    uint32_t width, height; // of RGBA8 pixels, 0 for a file as it is
} SgLoaded;

typedef struct SgLoaderStats {
    uint64_t ready_bytes; // read and not yet taken
    uint32_t waiting, reading, ready;
    uint32_t loaded, failed, cancelled;
} SgLoaderStats;

uint64_t sausage_sdl_loader_open(uint32_t threads);
void sausage_sdl_loader_close(uint64_t loader);
// `bytes` at `at` in the file at `path`, which must have the hash std.hash.wyhash gives them. An empty path fails, and `why`
// says for what reason. Returns the token, never 0 unless there is no memory left.
uint64_t sausage_sdl_loader_enqueue(
    uint64_t loader, const uint8_t *path, size_t path_len, const uint8_t *why, size_t why_len,
    uint64_t at, uint64_t bytes, uint64_t hash, uint32_t decode_png);
// 0 when nothing is ready. Otherwise sausage_sdl_loader_take must be next.
uint32_t sausage_sdl_loader_next(uint64_t loader, SgLoaded *out, size_t out_len);
void sausage_sdl_loader_take(uint64_t loader, uint8_t *out, size_t out_len);
// It will not come out of sausage_sdl_loader_next any more, however far it was.
void sausage_sdl_loader_cancel(uint64_t loader, uint64_t token);
void sausage_sdl_loader_stats(uint64_t loader, SgLoaderStats *out, size_t out_len);
// For tests: a disk that takes its time. Nothing is read until this is off.
void sausage_sdl_loader_hold(uint64_t loader, uint32_t on);
