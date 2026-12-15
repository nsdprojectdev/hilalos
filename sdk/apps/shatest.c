/* SHA-256 self-test against FIPS 180-4 example vectors. */
#include <stdio.h>
#include <string.h>
#include <sha256.h>
#include <hmac.h>

static int fails;

static void hex32(const uint8_t d[32], char out[65]) {
    static const char hexd[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[i * 2] = hexd[d[i] >> 4];
        out[i * 2 + 1] = hexd[d[i] & 15];
    }
    out[64] = 0;
}

static void check(const char *name, const uint8_t got[32], const char *want_hex) {
    char hx[65];
    hex32(got, hx);
    int ok = strcmp(hx, want_hex) == 0;
    printf("%s %s %s\n", ok ? "PASS" : "FAIL", name, hx);
    if (!ok) {
        printf("     want %s\n", want_hex);
        fails++;
    }
}

static void oneshot(const char *name, const void *data, size_t len, const char *want) {
    uint8_t d[32];
    sha256(data, len, d);
    check(name, d, want);
}

int main(void) {
    printf("=== SHA-256 self-test ===\n");

    oneshot("empty", "", 0,
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    oneshot("abc", "abc", 3,
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    oneshot("56byte", "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56,
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    /* streaming in 1-byte updates must match one-shot */
    {
        const char *m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        sha256_ctx c;
        uint8_t d[32];
        sha256_init(&c);
        for (size_t i = 0; m[i]; i++) sha256_update(&c, m + i, 1);
        sha256_final(&c, d);
        check("stream-56", d,
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    }

    /* chunked updates at block boundaries (55/56/64/65 bytes):
     * streaming result must equal one-shot for patterned data */
    {
        static const int lens[] = { 55, 56, 57, 63, 64, 65, 119, 120, 128, 129 };
        uint8_t buf[256];
        for (unsigned li = 0; li < sizeof(lens) / sizeof(lens[0]); li++) {
            int n = lens[li];
            for (int i = 0; i < n; i++) buf[i] = (uint8_t)(i * 31 + 7);
            uint8_t d1[32], d2[32];
            sha256(buf, n, d1);
            sha256_ctx c;
            sha256_init(&c);
            for (int off = 0; off < n; ) {
                int chunk = (off * 7 + 3) % 17 + 1;
                if (chunk > n - off) chunk = n - off;
                sha256_update(&c, buf + off, chunk);
                off += chunk;
            }
            sha256_final(&c, d2);
            if (memcmp(d1, d2, 32) != 0) {
                printf("FAIL boundary len=%d\n", n);
                fails++;
            }
        }
        printf("boundary streaming consistency done\n");
    }

    /* 1,000,000 x 'a' (streamed in 8 KiB chunks) */
    {
        sha256_ctx c;
        uint8_t d[32];
        static uint8_t chunk[8192];
        memset(chunk, 'a', sizeof(chunk));
        sha256_init(&c);
        int left = 1000000;
        while (left > 0) {
            int n = left > (int)sizeof(chunk) ? (int)sizeof(chunk) : left;
            sha256_update(&c, chunk, n);
            left -= n;
        }
        sha256_final(&c, d);
        check("million-a", d,
              "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    }

    /* HMAC-SHA256 (RFC 4231 test cases 1, 2, 6) */
    {
        uint8_t d[32];
        uint8_t k20[20];
        memset(k20, 0x0b, 20);
        hmac_sha256(k20, 20, (const uint8_t *)"Hi There", 8, d);
        check("hmac-tc1", d,
              "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
        hmac_sha256((const uint8_t *)"Jefe", 4,
                    (const uint8_t *)"what do ya want for nothing?", 28, d);
        check("hmac-tc2", d,
              "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
        uint8_t k131[131];
        memset(k131, 0xaa, sizeof(k131));
        hmac_sha256(k131, sizeof(k131),
                    (const uint8_t *)"Test Using Larger Than Block-Size Key - Hash Key First", 54, d);
        check("hmac-tc6", d,
              "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
    }

    /* HKDF-SHA256 (RFC 5869 test case 1) */
    {
        uint8_t ikm[22], salt[13], info[10], okm[42];
        for (int i = 0; i < 22; i++) ikm[i] = 0x0b;
        for (int i = 0; i < 13; i++) salt[i] = (uint8_t)i;
        for (int i = 0; i < 10; i++) info[i] = (uint8_t)(0xf0 + i);
        if (hkdf_sha256(salt, 13, ikm, 22, info, 10, okm, 42) != 0) {
            printf("FAIL hkdf-tc1 (rc)\n");
            fails++;
        } else {
            char hx[85];
            static const char hexd[] = "0123456789abcdef";
            for (int i = 0; i < 42; i++) {
                hx[i * 2] = hexd[okm[i] >> 4];
                hx[i * 2 + 1] = hexd[okm[i] & 15];
            }
            hx[84] = 0;
            int ok = strcmp(hx,
                "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf"
                "34007208d5b887185865") == 0;
            printf("%s hkdf-tc1 %s\n", ok ? "PASS" : "FAIL", hx);
            if (!ok) fails++;
        }
    }

    printf("=== SHA-256 done fails=%d ===\n", fails);
    return fails;
}
