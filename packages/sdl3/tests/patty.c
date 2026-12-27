/*
 * csrc/patty.c, which reads assets of packs from the pieces that it is told of (ADR 0099). Run with bun packages/sdl3/tests/patty.ts, which
 * gives the file of vectors and a folder to write to.
 */
#include <stdint.h>
#include <stdlib.h>

static uint32_t fail_in; // counts down with each allocation, and the one that gets it to 0 fails
#ifdef _WIN32
static void *lean_malloc(size_t n) { return fail_in && !--fail_in ? NULL : malloc(n); }
#define malloc lean_malloc
#endif
static void *lean_calloc(size_t n, size_t m) { return fail_in && !--fail_in ? NULL : calloc(n, m); }
#define calloc lean_calloc
#include "../csrc/patty.c"
#undef calloc
#undef malloc

#include <locale.h>
#include <stdio.h>
#ifndef _WIN32
#include <pthread.h>
#endif

// `assert` that nobody can switch off.
#define CHECK(x) ((x) ? (void)0 : (fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #x, doing), exit(1)))
#include "made.h"

static const char *doing = "start", *folder;
static char file[1024];
static int seen[6], packs_read;
static uint8_t scratch[SG_SCRATCH];
static bool plain_sha; // the packs that are opened go without the processor's instruction

typedef struct Bytes { uint8_t *at; size_t len; } Bytes;

// Never one byte more than there are, so that the address sanitizer sees each step past the end.
static Bytes copy_of(const uint8_t *at, size_t len) {
    Bytes b = { malloc(len ? len : 1), len };
    if (len) memcpy(b.at, at, len);
    return b;
}

