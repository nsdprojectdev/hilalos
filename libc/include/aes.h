#ifndef AES_H
#define AES_H

#include <stddef.h>
#include <stdint.h>

/* AES (FIPS 197) block cipher, 128/192/256-bit keys.
 * The S-box is generated at init from the GF(2^8) inverse +
 * affine transform, not embedded as a table. */
typedef struct {
    uint8_t rk[240];   /* round key bytes: (Nr+1)*16, max AES-256 */
    int rounds;        /* Nr: 10, 12 or 14 */
} aes_ctx;

int aes_init(aes_ctx *ctx, const uint8_t *key, size_t key_len);
void aes_encrypt_block(const aes_ctx *ctx, const uint8_t in[16], uint8_t out[16]);
void aes_decrypt_block(const aes_ctx *ctx, const uint8_t in[16], uint8_t out[16]);

/* CBC chaining over whole blocks (len must be a multiple of 16;
 * padding is the caller's job).  iv is updated in place. */
void aes_cbc_encrypt(const aes_ctx *ctx, uint8_t iv[16],
                     const uint8_t *in, uint8_t *out, size_t len);
void aes_cbc_decrypt(const aes_ctx *ctx, uint8_t iv[16],
                     const uint8_t *in, uint8_t *out, size_t len);

#endif
