#pragma once
// Reads assets out of `.patty` packs, version 2 (ADR 0089). Nothing here reads the table of a pack: only packages/assets does, and with
// each asset it says which pieces that is made of (ADR 0099). What it says is looked at here as if it were wrong. Nothing here needs SDL.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SG_PIECE 56u // bytes of the record of a piece
#define SG_MOST_PIECES 4000000u // of one asset, as MAX_CHUNKS in patty.blood

typedef struct SgPack SgPack;

// What the table of a pack says of one asset. `pieces` has the records of its pieces one after the other, as they are in the table.
typedef struct SgAsset {
    uint64_t bytes, hash; // unpacked, and what core.stable_hash gives them
    uint8_t sha256[32];
    const uint8_t *pieces;
    size_t pieces_len; // in bytes
} SgAsset;

typedef enum SgRead {
    SG_READ,
    SG_PACK_FAULT, // the file gave something else than it should, or nothing
    SG_NO_MEMORY,
    SG_BAD_REQUEST, // what was asked for cannot be: a fault of ours, and nothing was read
} SgRead;

// The pack that starts at byte `start` of the file at `path` (UTF-8). It keeps the file open. Its first 64 bytes have to be `head`,
// which Blood saw when it checked the table, and they say where the table is. `strict` is 1 for a pack that did not come with the
// program: whoever made it can make a checksum come out as he likes, so all that is read has to have its SHA-256 too. 0 for one that
// did. NULL when it is refused, and `code` says why:
//     pack.io_error, pack.changed          the file is not the one that Blood saw
//     pack.no_memory, pack.bad_request     not the fault of the pack
SgPack *sg_pack_open(const char *path, uint64_t start, const uint8_t *head, size_t head_len, uint32_t strict, const char **code);
// Nobody may still read from it.
void sg_pack_close(SgPack *p);

// Whether the asset can be one of this pack: as many pieces as its size needs, each of a size that it can have, and between the first 64
// bytes and the table. The two below ask it themselves.
bool sg_asset_sound(const SgPack *p, const SgAsset *a);

// What a thread unpacks with. It has one from the start, so that nothing below ever asks for memory.
#define SG_SCRATCH (65809u + 65536u)
// The bytes of an asset, seen to be the right ones. `out_len` has to be `a->bytes`. What is in `out` is of use only after SG_READ. Any
// number of threads may read from one pack at a time.
SgRead sg_asset_read(const SgPack *p, const SgAsset *a, uint8_t *out, size_t out_len, uint8_t scratch[SG_SCRATCH]);
// Its first `*len` bytes, or all that there are, for who has to know what it is before it reads the whole of it. `*len` gets how many.
// They may be damaged: nothing was compared but a piece that had to be unpacked.
SgRead sg_asset_peek(const SgPack *p, const SgAsset *a, uint8_t *out, size_t *len, uint8_t scratch[SG_SCRATCH]);

// XXH64 with seed 0, as core.stable_hash, which names cooked files.
uint64_t sg_xxh64(const uint8_t *data, size_t len);
