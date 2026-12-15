#ifndef TLS_H
#define TLS_H

#include <stddef.h>
#include <stdint.h>
#include <aes.h>

/* Minimal TLS 1.2 client (TLS_RSA_WITH_AES_128_CBC_SHA256):
 * RSA key exchange, PKCS#1 v1.5 signatures, X.509 self-signed
 * server certificate check (demo trust: the caller inspects
 * peer_cn / cert_verified; upgrading to chain verification is
 * left to the application).  Record layer is explicit-IV
 * AES-128-CBC with HMAC-SHA256 (MAC-then-encrypt), per RFC 5246.
 *
 * Transport is injected as callbacks (the app owns the socket):
 *   write_all / read_exact return 0 on success.
 * rng supplies all randomness (client random, pre-master,
 * per-record IVs). */

typedef int (*tls_io_write_fn)(void *ctx, const uint8_t *buf, size_t len);
typedef int (*tls_io_read_fn)(void *ctx, uint8_t *buf, size_t len);
typedef int (*tls_rng_fn)(uint8_t *buf, size_t len);

#define TLS_HS_MAX 16384u

typedef struct {
    tls_io_write_fn io_write;
    tls_io_read_fn io_read;
    tls_rng_fn rng;
    void *io_ctx;
    void (*log)(const char *msg);

    uint8_t client_random[32];
    uint8_t server_random[32];
    uint8_t master_secret[48];
    uint8_t mac_key_c[32], mac_key_s[32];
    aes_ctx aes_c, aes_s;
    uint64_t seq_c, seq_s;

    uint8_t hs[TLS_HS_MAX];        /* handshake transcript */
    size_t hs_len;
    uint8_t hs_stream[TLS_HS_MAX]; /* received handshake bytes */
    size_t hs_stream_len;
    size_t hs_stream_pos;

    uint8_t rx_rec[18432];
    uint8_t rx_left[16384];
    size_t rx_left_len;

    char peer_cn[64];
    int cert_verified;             /* peer cert self-signature ok */
    uint8_t peer_cert_sha256[32];  /* fingerprint for pinning */
} tls_ctx;

void tls_init_ctx(tls_ctx *ctx, void *io_ctx,
                  tls_io_write_fn wr, tls_io_read_fn rd, tls_rng_fn rng);

/* Full handshake.  hostname is used for SNI and informational
 * CN reporting.  Returns 0 on success, -1 on failure. */
int tls_connect(tls_ctx *ctx, const char *hostname);

/* Send application data (fragmented into <=16 KiB records).
 * Returns 0 ok, -1 error. */
int tls_send(tls_ctx *ctx, const uint8_t *data, size_t len);

/* Receive application data into buf (one record at a time,
 * leftover kept for the next call).  Returns byte count,
 * 0 on clean EOF (close_notify / peer close), -1 on error. */
int tls_recv(tls_ctx *ctx, uint8_t *buf, size_t cap);

/* Send close_notify and reset cipher state.  Idempotent. */
void tls_close(tls_ctx *ctx);

#endif
