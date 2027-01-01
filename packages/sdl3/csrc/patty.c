#include "patty.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#if defined(__x86_64__)
#ifdef _WIN32
#include <intrin.h> // <cpuid.h> has a macro of the same name as a function in here
#else
#include <cpuid.h>
#endif
#include <immintrin.h>
// On Windows, Clang 18 and older leave these out of the one above when the whole file is not for such a processor.
#include <tmmintrin.h>
#include <smmintrin.h>
#include <shaintrin.h>
#elif defined(__ARM_FEATURE_SHA2)
#include <arm_neon.h>
#endif

#define HEADER 64u
#define PIECE_BYTES 65536u // what each one but the last unpacks to
#define MOST_STORED 65809u // what LZ4 makes of them at worst
_Static_assert(SG_SCRATCH == MOST_STORED + PIECE_BYTES, "a piece as it is stored, and unpacked behind it");

struct SgPack {
#ifdef _WIN32
    HANDLE file;
#else
    int file;
#endif
    uint64_t start, end; // where the pack is in its file, and where its pieces end, counted from there
    bool fast_crc, fast_sha; // what this processor has instructions for. Each pack has its own answer, so no two threads share one that changes
    bool strict; // it did not come with the program: each piece is compared with its SHA-256 before it is unpacked, and the whole after
};

// The records of pieces may start anywhere in memory.
static uint32_t u16_at(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t u32_at(const uint8_t *p) { return u16_at(p) | u16_at(p + 2) << 16; }
static uint64_t u64_at(const uint8_t *p) { return u32_at(p) | (uint64_t)u32_at(p + 4) << 32; }

// --- hashes ---

#define XX1 0x9e3779b185ebca87u
#define XX2 0xc2b2ae3d27d4eb4fu
#define XX3 0x165667b19e3779f9u
#define XX4 0x85ebca77c2b2ae63u
#define XX5 0x27d4eb2f165667c5u

static uint64_t turn(uint64_t x, int n) { return x << n | x >> (64 - n); }
static uint64_t xx_round(uint64_t sum, uint64_t word) { return turn(sum + word * XX2, 31) * XX1; }

uint64_t sg_xxh64(const uint8_t *data, size_t len) {
    uint64_t sum = XX5;
    size_t at = 0;
    if (len >= 32) {
        uint64_t lanes[4] = { XX1 + XX2, XX2, 0, 0 - XX1 };
        for (; len - at >= 32; at += 32) {
            for (size_t i = 0; i < 4; ++i) lanes[i] = xx_round(lanes[i], u64_at(data + at + i * 8));
        }
        sum = turn(lanes[0], 1) + turn(lanes[1], 7) + turn(lanes[2], 12) + turn(lanes[3], 18);
        for (int i = 0; i < 4; ++i) sum = (sum ^ xx_round(0, lanes[i])) * XX1 + XX4;
    }
    sum += len;
    for (; len - at >= 8; at += 8) sum = turn(sum ^ xx_round(0, u64_at(data + at)), 27) * XX1 + XX4;
    if (len - at >= 4) {
        sum = turn(sum ^ u32_at(data + at) * XX1, 23) * XX2 + XX3;
        at += 4;
    }
    for (; at < len; ++at) sum = turn(sum ^ data[at] * XX5, 11) * XX1;
    sum = (sum ^ sum >> 33) * XX2;
    sum = (sum ^ sum >> 29) * XX3;
    return sum ^ sum >> 32;
}

// Four bits at a time. Only for a processor that has no instruction for it.
static uint32_t crc32c_slow(const uint8_t *p, size_t len) {
    static const uint32_t of[16] = {
        0x00000000, 0x105ec76f, 0x20bd8ede, 0x30e349b1, 0x417b1dbc, 0x5125dad3, 0x61c69362, 0x7198540d,
        0x82f63b78, 0x92a8fc17, 0xa24bb5a6, 0xb21572c9, 0xc38d26c4, 0xd3d3e1ab, 0xe330a81a, 0xf36e6f75,
    };
    uint32_t crc = ~0u;
    for (size_t i = 0; i < len; ++i) {
        crc = of[(crc ^ p[i]) & 15] ^ crc >> 4;
        crc = of[(crc ^ p[i] >> 4) & 15] ^ crc >> 4;
    }
    return ~crc;
}

#if defined(__x86_64__)
__attribute__((target("sse4.2,crc32"))) static uint32_t crc32c_fast(const uint8_t *p, size_t len) {
    uint64_t crc = ~0u;
    for (; len >= 8; p += 8, len -= 8) crc = __builtin_ia32_crc32di(crc, u64_at(p));
    for (; len; ++p, --len) crc = __builtin_ia32_crc32qi((uint32_t)crc, *p);
    return ~(uint32_t)crc;
}
// What the processor says of itself: EAX, EBX, ECX and EDX, or zeros when it does not know the question.
typedef struct Cpu { uint32_t a, b, c, d; } Cpu;
static Cpu cpu_says(uint32_t leaf) {
    Cpu cpu = { 0 };
#ifdef _WIN32
    int got[4];
    __cpuid(got, 0);
    if ((uint32_t)got[0] < leaf) return cpu;
    __cpuidex(got, (int)leaf, 0);
    memcpy(&cpu, got, sizeof(cpu));
#else
    if (!__get_cpuid_count(leaf, 0, &cpu.a, &cpu.b, &cpu.c, &cpu.d)) return (Cpu){ 0 };
#endif
    return cpu;
}
static bool has_fast_crc(void) { return cpu_says(1).c & 1u << 20; } // SSE4.2
#elif defined(__ARM_FEATURE_CRC32)
static uint32_t crc32c_fast(const uint8_t *p, size_t len) {
    uint32_t crc = ~0u;
    for (; len >= 8; p += 8, len -= 8) crc = __builtin_arm_crc32cd(crc, u64_at(p));
    for (; len; ++p, --len) crc = __builtin_arm_crc32cb(crc, *p);
    return ~crc;
}
static bool has_fast_crc(void) { return true; }
#else
#define crc32c_fast crc32c_slow
static bool has_fast_crc(void) { return false; }
#endif

// SHA-256, as FIPS 180-4 has it.
typedef struct Sha { uint32_t h[8]; uint8_t part[64]; uint64_t len; bool fast; } Sha;
static const uint32_t sha_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t turned(uint32_t x, int by) { return x >> by | x << (32 - by); }
// One round, after which all eight have moved on by one place: the next takes them so.
#define ROUND(a, b, c, d, e, f, g, h, i) do { \
        const uint32_t x = (h) + (turned(e, 6) ^ turned(e, 11) ^ turned(e, 25)) + ((g) ^ ((e) & ((f) ^ (g)))) + sha_k[i] + w[i]; \
        (d) += x; \
        (h) = x + (turned(a, 2) ^ turned(a, 13) ^ turned(a, 22)) + (((a) & (b)) | ((c) & ((a) | (b)))); \
    } while (0)
