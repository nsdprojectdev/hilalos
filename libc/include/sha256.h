#ifndef SHA256_H
#define SHA256_H

#include <stddef.h>
#include <stdint.h>

/* SHA-256 (FIPS 180-4) streaming context. */
typedef struct {
    uint32_t h[8];
    uint64_t total_len;
    uint8_t  buf[64];
    uint32_t buf_len;
} sha256_ctx;

void sha256_init(sha256_ctx *ctx);
void sha256_update(sha256_ctx *ctx, const void *data, size_t len);
void sha256_final(sha256_ctx *ctx, uint8_t out[32]);

/* One-shot convenience wrapper. */
void sha256(const void *data, size_t len, uint8_t out[32]);

#endif
