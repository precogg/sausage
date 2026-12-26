/* libsodium as tools/build_deps.ts builds it, against the published texts in vectors.h (ADR 0095, section 3). It tests the
 * library and nothing of ours: the seal has vectors of its own. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sodium.h>

#include "vectors.h"

enum { MOST = 512 };

static int checks = 0, failed = 0;

static void check(int ok, const char *what) {
    checks++;
    if (ok) return;
    failed++;
    printf("FAILED: %s\n", what);
}

/* The bytes of a vector. Its length is told by the text, so a bad one cannot pass as an empty one. */
static size_t bytes(unsigned char *out, const char *hex) {
    size_t length = 0;
    const char *end = NULL;
    if (sodium_hex2bin(out, MOST, hex, strlen(hex), NULL, &length, &end) != 0 || *end != 0 || length == 0 || length * 2 != strlen(hex)) {
        printf("not hex: %.40s...\n", hex);
        exit(1);
    }
    return length;
}

static int is(const unsigned char *got, const char *hex) {
    unsigned char want[MOST];
    return memcmp(got, want, bytes(want, hex)) == 0;
}

static void aead(void) {
    for (size_t i = 0; i < sizeof AEAD / sizeof *AEAD; i++) {
        unsigned char key[MOST], nonce[MOST], aad[MOST], plain[MOST], sealed[MOST], tag[MOST];
        const char *name = AEAD[i].name;
        check(bytes(key, AEAD[i].key) == crypto_aead_chacha20poly1305_IETF_KEYBYTES, name);
        check(bytes(nonce, AEAD[i].nonce) == crypto_aead_chacha20poly1305_IETF_NPUBBYTES, name);
        const size_t aad_length = bytes(aad, AEAD[i].aad), length = bytes(plain, AEAD[i].plain);
        check(bytes(sealed, AEAD[i].sealed) == length && bytes(tag, AEAD[i].tag) == crypto_aead_chacha20poly1305_IETF_ABYTES, name);

        /* In place, as the seal will do it. */
        unsigned char text[MOST], made[crypto_aead_chacha20poly1305_IETF_ABYTES];
        memcpy(text, plain, length);
        crypto_aead_chacha20poly1305_ietf_encrypt_detached(text, made, NULL, text, length, aad, aad_length, NULL, nonce, key);
        check(memcmp(text, sealed, length) == 0, "ChaCha20-Poly1305 seals to other bytes than the text says");
        check(memcmp(made, tag, sizeof made) == 0, "ChaCha20-Poly1305 makes another tag than the text says");
        check(crypto_aead_chacha20poly1305_ietf_decrypt_detached(text, NULL, text, length, tag, aad, aad_length, nonce, key) == 0 &&
                  memcmp(text, plain, length) == 0,
              "ChaCha20-Poly1305 does not open what the text says");

        struct { unsigned char *bytes; size_t length; } parts[] = {{sealed, length}, {tag, sizeof made}, {aad, aad_length}, {nonce, 12}, {key, 32}};
        for (size_t part = 0; part < sizeof parts / sizeof *parts; part++) {
            for (size_t at = 0; at < parts[part].length; at++) {
                parts[part].bytes[at] ^= 1;
                check(crypto_aead_chacha20poly1305_ietf_decrypt_detached(text, NULL, sealed, length, tag, aad, aad_length, nonce, key) != 0,
                      "ChaCha20-Poly1305 opens what was changed");
                parts[part].bytes[at] ^= 1;
            }
        }
    }
}

static void map(void) {
    for (size_t i = 0; i < sizeof MAP / sizeof *MAP; i++) {
        unsigned char from[MOST], to[crypto_core_ristretto255_BYTES];
        check(bytes(from, MAP[i][0]) == crypto_core_ristretto255_HASHBYTES, "RFC 9496, A.3: the length");
        check(crypto_core_ristretto255_from_hash(to, from) == 0 && is(to, MAP[i][1]), "RFC 9496, A.3: the map gives another element");
    }
}

/* scalar times point is product. */
static void times(const char *scalar, const char *point, const char *product, const char *what) {
    unsigned char s[MOST], p[MOST], out[crypto_scalarmult_ristretto255_BYTES];
    check(bytes(s, scalar) == sizeof out && bytes(p, point) == sizeof out, what);
    check(crypto_scalarmult_ristretto255(out, s, p) == 0 && is(out, product), what);
}

static void cpace(void) {
    unsigned char string[MOST], hash[crypto_hash_sha512_BYTES], generator[crypto_core_ristretto255_BYTES];
    crypto_hash_sha512(hash, string, bytes(string, GENERATOR_STRING));
    check(is(hash, HASH), "CPace B.3.1: SHA-512 of the generator string");
    check(crypto_core_ristretto255_from_hash(generator, hash) == 0 && is(generator, GENERATOR), "CPace B.3.1: the generator");
    times(SCALAR_A, GENERATOR, POINT_A, "CPace B.3.2: Ya");
    times(SCALAR_B, GENERATOR, POINT_B, "CPace B.3.3: Yb");
    times(SCALAR_A, POINT_B, SECRET, "CPace B.3.4: K, from ya and Yb");
    times(SCALAR_B, POINT_A, SECRET, "CPace B.3.4: K, from yb and Ya");
    times(SCALAR, POINT, PRODUCT, "CPace B.3.10: scalar_mult_vfy");

    /* B.3.11, by the return of the multiplication: is_valid_point takes the neutral element, which has to end a join. */
    unsigned char scalar[MOST], point[MOST], out[crypto_scalarmult_ristretto255_BYTES];
    bytes(scalar, SCALAR);
    bytes(point, BAD_POINT);
    check(crypto_scalarmult_ristretto255(out, scalar, point) != 0, "CPace B.3.11: a point that is none is taken");
    memset(point, 0, sizeof point);
    check(crypto_scalarmult_ristretto255(out, scalar, point) != 0, "CPace B.3.11: the neutral element is taken");
}

int main(void) {
    if (sodium_init() != 0) {
        printf("FAILED: sodium_init\n");
        return 1;
    }
    check(strcmp(sodium_version_string(), SODIUM_VERSION_STRING) == 0, "the library is of another version than its headers");
    check(sodium_library_minimal() == 0, "the library is the minimal one");
    aead();
    map();
    cpace();
    printf("libsodium %s: %d checks, %d failed\n", sodium_version_string(), checks, failed);
    return failed != 0;
}