static void sha_slow(uint32_t h[8], const uint8_t *p) {
    uint32_t w[64], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], z = h[7];
    for (int i = 0; i < 16; ++i) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
        const uint32_t x = w[i - 15], y = w[i - 2];
        w[i] = w[i - 16] + (turned(x, 7) ^ turned(x, 18) ^ x >> 3) + w[i - 7] + (turned(y, 17) ^ turned(y, 19) ^ y >> 10);
    }
    for (int i = 0; i < 64; i += 8) {
        ROUND(a, b, c, d, e, f, g, z, i);
        ROUND(z, a, b, c, d, e, f, g, i + 1);
        ROUND(g, z, a, b, c, d, e, f, i + 2);
        ROUND(f, g, z, a, b, c, d, e, i + 3);
        ROUND(e, f, g, z, a, b, c, d, i + 4);
        ROUND(d, e, f, g, z, a, b, c, i + 5);
        ROUND(c, d, e, f, g, z, a, b, i + 6);
        ROUND(b, c, d, e, f, g, z, a, i + 7);
    }
    const uint32_t s[8] = { a, b, c, d, e, f, g, z };
    for (int i = 0; i < 8; ++i) h[i] += s[i];
}
#undef ROUND

#if defined(__x86_64__)
// The instructions keep the eight numbers as a, b, e, f and c, d, g, h, each four from the highest place down. This is four rounds, and
// then the words of sixteen rounds later take the place of those just used. The next four take the others, each by its name, as ROUND does.
#define ROUNDS(now, next, third, last, i) do { \
        const __m128i x = _mm_add_epi32(now, _mm_loadu_si128((const __m128i *)(sha_k + (i)))); \
        cdgh = _mm_sha256rnds2_epu32(cdgh, abef, x); \
        abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(x, 0x0e)); \
        now = _mm_sha256msg2_epu32(_mm_add_epi32(_mm_sha256msg1_epu32(now, next), _mm_alignr_epi8(last, third, 4)), last); \
    } while (0)
