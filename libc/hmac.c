/* HMAC-SHA256 (RFC 2104) and HKDF-SHA256 (RFC 5869), written
 * from the specifications on top of the libc SHA-256. */
#include <hmac.h>
#include <sha256.h>
#include <string.h>

#define HMAC_BLOCK 64

void hmac_sha256(const uint8_t *key, size_t key_len,
                 const uint8_t *msg, size_t msg_len,
                 uint8_t out[32]) {
    uint8_t kpad[HMAC_BLOCK];
    uint8_t pad[HMAC_BLOCK];
    uint8_t inner[32];
    sha256_ctx ctx;
    int i;

    memset(kpad, 0, sizeof(kpad));
    if (key_len > HMAC_BLOCK) {
        uint8_t khash[32];
        sha256(key, key_len, khash);
        memcpy(kpad, khash, 32);
    } else if (key_len > 0) {
        memcpy(kpad, key, key_len);
    }

    for (i = 0; i < HMAC_BLOCK; i++) pad[i] = (uint8_t)(kpad[i] ^ 0x36);
    sha256_init(&ctx);
    sha256_update(&ctx, pad, HMAC_BLOCK);
    if (msg_len > 0) sha256_update(&ctx, msg, msg_len);
    sha256_final(&ctx, inner);

    for (i = 0; i < HMAC_BLOCK; i++) pad[i] = (uint8_t)(kpad[i] ^ 0x5c);
    sha256_init(&ctx);
    sha256_update(&ctx, pad, HMAC_BLOCK);
    sha256_update(&ctx, inner, 32);
    sha256_final(&ctx, out);
}

int hkdf_sha256(const uint8_t *salt, size_t salt_len,
                const uint8_t *ikm, size_t ikm_len,
                const uint8_t *info, size_t info_len,
                uint8_t *out, size_t out_len) {
    uint8_t prk[32];
    uint8_t t[32];
    size_t done = 0;
    uint8_t counter = 1;

    if (!ikm || !out) return -1;
    if (out_len > 255 * 32) return -1;

    if (!salt) {
        uint8_t zeros[32];
        memset(zeros, 0, sizeof(zeros));
        hmac_sha256(zeros, 32, ikm, ikm_len, prk);
    } else {
        hmac_sha256(salt, salt_len, ikm, ikm_len, prk);
    }

    while (done < out_len) {
        /* T(i) = HMAC(PRK, T(i-1) || info || i), T(0) empty */
        uint8_t block[32 + 1024 + 1];
        size_t blen = 0;
        if (counter > 1) {
            memcpy(block, t, 32);
            blen = 32;
        }
        if (info_len > 0 && info) {
            if (32 + info_len + 1 > sizeof(block)) return -1;
            memcpy(block + blen, info, info_len);
            blen += info_len;
        }
        block[blen++] = counter;
        hmac_sha256(prk, 32, block, blen, t);
        {
            size_t take = out_len - done;
            if (take > 32) take = 32;
            memcpy(out + done, t, take);
            done += take;
        }
        counter++;
    }
    return 0;
}
