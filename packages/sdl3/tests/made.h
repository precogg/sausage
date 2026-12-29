#pragma once
// Packs for the two tests beside this. They have their first 64 bytes, what is in the assets, and noise where the table would be: nothing in
// csrc reads that (ADR 0099). What the table would say of an asset is given back. Include csrc/patty.c first.

typedef struct Asset {
    uint64_t bytes, hash;
    uint8_t sha256[32];
    uint8_t pieces[8 * SG_PIECE];
    size_t pieces_len;
} Asset;

static uint8_t whole[2 << 20]; // the pack that is being made, or was made last
static size_t whole_len, whole_end; // all of it, and where its table would start

static void put16(uint8_t *at, uint32_t x) { at[0] = (uint8_t)x; at[1] = (uint8_t)(x >> 8); }
static void put32(uint8_t *at, uint32_t x) { put16(at, x); put16(at + 2, x >> 16); }
static void put64(uint8_t *at, uint64_t x) { put32(at, (uint32_t)x); put32(at + 4, (uint32_t)(x >> 32)); }

static void sha_text(const uint8_t *p, size_t len, uint8_t out[32]) {
    Sha s = sha_start(false);
    sha_add(&s, p, len);
    sha_end(s, out);
}

static void pack_begin(void) {
    memset(whole, 0, sizeof(whole));
    whole_len = HEADER;
}

// Adds an asset. Each piece of it for which `packed` has a bit is in LZ4 that packs nothing, which is about as long as LZ4 can be.
static Asset pack_add(const uint8_t *data, size_t len, uint32_t packed) {
    Asset a = { .bytes = len, .hash = sg_wyhash(data, len) };
    sha_text(data, len, a.sha256);
    for (size_t from = 0, i = 0; from < len; from += PIECE_BYTES, ++i) {
        const size_t n = len - from < PIECE_BYTES ? len - from : PIECE_BYTES;
        uint8_t *c = a.pieces + i * SG_PIECE, *to = whole + whole_len;
        put64(c, whole_len);
        if (packed & 1u << i) {
            size_t more = n < 15 ? 0 : n - 15;
            *to++ = (uint8_t)((n < 15 ? n : 15) << 4);
            for (; n >= 15 && more >= 255; more -= 255) *to++ = 255;
            if (n >= 15) *to++ = (uint8_t)more;
        }
        memcpy(to, data + from, n);
        const size_t stored = (size_t)(to + n - (whole + whole_len));
        put32(c + 8, (uint32_t)stored);
        put32(c + 12, (uint32_t)n);
        put32(c + 16, crc32c_slow(whole + whole_len, stored));
        c[20] = packed >> i & 1;
        sha_text(whole + whole_len, stored, c + 24);
        whole_len += stored;
        a.pieces_len += SG_PIECE;
    }
    return a;
}

static void pack_end(void) {
    whole_end = whole_len;
    memset(whole + whole_end, 0xa5, 100);
    whole_len += 100;
    memcpy(whole, "PATY", 4);
    put16(whole + 4, 1);
    put32(whole + 8, PIECE_BYTES);
    put64(whole + 16, whole_end);
    put64(whole + 24, 100);
    put64(whole + 32, 100);
    put32(whole + 40, crc32c_slow(whole + whole_end, 100));
}