__attribute__((target("sha,sse4.1,ssse3"))) static void sha_fast(uint32_t h[8], const uint8_t *p, size_t blocks) {
    const __m128i turn = _mm_set_epi64x(0x0c0d0e0f08090a0bll, 0x0405060700010203ll);
    const __m128i badc = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i *)h), 0xb1), efgh = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i *)(h + 4)), 0x1b);
    __m128i abef = _mm_alignr_epi8(badc, efgh, 8), cdgh = _mm_blend_epi16(efgh, badc, 0xf0);
    for (; blocks; --blocks, p += 64) {
        const __m128i abef_was = abef, cdgh_was = cdgh;
        __m128i w0 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)p), turn), w1 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(p + 16)), turn);
        __m128i w2 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(p + 32)), turn), w3 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(p + 48)), turn);
        for (int i = 0; i < 64; i += 16) {
            ROUNDS(w0, w1, w2, w3, i);
            ROUNDS(w1, w2, w3, w0, i + 4);
            ROUNDS(w2, w3, w0, w1, i + 8);
            ROUNDS(w3, w0, w1, w2, i + 12);
        }
        abef = _mm_add_epi32(abef, abef_was);
        cdgh = _mm_add_epi32(cdgh, cdgh_was);
    }
    const __m128i feba = _mm_shuffle_epi32(abef, 0x1b), dchg = _mm_shuffle_epi32(cdgh, 0xb1);
    _mm_storeu_si128((__m128i *)h, _mm_blend_epi16(feba, dchg, 0xf0));
    _mm_storeu_si128((__m128i *)(h + 4), _mm_alignr_epi8(dchg, feba, 8));
}
#undef ROUNDS
// SSSE3, SSE4.1 and SHA. They use the registers of SSE only, which every system for x86-64 keeps for each thread, so there is nothing to
// ask the system. That would be needed for those of AVX.
static bool has_fast_sha(void) {
    const uint32_t c = cpu_says(1).c;
    return c & 1u << 9 && c & 1u << 19 && cpu_says(7).b & 1u << 29;
}
#elif defined(__ARM_FEATURE_SHA2)
static void sha_fast(uint32_t h[8], const uint8_t *p, size_t blocks) {
    uint32x4_t abcd = vld1q_u32(h), efgh = vld1q_u32(h + 4);
    for (; blocks; --blocks, p += 64) {
        const uint32x4_t abcd_was = abcd, efgh_was = efgh;
        uint32x4_t w[4];
        for (int i = 0; i < 4; ++i) w[i] = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16 * i)));
        for (int i = 0; i < 16; ++i) {
            const uint32x4_t x = vaddq_u32(w[i & 3], vld1q_u32(sha_k + 4 * i)), was = abcd;
            abcd = vsha256hq_u32(abcd, efgh, x);
            efgh = vsha256h2q_u32(efgh, was, x);
            // The words of sixteen rounds later, in the place of those just used.
            w[i & 3] = vsha256su1q_u32(vsha256su0q_u32(w[i & 3], w[(i + 1) & 3]), w[(i + 2) & 3], w[(i + 3) & 3]);
        }
        abcd = vaddq_u32(abcd, abcd_was);
        efgh = vaddq_u32(efgh, efgh_was);
    }
    vst1q_u32(h, abcd);
    vst1q_u32(h + 4, efgh);
}
static bool has_fast_sha(void) { return true; } // or the compiler would not say so of every processor that this is for
#else
static bool has_fast_sha(void) { return false; }
static void sha_fast(uint32_t h[8], const uint8_t *p, size_t blocks) { for (; blocks; --blocks, p += 64) sha_slow(h, p); }
#endif

