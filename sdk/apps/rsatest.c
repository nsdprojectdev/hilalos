/* RSA self-test: textbook vector, PKCS#1 v1.5 encrypt/decrypt
 * roundtrip + OpenSSL-produced ciphertext, sign/verify. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <rsa.h>
#include <sha256.h>
#define RSAKEY_N_HEX "b896511936d4ee1b22e9b22b0376bd0087b0f74fdd3be090c2a89de97bcfbeb54bc340d4937de6362e0348511464dad58b5de1625df65cd148745e44943ff5c11a31616030dd627cf17aa88ad338f7f4af23935766b722217b0de2250a8169dc5dd386b7c8561eb37824d1c586bd88e55c5a58b79e6488d6ff84d5ff732bc5c1"
#define RSAKEY_E_HEX "010001"
#define RSAKEY_D_HEX "62d0b5a195e4ef82bf71f3db6b0349b2daf135b41f6f4a8cb468a800b2334898ad725d666f7eda9aee8efb4bcc6b216b682c5dd7d70d682af16aba7c6410c9722857cf800f993668744d98d9f0a58fc48231dae3a1522aa06cf5c6b53dd37976c789a9bae175f052e400ed23a1ddf2adfdb0cd5ef48453553320d5df84ea8e41"
#define RSAKEY_CT_HEX "3301c0cf6e3bdf81e1ecac83be3dc2fcb6c3faba0158bc0d226a92ae4c0df96d6fd3daa82ffe1e197b46638768501e42300bd2e9d41db59ac336b7a844f04820344bc79c5e1d69d125ebfa287b9f36e412c061602e85511be3e45dd69688565c8f00df2dd9bacb8180e16539295423e5a0c44d31924cde2c55759a7a473d8225"


static int fails;

static int hv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
}

static int unhex(const char *s, uint8_t *out) {
    int n = 0;
    while (s[2 * n] && s[2 * n + 1]) {
        out[n] = (uint8_t)((hv(s[2 * n]) << 4) | hv(s[2 * n + 1]));
        n++;
    }
    return n;
}

/* deterministic xorshift RNG for tests (predictable PS bytes) */
static uint32_t rng_state = 0x12345678u;
static int test_rng(uint8_t *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        rng_state ^= rng_state << 13;
        rng_state ^= rng_state >> 17;
        rng_state ^= rng_state << 5;
        buf[i] = (uint8_t)(rng_state >> 24);
    }
    return 0;
}

static void check(const char *name, int ok) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) fails++;
}

int main(void) {
    printf("=== RSA self-test ===\n");

    /* Textbook vector: n=3233 e=17 d=2753, 65 -> 2790 */
    {
        static const uint8_t n[2] = {0x0C, 0xA1};
        static const uint8_t e[1] = {0x11};
        static const uint8_t d[2] = {0x0A, 0xC1};
        static const uint8_t m[2] = {0x00, 65};
        uint8_t c[2], back[2];
        check("textbook-enc",
              rsa_pub_op(n, 2, e, 1, m, 2, c) == 0 && c[0] == 0x0A && c[1] == 0xE6);
        check("textbook-dec",
              rsa_priv_op(n, 2, d, 2, c, 2, back) == 0 &&
              back[0] == 0 && back[1] == 65);
    }

    /* 1024-bit key generated with OpenSSL (embedded constants) */
    {
        uint8_t n[128], e[3], d[128];
        int nlen = unhex(RSAKEY_N_HEX, n);
        int elen = unhex(RSAKEY_E_HEX, e);
        int dlen = unhex(RSAKEY_D_HEX, d);
        const char *msg = "hello hilalos";
        size_t msglen = strlen(msg);
        uint8_t ct[128], pt[128], sig[128];
        int ctl;

        /* OpenSSL-produced PKCS#1 v1.5 ciphertext of the same msg */
        uint8_t ossl_ct[128];
        int ossl_len = unhex(RSAKEY_CT_HEX, ossl_ct);
        int pl = rsa_pkcs1_decrypt(n, nlen, d, dlen, ossl_ct, ossl_len,
                                   pt, sizeof(pt));
        check("openssl-ct-decrypt",
              pl == (int)msglen && memcmp(pt, msg, msglen) == 0);

        /* own encrypt -> decrypt roundtrip */
        ctl = rsa_pkcs1_encrypt(n, nlen, e, elen,
                                (const uint8_t *)msg, msglen, test_rng, ct);
        check("pkcs1-enc-len", ctl == nlen);
        pl = rsa_pkcs1_decrypt(n, nlen, d, dlen, ct, ctl, pt, sizeof(pt));
        check("pkcs1-roundtrip",
              pl == (int)msglen && memcmp(pt, msg, msglen) == 0);

        /* sign/verify over SHA-256("abc") */
        uint8_t digest[32];
        sha256("abc", 3, digest);
        check("sign", rsa_sign_sha256(n, nlen, d, dlen, digest, sig) == 0);
        check("verify-ok",
              rsa_verify_sha256(n, nlen, e, elen, digest, sig, nlen) == 0);
        sig[10] ^= 0x01;
        check("verify-tamper-fails",
              rsa_verify_sha256(n, nlen, e, elen, digest, sig, nlen) != 0);
    }

    printf("=== RSA done fails=%d ===\n", fails);
    return fails;
}