static int digit(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

// `4032*00+ff`, or `-` for nothing.
static Bytes hex(const char *s) {
    static uint8_t all[4 << 20];
    size_t n = 0;
    while (*s && *s != '-') {
        size_t times = 1;
        const char *star = strpbrk(s, "*+");
        if (star && *star == '*') {
            times = strtoul(s, NULL, 10);
            s = star + 1;
        }
        const size_t from = n;
        for (; *s && *s != '+'; s += 2) {
            CHECK(s[1] && n < sizeof(all));
            all[n++] = (uint8_t)(digit(s[0]) * 16 + digit(s[1]));
        }
        const size_t len = n - from;
        CHECK(times * len <= sizeof(all) - from);
        for (; times > 1; --times, n += len) memcpy(all + n, all + from, len);
        if (*s == '+') ++s;
    }
    return copy_of(all, n);
}

static uint64_t next(uint64_t *seed) {
    *seed ^= *seed << 13;
    *seed ^= *seed >> 7;
    return *seed ^= *seed << 17;
}

static bool is(const char *a, const char *b) { return strcmp(a, b) == 0; }

// The bytes with `before` others in front of them, and some behind.
static void save(const uint8_t *at, size_t len, size_t before) {
    static const uint8_t other[4096] = { 1, 2, 3 };
    FILE *f = fopen(file, "wb");
    CHECK(f && fwrite(other, 1, before, f) == before && fwrite(at, 1, len, f) == len && fwrite(other, 1, before, f) == before);
    CHECK(fclose(f) == 0);
}
static void save_byte(uint64_t at, uint8_t byte) {
    FILE *f = fopen(file, "r+b");
    CHECK(f && fseek(f, (long)at, SEEK_SET) == 0 && fwrite(&byte, 1, 1, f) == 1 && fclose(f) == 0);
}

// Why the pack in `file` is refused, or "".
static const char *refused(uint64_t start, const uint8_t *head, size_t head_len, uint32_t strict) {
    const char *code = "";
    SgPack *p = sg_pack_open(file, start, head, head_len, strict, &code);
    CHECK(p ? !code : code && *code);
    sg_pack_close(p);
    return p ? "" : code;
}
static SgPack *opened(uint64_t start, const uint8_t *head, uint32_t strict) {
    const char *code = "";
    SgPack *p = sg_pack_open(file, start, head, HEADER, strict, &code);
    CHECK(p && !code && p->fast_sha == has_fast_sha() && p->fast_crc == has_fast_crc());
    if (plain_sha) p->fast_sha = false;
    return p;
}

static SgAsset asked(const Asset *a) {
    SgAsset q = { .bytes = a->bytes, .hash = a->hash, .pieces = a->pieces, .pieces_len = a->pieces_len };
    memcpy(q.sha256, a->sha256, 32);
    return q;
}

// Reads what `a` says, with no byte too many anywhere. What cannot be is seen before anything is read.
static SgRead reads_as(const SgPack *p, SgAsset a, size_t out_len, const uint8_t *want) {
    const Bytes out = { malloc(out_len ? out_len : 1), out_len };
    memset(out.at, 0x55, out_len ? out_len : 1);
    // As long as it says, or if nobody can have so many, as long as the test has.
    const SgRead got = sg_asset_read(p, &a, out.at, out_len, scratch);
    if (got == SG_READ) CHECK(!want || memcmp(out.at, want, out_len) == 0);
    if (got == SG_BAD_REQUEST) for (size_t i = 0; i < out_len; ++i) CHECK(out.at[i] == 0x55);
    CHECK((got == SG_BAD_REQUEST) == (!sg_asset_sound(p, &a) || out_len != a.bytes));
    free(out.at);
    return got;
}
static SgRead reads(const SgPack *p, const Asset *a) {
    const SgAsset q = asked(a);
    return reads_as(p, q, (size_t)a->bytes, NULL);
}

// --- one asset, asked for in every wrong way ---

enum { EMPTY, SMALL, WIDE, MIXED, OTHER, LAST, ASSETS };
static uint8_t *texts[ASSETS];
static Asset assets[ASSETS];

static void make_pack(void) {
    static const size_t sizes[ASSETS] = { 0, 5, 200000, 2 * 65536 + 100, 200000, 65536 };
    static const uint32_t packed[ASSETS] = { 0, 0, 0, 5, 2, 1 };
    uint64_t seed = 77;
    pack_begin();
    for (int i = 0; i < ASSETS; ++i) {
        free(texts[i]);
        texts[i] = malloc(sizes[i] + 1);
        for (size_t k = 0; k < sizes[i]; ++k) texts[i][k] = (uint8_t)next(&seed);
        assets[i] = pack_add(texts[i], sizes[i], packed[i]);
    }
    pack_end();
}

// The request with one thing wrong is not looked for in the pack at all, and neither are its first bytes.
static void bad(const SgPack *p, SgAsset a, const char *what) {
    doing = what;
    uint8_t first[16];
    size_t n = sizeof(first);
    CHECK(!sg_asset_sound(p, &a) && sg_asset_peek(p, &a, first, &n, scratch) == SG_BAD_REQUEST && n == 0);
    const size_t room = a.bytes < 400000 ? (size_t)a.bytes : 400000;
    CHECK(reads_as(p, a, room, NULL) == SG_BAD_REQUEST);
}

static void requests(uint64_t start, uint32_t strict) {
    save(whole, whole_len, (size_t)start);
    SgPack *p = opened(start, whole, strict);
    for (int i = 0; i < ASSETS; ++i) {
        doing = "whole assets";
        const Asset *a = &assets[i];
        CHECK(reads_as(p, asked(a), (size_t)a->bytes, texts[i]) == SG_READ);
        // Room for more or less than all of it.
        CHECK(reads_as(p, asked(a), (size_t)a->bytes + 1, NULL) == SG_BAD_REQUEST);
        if (a->bytes) CHECK(reads_as(p, asked(a), (size_t)a->bytes - 1, NULL) == SG_BAD_REQUEST);
        uint8_t first[32];
        for (size_t most = 0; most <= sizeof(first); most += 8) {
            const SgAsset q = asked(a);
            size_t n = most;
            CHECK(sg_asset_peek(p, &q, first, &n, scratch) == SG_READ && n == (most < a->bytes ? most : a->bytes) && memcmp(first, texts[i], n) == 0);
        }

        const uint64_t sizes[] = { a->bytes + 1, a->bytes - 1, a->bytes + PIECE_BYTES, a->bytes - PIECE_BYTES, UINT64_MAX, UINT64_MAX - PIECE_BYTES + 1, 1ull << 63, 1ull << 32,
            (uint64_t)SG_MOST_PIECES * PIECE_BYTES, (uint64_t)SG_MOST_PIECES * PIECE_BYTES + 1 };
        for (size_t k = 0; k < sizeof(sizes) / sizeof(*sizes); ++k) {
            SgAsset q = asked(a);
            q.bytes = sizes[k];
            bad(p, q, "a wrong size");
        }
        const size_t n = a->pieces_len, lens[] = { n + 1, n - 1, n + SG_PIECE, n - SG_PIECE, n + 7, SIZE_MAX, SIZE_MAX - SG_PIECE + 1, SIZE_MAX / SG_PIECE * SG_PIECE, (size_t)1 << 32 };
        for (size_t k = 0; k < sizeof(lens) / sizeof(*lens); ++k) {
            // There are never more pieces than it says, and here not as many.
            const Bytes b = copy_of(a->pieces, lens[k] < n ? lens[k] : n);
            SgAsset q = asked(a);
            q.pieces = b.at;
            q.pieces_len = lens[k];
            bad(p, q, "pieces of a wrong length");
            free(b.at);
        }

        const Bytes b = copy_of(a->pieces, n);
        SgAsset q = asked(a);
        q.pieces = b.at;
        for (size_t k = 0; k < n; k += SG_PIECE) {
            uint8_t *c = b.at + k;
            const uint64_t stored = u32_at(c + 8), unpacked = u32_at(c + 12);
            const uint64_t places[] = { 0, 1, HEADER - 1, whole_end - stored + 1, whole_end, whole_end + 1, UINT64_MAX, UINT64_MAX - stored, UINT64_MAX - stored + 1, 1ull << 63, 0 - start };
            for (size_t j = 0; j < sizeof(places) / sizeof(*places); ++j) {
                put64(c, places[j]);
                if (places[j] < HEADER || places[j] > whole_end - stored) bad(p, q, "a piece in a wrong place");
            }
            // Where it just fits is a place, though not that of the piece.
            const uint64_t was = u64_at(a->pieces + k);
            for (int j = 0; j < 2; ++j) {
                doing = "a piece at the edge";
                put64(c, j ? whole_end - stored : HEADER);
                CHECK(sg_asset_sound(p, &q) && reads_as(p, q, (size_t)q.bytes, NULL) == (u64_at(c) == was ? SG_READ : SG_PACK_FAULT));
            }
            memcpy(c, a->pieces + k, SG_PIECE);
            const uint32_t counts[] = { 0, MOST_STORED + 1, UINT32_MAX, 1u << 31 };
            for (size_t j = 0; j < sizeof(counts) / sizeof(*counts); ++j) {
                put32(c + 8, counts[j]);
                bad(p, q, "so many bytes stored");
            }
            for (int by = -1; by <= 1; by += 2) if (!c[20]) {
                put32(c + 8, (uint32_t)((int64_t)stored + by));
                bad(p, q, "a plain piece of two sizes");
            }
            memcpy(c, a->pieces + k, SG_PIECE);
            const uint32_t outs[] = { 0, (uint32_t)unpacked + 1, (uint32_t)unpacked - 1, UINT32_MAX, unpacked == PIECE_BYTES ? 1 : PIECE_BYTES };
            for (size_t j = 0; j < sizeof(outs) / sizeof(*outs); ++j) {
                put32(c + 12, outs[j]);
                bad(p, q, "a piece that unpacks to another size");
                // Also when a plain one has twice the same.
                if (!c[20]) { put32(c + 8, outs[j]); bad(p, q, "a plain piece of another size"); }
                memcpy(c, a->pieces + k, SG_PIECE);
            }
            for (int codec = 2; codec < 256; codec += 253) {
                c[20] = (uint8_t)codec;
                bad(p, q, "a codec that is not there");
            }
            memcpy(c, a->pieces + k, SG_PIECE);
            for (int j = 21; j < 24; ++j) {
                c[j] = j == 22 ? 0x80 : 1;
                bad(p, q, "reserved bytes");
                c[j] = 0;
            }
            // From here on nothing is wrong with the request, and the bytes are others.
            doing = "damage";
            c[16] ^= 1;
            CHECK(reads_as(p, q, (size_t)q.bytes, NULL) == SG_PACK_FAULT);
            c[16] ^= 1;
            if (c[20]) {
                put32(c + 8, (uint32_t)stored - 1);
                CHECK(reads_as(p, q, (size_t)q.bytes, NULL) == SG_PACK_FAULT);
                put32(c + 8, (uint32_t)stored);
            } else {
                // Its bytes are no LZ4, though they are the right ones.
                c[20] = 1;
                CHECK(reads_as(p, q, (size_t)q.bytes, NULL) == SG_PACK_FAULT);
                c[20] = 0;
            }
            // The right checksum and a wrong SHA-256: only a pack that did not come with the program is refused for it.
            c[24 + k / SG_PIECE] ^= 1;
            size_t len = sizeof(first);
            CHECK(reads_as(p, q, (size_t)q.bytes, texts[i]) == (strict ? SG_PACK_FAULT : SG_READ));
            if (k == 0) CHECK(sg_asset_peek(p, &q, first, &len, scratch) == (strict && c[20] ? SG_PACK_FAULT : SG_READ));
            c[24 + k / SG_PIECE] ^= 1;
        }
        doing = "the hashes of the whole";
        q.hash ^= 1;
        CHECK(reads_as(p, q, (size_t)q.bytes, NULL) == SG_PACK_FAULT);
        q.hash ^= 1;
        q.sha256[31] ^= 1;
        CHECK(reads_as(p, q, (size_t)q.bytes, texts[i]) == (strict ? SG_PACK_FAULT : SG_READ));
        free(b.at);
    }
    doing = "the pieces of another asset of the same size";
    SgAsset q = asked(&assets[WIDE]);
    q.pieces = assets[OTHER].pieces;
    CHECK(sg_asset_sound(p, &q) && reads_as(p, q, 200000, NULL) == SG_PACK_FAULT);

    // Anything at all in the records. Whatever comes out has the right hash.
    doing = "noise in the records";
    uint64_t seed = 0x9e3779b97f4a7c15u + strict;
    for (int round = 0; round < 4000; ++round) {
        const Asset *a = &assets[1 + next(&seed) % (ASSETS - 1)];
        const Bytes b = copy_of(a->pieces, a->pieces_len);
        SgAsset r = asked(a);
        r.pieces = b.at;
        for (uint64_t n = 1 + next(&seed) % 2; n; --n) {
            const size_t at = (size_t)(next(&seed) % (b.len / 4)) * 4;
            const uint64_t pick = next(&seed) % 4, any = next(&seed);
            put32(b.at + at, pick == 0 ? 0 : pick == 1 ? u32_at(b.at + at) ^ 1u << any % 32 : pick == 2 ? (uint32_t)(any % whole_len) : (uint32_t)any);
        }
        reads_as(p, r, (size_t)r.bytes, texts[a - assets]);
        free(b.at);
    }
    sg_pack_close(p);
}

// --- opening ---

static void openings(void) {
    doing = "opening";
    save(whole, whole_len, 4096);
    const Bytes head = copy_of(whole, HEADER);
    CHECK(is(refused(4096, head.at, HEADER, 0), "") && is(refused(4096, head.at, HEADER, 1), ""));
    for (size_t n = 0; n <= HEADER + 1; ++n) if (n != HEADER) {
        const Bytes b = copy_of(whole, n);
        CHECK(is(refused(4096, b.at, n, 0), "pack.bad_request"));
        free(b.at);
    }
    CHECK(is(refused(4096, head.at, 2, 0), "pack.bad_request") && is(refused(4096, head.at, SIZE_MAX, 0), "pack.bad_request"));
    const uint32_t odd[] = { 2, 256, 1u << 31, UINT32_MAX };
    for (int i = 0; i < 4; ++i) CHECK(is(refused(4096, head.at, HEADER, odd[i]), "pack.bad_request"));
    // Another place in the file, and none.
    CHECK(is(refused(0, head.at, HEADER, 0), "pack.changed") && is(refused(4097, head.at, HEADER, 0), "pack.changed"));
    const uint64_t starts[] = { 4096 + whole_len + 4096 - whole_end + 1, 1u << 30, 1ull << 63, UINT64_MAX, UINT64_MAX - 63, 0 - whole_end };
    for (int i = 0; i < 6; ++i) CHECK(is(refused(starts[i], head.at, HEADER, 1), "pack.io_error"));

    // The first bytes name another place for the table than the file does: within the file, past it, and where no pack can have one.
    const struct { uint64_t end; const char *code; } ends[] = {
        { whole_end + 1, "pack.changed" }, { whole_end - 1, "pack.changed" }, { HEADER, "pack.changed" }, { HEADER - 1, "pack.bad_request" }, { 0, "pack.bad_request" },
        { whole_len + 4096, "pack.changed" }, { whole_len + 4097, "pack.io_error" }, { 1ull << 63, "pack.io_error" }, { UINT64_MAX, "pack.io_error" }, { UINT64_MAX - 4095, "pack.io_error" },
    };
    for (size_t i = 0; i < sizeof(ends) / sizeof(*ends); ++i) {
        put64(head.at + 16, ends[i].end);
        CHECK(is(refused(4096, head.at, HEADER, 0), ends[i].code));
    }
    memcpy(head.at, whole, HEADER);
    // Every bit of them counts.
    for (size_t i = 0; i < HEADER; ++i) {
        head.at[i] ^= (uint8_t)(1u << i % 8);
        CHECK(*refused(4096, head.at, HEADER, 1));
        head.at[i] ^= (uint8_t)(1u << i % 8);
    }

    // A lack of memory is not the pack's fault, and there is no more to allocate than this.
    for (fail_in = 1;; ++fail_in) {
        const uint32_t n = fail_in;
        const char *code = refused(4096, head.at, HEADER, 0);
        if (fail_in) { CHECK(!*code && n > 1); break; }
        CHECK(is(code, "pack.no_memory"));
        fail_in = n;
    }
    fail_in = 0;

    // A file that ends before the pieces do, in its first bytes, and one that is not there.
    save(whole, whole_end, 0);
    CHECK(is(refused(0, head.at, HEADER, 0), ""));
    save(whole, whole_end - 1, 0);
    CHECK(is(refused(0, head.at, HEADER, 0), "pack.io_error"));
    save(whole, HEADER - 1, 0);
    CHECK(is(refused(0, head.at, HEADER, 0), "pack.io_error"));
    CHECK(remove(file) == 0 && is(refused(0, head.at, HEADER, 0), "pack.io_error"));
#ifndef _WIN32
    // What is no plain file. To open a pipe must not wait for somebody to write to it.
    CHECK(mkfifo(file, 0600) == 0 && is(refused(0, head.at, HEADER, 0), "pack.io_error") && remove(file) == 0);
    CHECK(mkdir(file, 0700) == 0 && is(refused(0, head.at, HEADER, 0), "pack.io_error") && rmdir(file) == 0);
#endif
    free(head.at);
}

// --- a file that changes while the pack is open ---

static void changes(uint32_t strict) {
    doing = "changes on the disk";
    save(whole, whole_len, 0);
    SgPack *p = opened(0, whole, strict);
#ifdef _WIN32
    // Nobody can write to a pack that is open here. A disk can still go bad, so from here on the test may write to it.
    CHECK(!fopen(file, "r+b"));
    CloseHandle(p->file);
    wchar_t wide[1024];
    CHECK(MultiByteToWideChar(CP_UTF8, 0, file, -1, wide, 1024));
    p->file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(p->file != INVALID_HANDLE_VALUE);
#endif
    for (int i = 0; i < ASSETS; ++i) {
        const Asset *a = &assets[i];
        SgAsset q = asked(a);
        const Bytes b = copy_of(a->pieces, a->pieces_len);
        q.pieces = b.at;
        for (size_t k = 0; k < a->pieces_len; k += SG_PIECE) {
            // A byte in the middle of a piece, or its last. (LZ4 has bits that say nothing, but in its first bytes.)
            const uint64_t from = u64_at(a->pieces + k), n_stored = u32_at(a->pieces + k + 8), at = from + (k / SG_PIECE % 2 ? n_stored - 1 : n_stored / 2);
            whole[at] ^= 1;
            save_byte(at, whole[at]);
            CHECK(reads(p, a) == SG_PACK_FAULT);
            // Nobody has seen yet that the first bytes of a plain piece are the right ones.
            uint8_t first[8];
            size_t n = sizeof(first);
            CHECK(k || sg_asset_peek(p, &q, first, &n, scratch) == (b.at[20] ? SG_PACK_FAULT : SG_READ));
            // With a checksum that somebody made come out right, the other hashes still tell.
            put32(b.at + k + 16, crc32c_slow(whole + from, u32_at(b.at + k + 8)));
            CHECK(reads_as(p, q, (size_t)q.bytes, NULL) == SG_PACK_FAULT);
            if (strict && b.at[k + 20]) CHECK(unpack(p, b.at + k, scratch, scratch + MOST_STORED) == SG_PACK_FAULT);
            put32(b.at + k + 16, u32_at(a->pieces + k + 16));
            whole[at] ^= 1;
            save_byte(at, whole[at]);
        }
        free(b.at);
        CHECK(reads(p, a) == SG_READ);
    }
    // The table, which nobody reads here.
    for (size_t at = whole_end; at < whole_len; ++at) save_byte(at, 0);
    for (int i = 0; i < ASSETS; ++i) CHECK(reads(p, &assets[i]) == SG_READ);
#ifndef _WIN32
    // It ends sooner than it did.
    CHECK(truncate(file, (off_t)u64_at(assets[WIDE].pieces) + 10) == 0);
    CHECK(reads(p, &assets[WIDE]) == SG_PACK_FAULT && reads(p, &assets[SMALL]) == SG_READ && reads(p, &assets[EMPTY]) == SG_READ);
#endif
    sg_pack_close(p);
}

// --- the vectors ---

// The assets of a pack that nobody here made, as its table has them. That is not checked: it is known to be right.
static void golden(Bytes good) {
    const uint64_t toc = u64_at(good.at + 16);
    const size_t stored = (size_t)u64_at(good.at + 24), len = (size_t)u64_at(good.at + 32);
    if (good.at[12] > 1) return; // in Deflate, which only packages/assets unpacks
    const Bytes t = { malloc(len), len };
    if (good.at[12]) CHECK(lz4_block(good.at + toc, stored, t.at, len));
    else memcpy(t.at, good.at + toc, len);
    const uint8_t *entries = t.at + u32_at(t.at + 16), *pieces = t.at + u32_at(t.at + 24);
    for (int turn = 0; turn < 4; ++turn) {
        const size_t start = turn & 1 ? 4096 : 0;
        save(good.at, good.len, start);
        SgPack *p = opened(start, good.at, (uint32_t)turn >> 1);
        for (uint32_t i = 0; i < u32_at(t.at + 20); ++i) {
            const uint8_t *e = entries + i * 80u;
            if (e[73]) continue; // it only hides another
            const Bytes b = copy_of(pieces + (size_t)u32_at(e + 64) * SG_PIECE, (size_t)u32_at(e + 68) * SG_PIECE);
            SgAsset a = { .bytes = u64_at(e + 8), .hash = u64_at(e + 16), .pieces = b.at, .pieces_len = b.len };
            memcpy(a.sha256, e + 24, 32);
            CHECK(reads_as(p, a, (size_t)a.bytes, NULL) == SG_READ);
            free(b.at);
        }
        sg_pack_close(p);
    }
    free(t.at);
    ++packs_read;
}

static void line(char *s) {
    static const char *const words[] = { "crc32c", "wyhash", "sha256", "lz4", "lz4_bad", "patty" };
    if (*s == '#' || !*s) return;
    doing = s;
    char *word[4] = { strtok(s, " ") };
    for (int i = 1; i < 4; ++i) word[i] = strtok(NULL, " ");
    int what = 0;
    while (what < 6 && !is(words[what], word[0])) ++what;
    CHECK(what < 6);
    ++seen[what];
    Bytes a = hex(what == 5 ? word[3] : word[1]);
    if (what == 0) {
        const uint32_t sum = (uint32_t)strtoul(word[2], NULL, 16);
        CHECK(crc32c_slow(a.at, a.len) == sum);
        CHECK(crc32c(has_fast_crc(), a.at, a.len) == sum);
    }
    if (what == 1) CHECK(sg_wyhash(a.at, a.len) == strtoull(word[2], NULL, 16));
    if (what == 2) {
        Bytes want = hex(word[2]);
        for (int fast = 0; fast <= has_fast_sha(); ++fast) {
            CHECK(want.len == 32 && sha_of(fast, a.at, a.len, want.at));
            // The same in parts of all lengths.
            Sha s = sha_start(fast);
            for (size_t at = 0, n = 1; at < a.len; at += n, n = n % 150 + 1) {
                if (n > a.len - at) n = a.len - at;
                sha_add(&s, a.at + at, n);
            }
            CHECK(sha_is(s, want.at));
            want.at[0] ^= 1;
            CHECK(!sha_of(fast, a.at, a.len, want.at));
            want.at[0] ^= 1;
        }
        free(want.at);
    }
    if (what == 3) {
        Bytes want = hex(word[2]), out = copy_of(want.at, want.len);
        if (out.len) memset(out.at, 0x55, out.len);
        CHECK(lz4_block(a.at, a.len, out.at, out.len) && (!out.len || memcmp(out.at, want.at, out.len) == 0));
        // Not a byte more or less.
        uint8_t *more = malloc(want.len + 1);
        CHECK(!lz4_block(a.at, a.len, more, want.len + 1) && (!want.len || !lz4_block(a.at, a.len, more, want.len - 1)));
        free(more);
        free(want.at);
        free(out.at);
    }
    if (what == 4) {
        const size_t len = strtoul(word[2], NULL, 10);
        uint8_t *out = malloc(len);
        CHECK(!lz4_block(a.at, a.len, out, len));
        free(out);
    }
    if (what == 5) golden(a);
    free(a.at);
}

// --- SHA-256 both ways ---

static void both_ways_are_one(const uint8_t *at, size_t len, uint64_t *seed) {
    uint8_t want[32], got[32];
    Sha s = sha_start(false);
    sha_add(&s, at, len);
    sha_end(s, want);
    s = sha_start(true);
    sha_add(&s, at, len);
    sha_end(s, got);
    CHECK(memcmp(got, want, 32) == 0);
    // In parts: none, a few bytes, some blocks, or all that is left.
    for (int fast = 0; fast < 2; ++fast) {
        s = sha_start(fast);
        for (size_t from = 0; from < len;) {
            const uint64_t most[] = { 1, 8, 65, 1000, UINT64_MAX };
            size_t n = (size_t)(next(seed) % most[next(seed) % 5]);
            if (n > len - from) n = len - from;
            sha_add(&s, at + from, n);
            from += n;
        }
        sha_end(s, got);
        CHECK(memcmp(got, want, 32) == 0);
    }
}

// To miss the instruction would break nothing and be slow, so it is compared with what the system knows, where that is easy to ask.
static void chosen(void) {
    doing = "what the processor can do";
#if defined(__APPLE__) && defined(__aarch64__)
    CHECK(has_fast_sha() && has_fast_crc());
#elif defined(__linux__) && defined(__x86_64__)
    static char words[1 << 14];
    FILE *f = fopen("/proc/cpuinfo", "r");
    while (f && fgets(words, sizeof(words), f) && strncmp(words, "flags", 5) != 0) {}
    if (f) fclose(f);
    if (strncmp(words, "flags", 5) != 0) return;
    words[strcspn(words, "\n")] = ' ';
    CHECK(has_fast_sha() == (strstr(words, " sha_ni ") && strstr(words, " ssse3 ") && strstr(words, " sse4_1 ")));
    CHECK(has_fast_crc() == (strstr(words, " sse4_2 ") != NULL));
#endif
}

// The plain code is known to be right from the vectors. Where the processor has no instruction there is one way only.
static void both_ways(void) {
    doing = "SHA-256 both ways";
    // FIPS 180-4 has this one, of a million times "a". The vectors have the short ones.
    static const uint8_t million[32] = { 0xcd, 0xc7, 0x6e, 0x5c, 0x99, 0x14, 0xfb, 0x92, 0x81, 0xa1, 0xc7, 0xe2, 0x84, 0xd7, 0x3e, 0x67,
        0xf1, 0x80, 0x9a, 0x48, 0xa4, 0x97, 0x20, 0x0e, 0x04, 0x6d, 0x39, 0xcc, 0xc7, 0x11, 0x2c, 0xd0 };
    uint8_t *a = malloc(1000000);
    memset(a, 'a', 1000000);
    for (int fast = 0; fast <= has_fast_sha(); ++fast) CHECK(sha_of(fast, a, 1000000, million));
    free(a);
    if (!has_fast_sha()) return;
    uint64_t seed = 180;
    for (size_t round = 0; round < 4000; ++round) {
        // Every length up to five blocks, then any. It ends where its memory ends, and starts at every place within 64 bytes.
        const size_t len = round < 321 ? round : (size_t)(next(&seed) % (round % 16 ? 5000 : 200000)), before = round < 321 ? round * 7 % 64 : (size_t)(next(&seed) % 64);
        const Bytes b = { malloc(before + len + 1), len };
        uint8_t *at = b.at + 1 + before;
        for (size_t i = 0; i < len; ++i) at[i] = (uint8_t)next(&seed);
        both_ways_are_one(at, len, &seed);
        free(b.at);
    }
}

// Anything at all, given to what unpacks.
static void noise(void) {
    doing = "noise";
    uint64_t seed = 42;
    for (int round = 0; round < 200000; ++round) {
        const size_t len = next(&seed) % 64, room = next(&seed) % 300;
        Bytes in = { malloc(len ? len : 1), len };
        for (size_t i = 0; i < len; ++i) in.at[i] = (uint8_t)(next(&seed) % 4 ? next(&seed) : next(&seed) % 8);
        uint8_t *out = malloc(room ? room : 1);
        lz4_block(in.at, len, out, room);
        free(out);
        free(in.at);
    }
}

// --- several threads, one pack ---

typedef struct Reader { const SgPack *pack; const char *path; uint64_t seed; bool good; uint8_t scratch[SG_SCRATCH]; } Reader;

static void read_many(Reader *r) {
    uint8_t *out = malloc(200000);
    // Each opens the pack for itself too, all at once: what the processor can do is asked for with each.
    const char *code;
    SgPack *own = sg_pack_open(r->path, 4096, whole, HEADER, 1, &code);
    r->good = own && own->fast_sha == r->pack->fast_sha && own->fast_crc == r->pack->fast_crc;
    for (int n = 0; n < 500; ++n) {
        const int i = (int)(next(&r->seed) % ASSETS);
        const SgAsset a = asked(&assets[i]);
        r->good = r->good && sg_asset_read(n % 2 ? own : r->pack, &a, out, (size_t)a.bytes, r->scratch) == SG_READ && memcmp(out, texts[i], (size_t)a.bytes) == 0;
    }
    sg_pack_close(own);
    free(out);
}
#ifdef _WIN32
typedef HANDLE Thread;
static DWORD WINAPI work(void *r) { read_many(r); return 0; }
static void begin(Thread *t, Reader *r) { CHECK((*t = CreateThread(NULL, 0, work, r, 0, NULL))); }
static void end(Thread t) { CHECK(WaitForSingleObject(t, INFINITE) == WAIT_OBJECT_0); CloseHandle(t); }
#else
typedef pthread_t Thread;
static void *work(void *r) { read_many(r); return NULL; }
static void begin(Thread *t, Reader *r) { CHECK(pthread_create(t, NULL, work, r) == 0); }
static void end(Thread t) { CHECK(pthread_join(t, NULL) == 0); }
#endif

static void threads(void) {
    doing = "threads";
    save(whole, whole_len, 4096);
    SgPack *p = opened(4096, whole, 1);
    enum { READERS = 8 };
    Thread t[READERS];
    static Reader r[READERS];
    for (int i = 0; i < READERS; ++i) {
        r[i].pack = p;
        r[i].path = file;
        r[i].seed = (uint64_t)i + 1;
        begin(&t[i], &r[i]);
    }
    for (int i = 0; i < READERS; ++i) end(t[i]);
    for (int i = 0; i < READERS; ++i) CHECK(r[i].good);
    sg_pack_close(p);
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
#ifdef _WIN32
    // The file's name is UTF-8, and only so does fopen read it as that.
    CHECK(setlocale(LC_ALL, ".UTF8"));
#endif
    folder = argv[2];
    snprintf(file, sizeof(file), "%s/p\xc3\xa4" "ck.patty", folder);
    FILE *f = fopen(argv[1], "rb");
    CHECK(f);
    static char text[1 << 20];
    while (fgets(text, sizeof(text), f)) {
        text[strcspn(text, "\r\n")] = '\0';
        line(text);
    }
    fclose(f);
    for (int i = 0; i < 6; ++i) CHECK(seen[i] > 0);
    CHECK(packs_read >= 5);
    chosen();
    both_ways();
    noise();
    make_pack();
    openings();
    for (int turn = 0; turn < 3; ++turn) {
        const uint32_t strict = turn > 0;
        plain_sha = turn == 2;
        requests(0, strict);
        requests(4096, strict);
        changes(strict);
    }
    plain_sha = false;
    threads();
    for (int i = 0; i < ASSETS; ++i) free(texts[i]);
    printf("%d packs, %d blocks, %s CRC32C, %s SHA-256\n", packs_read, seen[3] + seen[4], has_fast_crc() ? "the processor's" : "our own", has_fast_sha() ? "the processor's" : "our own");
    return 0;
}