static void sha_blocks(bool fast, uint32_t h[8], const uint8_t *p, size_t blocks) {
    if (fast) sha_fast(h, p, blocks);
    else for (; blocks; --blocks, p += 64) sha_slow(h, p);
}
static Sha sha_start(bool fast) { return (Sha){ .h = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 }, .fast = fast }; }
static void sha_add(Sha *s, const uint8_t *p, size_t len) {
    while (len) {
        const size_t have = s->len % 64;
        size_t n = len < 64 - have ? len : 64 - have;
        if (n == 64) {
            // All whole blocks at once, from where they are.
            n = len / 64 * 64;
            sha_blocks(s->fast, s->h, p, n / 64);
        } else {
            memcpy(s->part + have, p, n);
            if (have + n == 64) sha_blocks(s->fast, s->h, s->part, 1);
        }
        s->len += n;
        p += n;
        len -= n;
    }
}
static void sha_end(Sha s, uint8_t out[32]) {
    const uint64_t bits = s.len * 8;
    static const uint8_t end[64] = { 0x80 };
    uint8_t size[8];
    for (int i = 0; i < 8; ++i) size[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha_add(&s, end, 1 + (119 - s.len % 64) % 64);
    sha_add(&s, size, 8);
    for (int i = 0; i < 32; ++i) out[i] = (uint8_t)(s.h[i / 4] >> (24 - 8 * (i % 4)));
}
static bool sha_is(Sha s, const uint8_t want[32]) {
    uint8_t got[32];
    sha_end(s, got);
    return memcmp(got, want, 32) == 0;
}
static bool sha_of(bool fast, const uint8_t *p, size_t len, const uint8_t want[32]) {
    Sha s = sha_start(fast);
    sha_add(&s, p, len);
    return sha_is(s, want);
}

static uint32_t crc32c(bool fast, const uint8_t *p, size_t len) { return fast ? crc32c_fast(p, len) : crc32c_slow(p, len); }

// --- LZ4 ---

// A length that did not fit into its four bits.
static bool lz4_more(const uint8_t *in, size_t in_len, size_t *at, size_t *len) {
    for (;;) {
        if (*at == in_len) return false;
        const uint8_t b = in[(*at)++];
        *len += b;
        if (b != 255) return true;
    }
}

// One raw block, which has to fill `out` to its last byte. Our own, as it is short, has no length that it does not compare with
// what is left, and refuses an offset of 0: the format has none, and liblz4 lets it pass.
static bool lz4_block(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len) {
    size_t from = 0, to = 0;
    while (from < in_len) {
        const uint8_t token = in[from++];
        size_t len = token >> 4;
        if (len == 15 && !lz4_more(in, in_len, &from, &len)) return false;
        if (len > in_len - from || len > out_len - to) return false;
        if (len) memcpy(out + to, in + from, len);
        from += len;
        to += len;
        // The last sequence ends with its literals.
        if (from == in_len) return to == out_len;
        if (in_len - from < 2) return false;
        const size_t offset = u16_at(in + from);
        from += 2;
        if (offset == 0 || offset > to) return false;
        len = token & 15;
        if (len == 15 && !lz4_more(in, in_len, &from, &len)) return false;
        len += 4;
        if (len > out_len - to) return false;
        // What was written is copied, and may be shorter than the match: then it is repeated, twice as much each time.
        const uint8_t *match = out + to - offset;
        for (size_t have = offset; len;) {
            const size_t n = len < have ? len : have;
            memcpy(out + to, match, n);
            to += n;
            len -= n;
            have += n;
        }
    }
    return false;
}

// --- files ---

// A lack of memory is no fault of the pack, also when it is the system that has none.
#ifdef _WIN32
static SgRead why_not(DWORD error) { return error == ERROR_NOT_ENOUGH_MEMORY || error == ERROR_OUTOFMEMORY || error == ERROR_NO_SYSTEM_RESOURCES ? SG_NO_MEMORY : SG_PACK_FAULT; }
static SgRead open_file(SgPack *p, const char *path, uint64_t *size) {
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (n <= 0) return SG_PACK_FAULT;
    wchar_t *wide = malloc((size_t)n * sizeof(wchar_t));
    if (!wide) return SG_NO_MEMORY;
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, n);
    // A store may replace the pack while the game reads the old one.
    p->file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    const DWORD error = GetLastError();
    free(wide);
    if (p->file == INVALID_HANDLE_VALUE) return why_not(error);
    LARGE_INTEGER got;
    if (!GetFileSizeEx(p->file, &got)) return why_not(GetLastError());
    *size = (uint64_t)got.QuadPart;
    return SG_READ;
}
static void close_file(SgPack *p) { if (p->file != INVALID_HANDLE_VALUE) CloseHandle(p->file); }
static SgRead read_file(const SgPack *p, uint64_t at, uint8_t *out, size_t len) {
    while (len) {
        // The place goes with each read, so that two threads do not move it for each other.
        OVERLAPPED where = { .Offset = (DWORD)at, .OffsetHigh = (DWORD)(at >> 32) };
        DWORD got = 0;
        if (!ReadFile(p->file, out, len > (1u << 30) ? 1u << 30 : (DWORD)len, &got, &where)) return why_not(GetLastError());
        if (got == 0) return SG_PACK_FAULT;
        at += got;
        out += got;
        len -= got;
    }
    return SG_READ;
}
#else
static SgRead why_not(int error) { return error == ENOMEM ? SG_NO_MEMORY : SG_PACK_FAULT; }
static SgRead open_file(SgPack *p, const char *path, uint64_t *size) {
    // To open a pipe would wait for ever, and a mod may be put there as anything.
    p->file = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    struct stat info;
    if (p->file < 0 || fstat(p->file, &info) != 0) return why_not(errno);
    if (!S_ISREG(info.st_mode)) return SG_PACK_FAULT;
    *size = (uint64_t)info.st_size;
    return SG_READ;
}
static void close_file(SgPack *p) { if (p->file >= 0) close(p->file); }
static SgRead read_file(const SgPack *p, uint64_t at, uint8_t *out, size_t len) {
    while (len) {
        const ssize_t got = pread(p->file, out, len > (1u << 30) ? 1u << 30 : len, (off_t)at);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return why_not(errno);
        if (got == 0) return SG_PACK_FAULT;
        at += (uint64_t)got;
        out += got;
        len -= (size_t)got;
    }
    return SG_READ;
}
#endif

