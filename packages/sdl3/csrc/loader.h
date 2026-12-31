#pragma once
// Reads cooked files, checks them and decodes PNG and, with a mixer's decoder, sounds, away from the main thread (ADR 0027).
// A loader needs no window. Use it from one thread.
#include "sdl3_shim.h"

typedef struct SgLoaded {
    uint64_t token;
    uint64_t bytes; // what sausage_sdl_loader_take gives: the file, its pixels, or why there is neither
    uint32_t ok;
    uint32_t pack_fault; // of one that is not `ok`: its pack gave something else than it should, or nothing. 0 when the pack may be whole
    uint32_t width, height; // of RGBA8 pixels, 0 for a file as it is
    uint64_t held; // `bytes` with the samples that wait for the mixer
    uint64_t generation; // which one was published when it was asked for
} SgLoaded;

// A mixer's decoder: SaDecoderTable of packages/audio/csrc/audio.h, which says what the two do.
typedef struct SgSoundDecoder {
    uint64_t size; // of this struct
    uint64_t (*prepare)(const uint8_t *file, size_t len, uint64_t hash, uint64_t *held, size_t held_count);
    void (*drop)(uint64_t prepared);
    uint32_t (*check_stream)(const uint8_t *file, size_t len, uint64_t hash, char *why, size_t why_len);
} SgSoundDecoder;

typedef struct SgLoaderStats {
    uint64_t ready_bytes; // read and not yet taken
    uint64_t reserved_bytes; // what those that are being read may come to
    uint64_t generation;
    uint32_t waiting, reading, ready;
    uint32_t loaded, failed, cancelled;
    uint32_t mounts; // packs that are open
} SgLoaderStats;

uint64_t sausage_sdl_loader_open(uint32_t threads);
// Drops what is not read yet. 0 when a disk did not answer for 2 seconds (`assets.slow_disk`): then the threads that wait for it are
// left alone, with all that they use, until the program ends. A thread that decodes is always waited for.
uint32_t sausage_sdl_loader_close(uint64_t loader);
// Opens a pack, as sg_pack_open in patty.h does, for the generation that is published next. `mount` is a number that no pack had
// before, and never 0. 0 when it is refused, and `code` gets why: only `pack.io_error` and `pack.changed` are the fault of the pack.
uint32_t sausage_sdl_loader_mount(
    uint64_t loader, uint64_t mount, const uint8_t *path, size_t path_len, uint64_t start,
    const uint8_t *head, size_t head_len, uint32_t strict, uint8_t *code, size_t code_len);
// From here on the packs are `mounts`. Any other goes: at once, or once the last load that was asked for before is read from it. So
// nobody has to wait, and no file is closed while a thread reads from it. With the numbers of before it takes back what was mounted.
void sausage_sdl_loader_publish(uint64_t loader, uint64_t generation, const uint64_t *mounts, size_t mount_count);
// The file at `path`, or when `mount` is not 0, an asset of that pack, as SgAsset in patty.h has it: its SHA-256, and its pieces. It must
// have so many bytes, and the hash core.stable_hash gives them. Neither of the two fails, and `why` says for what reason. All that is
// passed is copied. Returns the token, which comes out of sausage_sdl_loader_try_next once unless it is cancelled. 0 when there is no memory
// left, and for what cannot be, such as pieces that do not make up the size: then nothing comes.
uint64_t sausage_sdl_loader_enqueue(
    uint64_t loader, const uint8_t *path, size_t path_len, const uint8_t *why, size_t why_len,
    uint64_t mount, uint64_t bytes, uint64_t hash, const uint8_t *sha256, size_t sha256_len, const uint8_t *pieces, size_t pieces_len,
    uint32_t decode); // SG_AS_IT_IS and so on
enum { SG_AS_IT_IS, SG_DECODE_PNG, SG_DECODE_SOUND, SG_CHECK_STREAM };
// The address of a SgSoundDecoder that stays. Without one, sounds are only read.
void sausage_sdl_loader_sounds(uint64_t loader, uint64_t decoder);
// Whoever was given sounds is done with them: samples that no mixer took are freed.
void sausage_sdl_loader_settle(uint64_t loader);
// The one that has been ready longest, if its `held` is at most `max_bytes`, or with `alone` whatever it holds. Otherwise 0, and it stays as
// it is, with all behind it. 0 also when nothing is ready. After 1, sausage_sdl_loader_take must be next.
uint32_t sausage_sdl_loader_try_next(uint64_t loader, uint64_t max_bytes, uint32_t alone, SgLoaded *out, size_t out_len);
void sausage_sdl_loader_take(uint64_t loader, uint8_t *out, size_t out_len);
// It will not come out of sausage_sdl_loader_try_next any more, however far it was.
void sausage_sdl_loader_cancel(uint64_t loader, uint64_t token);
void sausage_sdl_loader_stats(uint64_t loader, SgLoaderStats *out, size_t out_len);
// For tests: a disk that takes its time. Nothing is read until this is off.
void sausage_sdl_loader_hold(uint64_t loader, uint32_t on);
// For tests: there is no memory for so many of the packs, and of the requests, that this thread passes next, and for the bytes of so many of
// the assets that it asks for after those.
void sausage_sdl_loader_starve(uint32_t packs, uint32_t requests, uint32_t reads);
