/* AES self-test against FIPS 197 / SP 800-38A vectors. */
#include <stdio.h>
#include <string.h>
#include <aes.h>

static int fails;

static void hex16(const uint8_t d[16], char out[33]) {
    static const char hexd[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        out[i * 2] = hexd[d[i] >> 4];
        out[i * 2 + 1] = hexd[d[i] & 15];
    }
    out[32] = 0;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

static void unhex(const char *s, uint8_t *out, int nbytes) {
    for (int i = 0; i < nbytes; i++)
        out[i] = (uint8_t)((hexval(s[i * 2]) << 4) | hexval(s[i * 2 + 1]));
}

static void check_block(const char *name, const uint8_t got[16], const char *want_hex) {
    char hx[33];
    uint8_t want[16];
    hex16(got, hx);
    unhex(want_hex, want, 16);
    int ok = memcmp(got, want, 16) == 0;
    printf("%s %s %s\n", ok ? "PASS" : "FAIL", name, hx);
    if (!ok) {
        printf("     want %s\n", want_hex);
        fails++;
    }
}

static void t_ecb(const char *name, const char *key_hex, int keylen,
                  const char *pt_hex, const char *ct_hex) {
    uint8_t key[32], pt[16], ct[16], back[16];
    aes_ctx ctx;
    unhex(key_hex, key, keylen);
    unhex(pt_hex, pt, 16);
    if (aes_init(&ctx, key, keylen) != 0) {
        printf("FAIL %s (init)\n", name);
        fails++;
        return;
    }
    aes_encrypt_block(&ctx, pt, ct);
    check_block(name, ct, ct_hex);
    aes_decrypt_block(&ctx, ct, back);
    if (memcmp(back, pt, 16) != 0) {
        printf("FAIL %s (decrypt roundtrip)\n", name);
        fails++;
    }
}

int main(void) {
    printf("=== AES self-test ===\n");

    /* FIPS 197 Appendix C examples (key = 00..0f/17/1f) */
    t_ecb("aes128", "000102030405060708090a0b0c0d0e0f", 16,
          "00112233445566778899aabbccddeeff",
          "69c4e0d86a7b0430d8cdb78070b4c55a");
    t_ecb("aes192", "000102030405060708090a0b0c0d0e0f1011121314151617", 24,
          "00112233445566778899aabbccddeeff",
          "dda97ca4864cdfe06eaf70a0ec0d7191");
    t_ecb("aes256", "000102030405060708090a0b0c0d0e0f"
                    "101112131415161718191a1b1c1d1e1f", 32,
          "00112233445566778899aabbccddeeff",
          "8ea2b7ca516745bfeafc49904b496089");

    /* SP 800-38A F.2.1 AES-128-CBC */
    {
        uint8_t key[16], iv[16], pt[64], ct[64], back[64], iv2[16];
        aes_ctx ctx;
        static const char *pt_hex =
            "6bc1bee22e409f96e93d7e117393172a"
            "ae2d8a571e03ac9c9eb76fac45af8e51"
            "30c81c46a35ce411e5fbc1191a0a52ef"
            "f69f2445df4f9b17ad2b417be66c3710";
        static const char *ct_hex =
            "7649abac8119b246cee98e9b12e9197d"
            "5086cb9b507219ee95db113a917678b2"
            "73bed6b8e3c1743b7116e69e22229516"
            "3ff1caa1681fac09120eca307586e1a7";
        unhex("2b7e151628aed2a6abf7158809cf4f3c", key, 16);
        unhex("000102030405060708090a0b0c0d0e0f", iv, 16);
        unhex(pt_hex, pt, 64);
        aes_init(&ctx, key, 16);
        memcpy(iv2, iv, 16);
        aes_cbc_encrypt(&ctx, iv2, pt, ct, 64);
        uint8_t want[64];
        unhex(ct_hex, want, 64);
        if (memcmp(ct, want, 64) == 0) printf("PASS cbc128-enc\n");
        else { printf("FAIL cbc128-enc\n"); fails++; }
        memcpy(iv2, iv, 16);
        aes_cbc_decrypt(&ctx, iv2, ct, back, 64);
        if (memcmp(back, pt, 64) == 0) printf("PASS cbc128-dec\n");
        else { printf("FAIL cbc128-dec\n"); fails++; }
    }

    printf("=== AES done fails=%d ===\n", fails);
    return fails;
}
