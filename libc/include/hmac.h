#ifndef HMAC_H
#define HMAC_H

#include <stddef.h>
#include <stdint.h>

/* HMAC-SHA256 (RFC 2104) with 64-byte block size. */
void hmac_sha256(const uint8_t *key, size_t key_len,
                 const uint8_t *msg, size_t msg_len,
                 uint8_t out[32]);

/* HKDF-SHA256 (RFC 5869): extract+expand.  Returns 0 on success,
 * -1 on bad parameters (out_len > 255*32).  salt may be NULL
 * (treated as HashLen zeros per the RFC). */
int hkdf_sha256(const uint8_t *salt, size_t salt_len,
                const uint8_t *ikm, size_t ikm_len,
                const uint8_t *info, size_t info_len,
                uint8_t *out, size_t out_len);

#endif
