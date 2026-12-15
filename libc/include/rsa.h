#ifndef RSA_H
#define RSA_H

#include <stddef.h>
#include <stdint.h>

/* RSA (PKCS #1) on a small self-written bignum core.
 * Keys and blocks are big-endian byte strings; modulus up to
 * 4096 bits (512 bytes).  Padding randomness for encryption is
 * supplied through a callback so the caller picks the entropy
 * source (e.g. /dev/random). */

#define RSA_MAX_BYTES 512

/* Raw textbook operations: out = in^exp mod n (modulus-sized
 * output, leading zeros kept).  Returns 0 on success. */
int rsa_pub_op(const uint8_t *n, size_t nlen,
               const uint8_t *e, size_t elen,
               const uint8_t *in, size_t inlen, uint8_t *out);
int rsa_priv_op(const uint8_t *n, size_t nlen,
                const uint8_t *d, size_t dlen,
                const uint8_t *in, size_t inlen, uint8_t *out);

/* PKCS #1 v1.5 encryption padding: EM = 00 02 PS 00 M with PS
 * nonzero bytes from rng.  Returns ciphertext length (= nlen)
 * or -1. */
typedef int (*rsa_rng_fn)(uint8_t *buf, size_t len);
int rsa_pkcs1_encrypt(const uint8_t *n, size_t nlen,
                      const uint8_t *e, size_t elen,
                      const uint8_t *msg, size_t msglen,
                      rsa_rng_fn rng, uint8_t *out);
/* Returns message length or -1 on padding error. */
int rsa_pkcs1_decrypt(const uint8_t *n, size_t nlen,
                      const uint8_t *d, size_t dlen,
                      const uint8_t *in, size_t inlen,
                      uint8_t *out, size_t outcap);

/* PKCS #1 v1.5 signatures over a SHA-256 digest:
 * EM = 00 01 FF..FF 00 DigestInfo-prefix || H. */
int rsa_sign_sha256(const uint8_t *n, size_t nlen,
                    const uint8_t *d, size_t dlen,
                    const uint8_t digest[32], uint8_t *sig);
int rsa_verify_sha256(const uint8_t *n, size_t nlen,
                      const uint8_t *e, size_t elen,
                      const uint8_t digest[32],
                      const uint8_t *sig, size_t siglen);

#endif