// `at` and `len` are within the pack, and the pack was within its file when it was opened, so nothing overflows here.
static SgRead read_part(const SgPack *p, uint64_t at, uint8_t *out, size_t len) { return read_file(p, p->start + at, out, len); }

static const char *open_fault(SgPack *p, const char *path, uint64_t start, const uint8_t *head) {
    uint64_t size = 0;
    SgRead got = open_file(p, path, &size);
    if (got == SG_READ && (start > size || p->end > size - start)) got = SG_PACK_FAULT;
    uint8_t now[HEADER];
    p->start = start;
    if (got == SG_READ) got = read_part(p, 0, now, HEADER);
    if (got != SG_READ) return got == SG_NO_MEMORY ? "pack.no_memory" : "pack.io_error";
    return memcmp(now, head, HEADER) == 0 ? NULL : "pack.changed";
}

SgPack *sg_pack_open(const char *path, uint64_t start, const uint8_t *head, size_t head_len, uint32_t strict, const char **code) {
    *code = "pack.bad_request";
    if (head_len != HEADER || strict > 1) return NULL;
    // The table starts where the pieces end. The file has to begin with the same bytes, so it says the same.
    const uint64_t end = u64_at(head + 16);
    if (end < HEADER) return NULL;
    SgPack *p = calloc(1, sizeof(SgPack));
    *code = "pack.no_memory";
    if (!p) return NULL;
#ifdef _WIN32
    p->file = INVALID_HANDLE_VALUE;
#else
    p->file = -1;
#endif
    p->end = end;
    p->strict = strict == 1;
    p->fast_crc = has_fast_crc();
    p->fast_sha = has_fast_sha();
    *code = open_fault(p, path, start, head);
    if (!*code) return p;
    sg_pack_close(p);
    return NULL;
}

void sg_pack_close(SgPack *p) {
    if (!p) return;
    close_file(p);
    free(p);
}

// --- pieces ---

// A record: where the piece is, from the start of the pack on, how many bytes are stored and how many come out of them, the CRC32C
// of what is stored, how it is packed (0 as it is, 1 LZ4), three bytes of 0, and the SHA-256 of what is stored.
static const uint8_t *piece_at(const SgAsset *a, size_t i) { return a->pieces + i * SG_PIECE; }

bool sg_asset_sound(const SgPack *p, const SgAsset *a) {
    if (a->bytes > (uint64_t)SG_MOST_PIECES * PIECE_BYTES) return false;
    const uint64_t count = a->bytes / PIECE_BYTES + (a->bytes % PIECE_BYTES != 0);
    if (a->pieces_len % SG_PIECE || a->pieces_len / SG_PIECE != count) return false;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *c = piece_at(a, i);
        const uint64_t at = u64_at(c), stored = u32_at(c + 8), unpacked = u32_at(c + 12);
        if (c[20] > 1 || c[21] || c[22] || c[23]) return false;
        if (unpacked != (i + 1 < count ? PIECE_BYTES : a->bytes - (uint64_t)i * PIECE_BYTES)) return false;
        if (!stored || stored > MOST_STORED || (!c[20] && stored != unpacked)) return false;
        if (at < HEADER || at > p->end || stored > p->end - at) return false;
    }
    return true;
}

// Whether what is stored of a piece is what the table says of it. Nothing of a stranger's is unpacked before that.
static bool piece_is(const SgPack *p, const uint8_t *c, const uint8_t *stored) {
    const size_t len = u32_at(c + 8);
    return crc32c(p->fast_crc, stored, len) == u32_at(c + 16) && (!p->strict || sha_of(p->fast_sha, stored, len, c + 24));
}

// Reads a piece in LZ4 into `packed`, and unpacks it into `out`, which has room for all of it.
static SgRead unpack(const SgPack *p, const uint8_t *c, uint8_t *packed, uint8_t *out) {
    const size_t stored = u32_at(c + 8);
    const SgRead got = read_part(p, u64_at(c), packed, stored);
    if (got != SG_READ) return got;
    return piece_is(p, c, packed) && lz4_block(packed, stored, out, u32_at(c + 12)) ? SG_READ : SG_PACK_FAULT;
}

SgRead sg_asset_read(const SgPack *p, const SgAsset *a, uint8_t *out, size_t out_len, uint8_t scratch[SG_SCRATCH]) {
    if (out_len != a->bytes || !sg_asset_sound(p, a)) return SG_BAD_REQUEST;
    const size_t count = a->pieces_len / SG_PIECE;
    size_t to = 0;
    for (size_t k = 0; k < count;) {
        const uint8_t *c = piece_at(a, k);
        if (c[20]) {
            const SgRead got = unpack(p, c, scratch, out + to);
            if (got != SG_READ) return got;
            to += u32_at(c + 12);
            ++k;
            continue;
        }
        // Those that lie one after the other come in one read.
        size_t n = 0, run = 0;
        for (; k + n < count; ++n) {
            const uint8_t *next = piece_at(a, k + n);
            if (next[20] || u64_at(next) != u64_at(c) + run) break;
            run += u32_at(next + 8);
        }
        const SgRead got = read_part(p, u64_at(c), out + to, run);
        if (got != SG_READ) return got;
        for (; n; --n, ++k) {
            const uint8_t *next = piece_at(a, k);
            if (!piece_is(p, next, out + to)) return SG_PACK_FAULT;
            to += u32_at(next + 8);
        }
    }
    return sg_xxh64(out, out_len) == a->hash && (!p->strict || sha_of(p->fast_sha, out, out_len, a->sha256)) ? SG_READ : SG_PACK_FAULT;
}

SgRead sg_asset_peek(const SgPack *p, const SgAsset *a, uint8_t *out, size_t *len, uint8_t scratch[SG_SCRATCH]) {
    const size_t most = *len;
    *len = 0;
    if (!sg_asset_sound(p, a)) return SG_BAD_REQUEST;
    if (!a->bytes) return SG_READ;
    const uint8_t *c = piece_at(a, 0);
    const size_t n = most < u32_at(c + 12) ? most : u32_at(c + 12);
    const SgRead got = c[20] ? unpack(p, c, scratch, scratch + MOST_STORED) : read_part(p, u64_at(c), out, n);
    if (got != SG_READ) return got;
    if (c[20] && n) memcpy(out, scratch + MOST_STORED, n);
    *len = n;
    return SG_READ;
}
