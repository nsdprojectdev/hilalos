/* Minimal TLS 1.2 client (RFC 5246), RSA key exchange with
 * TLS_RSA_WITH_AES_128_CBC_SHA256, written from the spec on
 * top of the libc SHA-256/HMAC/AES/RSA/X.509 primitives.
 * Trust model v1: the peer certificate must self-verify
 * (x509_verify_self); the negotiated identity is reported via
 * peer_cn for the caller/log.  Record protection is
 * explicit-IV AES-128-CBC with encrypt-then-MAC HMAC-SHA256
 * semantics of the TLS CBC construction (MAC-then-pad-then-
 * encrypt per RFC 5246 §6.2.3). */
#include <tls.h>
#include <sha256.h>
#include <hmac.h>
#include <x509.h>
#include <rsa.h>
#include <string.h>
#include <stdlib.h>

#define TLS_VER 0x0303u
#define REC_CLIENT_HELLO 1
#define REC_SERVER_HELLO 2
#define REC_CERTIFICATE 11
#define REC_KEY_EXCHANGE 16
#define REC_FINISHED 20
#define CT_CHANGE_CIPHER 20
#define CT_ALERT 21
#define CT_HANDSHAKE 22
#define CT_APP 23
#define CIPHER_SUITE 0x003cu   /* TLS_RSA_WITH_AES_128_CBC_SHA256 */

void tls_init_ctx(tls_ctx *ctx, void *io_ctx,
                  tls_io_write_fn wr, tls_io_read_fn rd, tls_rng_fn rng) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->io_ctx = io_ctx;
    ctx->io_write = wr;
    ctx->io_read = rd;
    ctx->rng = rng;
}

static void tlog(tls_ctx *ctx, const char *m) {
    if (ctx->log) ctx->log(m);
}

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static int io_read_exact(tls_ctx *ctx, uint8_t *buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        int r = ctx->io_read(ctx->io_ctx, buf + got, len - got);
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

static int io_write_all(tls_ctx *ctx, const uint8_t *buf, size_t len) {
    return ctx->io_write(ctx->io_ctx, buf, len);
}

/* TLS PRF (RFC 5246 §5): P_hash(secret, seed) expanded, where
 * seed = label || seed_material. */
static void tls_prf(const uint8_t *secret, size_t secret_len,
                    const char *label, const uint8_t *seed, size_t seed_len,
                    uint8_t *out, size_t out_len) {
    uint8_t label_seed[256];
    size_t llen = strlen(label);
    size_t slen = llen + seed_len;
    uint8_t a[32];
    size_t done = 0;

    if (slen > sizeof(label_seed)) slen = sizeof(label_seed);
    memcpy(label_seed, label, llen);
    if (seed_len) memcpy(label_seed + llen, seed, seed_len > sizeof(label_seed) - llen ? sizeof(label_seed) - llen : seed_len);

    hmac_sha256(secret, secret_len, label_seed, slen, a);
    while (done < out_len) {
        uint8_t msg[32 + 256];
        sha256_ctx hc;
        uint8_t inner[32];
        size_t mlen = 32;
        memcpy(msg, a, 32);
        memcpy(msg + 32, label_seed, slen);
        (void)hc; (void)inner;
        hmac_sha256(secret, secret_len, msg, mlen + slen, a);
        {
            size_t take = out_len - done;
            if (take > 32) take = 32;
            memcpy(out + done, a, take);
            done += take;
        }
    }
}

/* ---- record layer ---- */

static int write_record_plain(tls_ctx *ctx, uint8_t type,
                              const uint8_t *payload, size_t plen) {
    uint8_t hdr[5];
    hdr[0] = type;
    put16(hdr + 1, (uint16_t)TLS_VER);
    put16(hdr + 3, (uint16_t)plen);
    if (io_write_all(ctx, hdr, 5) != 0) return -1;
    if (plen && io_write_all(ctx, payload, plen) != 0) return -1;
    return 0;
}

/* MAC over seq || type || ver || len || fragment (RFC 5246 6.2.3.1) */
static void record_mac(const uint8_t *mac_key,
                       uint64_t seq, uint8_t type, uint16_t ver,
                       const uint8_t *frag, size_t frag_len,
                       uint8_t out[32]) {
    uint8_t hdr[13];
    sha256_ctx c;
    uint8_t inner[32];
    int i;

    for (i = 0; i < 8; i++) hdr[i] = (uint8_t)(seq >> (56 - i * 8));
    hdr[8] = type;
    put16(hdr + 9, ver);
    put16(hdr + 11, (uint16_t)frag_len);

    /* HMAC computed manually to stream the fragment */
    {
        uint8_t kpad[64];
        uint8_t pad[64];
        memset(kpad, 0, sizeof(kpad));
        memcpy(kpad, mac_key, 32);
        for (i = 0; i < 64; i++) pad[i] = (uint8_t)(kpad[i] ^ 0x36);
        sha256_init(&c);
        sha256_update(&c, pad, 64);
        sha256_update(&c, hdr, 13);
        if (frag_len) sha256_update(&c, frag, frag_len);
        sha256_final(&c, inner);
        for (i = 0; i < 64; i++) pad[i] = (uint8_t)(kpad[i] ^ 0x5c);
        sha256_init(&c);
        sha256_update(&c, pad, 64);
        sha256_update(&c, inner, 32);
        sha256_final(&c, out);
    }
}

static int write_record_encrypted(tls_ctx *ctx, uint8_t type,
                                  const uint8_t *plain, size_t plen) {
    uint8_t iv[16];
    uint8_t mac[32];
    uint8_t *rec;
    size_t pad_len, frag_len, total, i;
    uint8_t hdr[5];
    int rc = -1;

    if (!ctx->rng || ctx->rng(iv, 16) != 0) return -1;
    record_mac(ctx->mac_key_c, ctx->seq_c, type, (uint16_t)TLS_VER,
               plain, plen, mac);
    total = plen + 32;
    pad_len = 16 - (total & 15);
    if (pad_len == 0) pad_len = 16;
    frag_len = total + pad_len;
    rec = (uint8_t *)malloc(16 + frag_len);
    if (!rec) return -1;
    memcpy(rec, iv, 16);
    memcpy(rec + 16, plain, plen);
    memcpy(rec + 16 + plen, mac, 32);
    for (i = 0; i < pad_len; i++)
        rec[16 + total + i] = (uint8_t)(pad_len - 1);
    {
        uint8_t ivtmp[16];
        memcpy(ivtmp, iv, 16);
        aes_cbc_encrypt(&ctx->aes_c, ivtmp, rec + 16, rec + 16, frag_len);
    }
    hdr[0] = type;
    put16(hdr + 1, (uint16_t)TLS_VER);
    put16(hdr + 3, (uint16_t)(16 + frag_len));
    if (io_write_all(ctx, hdr, 5) == 0 &&
        io_write_all(ctx, rec, 16 + frag_len) == 0)
        rc = 0;
    ctx->seq_c++;
    free(rec);
    return rc;
}

/* Read one TLS record (plain or, when cipher_on, decrypted).
 * Plaintext lands in ctx->rx_left (length *out_len), type in
 * *type_out.  For encrypted records the MAC is verified. */
static int read_record(tls_ctx *ctx, int cipher_on,
                       uint8_t *type_out, size_t *out_len) {
    uint8_t hdr[5];
    uint16_t ver, rlen;
    size_t cap = sizeof(ctx->rx_rec);

    if (io_read_exact(ctx, hdr, 5) != 0) return -1;
    *type_out = hdr[0];
    ver = (uint16_t)((hdr[1] << 8) | hdr[2]);
    rlen = (uint16_t)((hdr[3] << 8) | hdr[4]);
    if (rlen > cap) return -1;
    if (io_read_exact(ctx, ctx->rx_rec, rlen) != 0) return -1;

    if (!cipher_on) {
        if (rlen > sizeof(ctx->rx_left)) return -1;
        memcpy(ctx->rx_left, ctx->rx_rec, rlen);
        *out_len = rlen;
        return 0;
    }

    /* encrypted: IV(16) || CBC(plain || MAC || pad) */
    if (rlen < 32 + 16) return -1;
    {
        uint8_t iv[16];
        size_t ct_len = rlen - 16;
        size_t mac_off, pad_len, plen;
        uint8_t padlast;
        memcpy(iv, ctx->rx_rec, 16);
        aes_cbc_decrypt(&ctx->aes_s, iv, ctx->rx_rec + 16,
                        ctx->rx_left, ct_len);
        padlast = ctx->rx_left[ct_len - 1];
        pad_len = (size_t)padlast + 1;
        if (pad_len > ct_len || pad_len < 1) return -1;
        if (ct_len - pad_len < 32) return -1;
        for (size_t i = 0; i < pad_len; i++)
            if (ctx->rx_left[ct_len - 1 - i] != padlast) return -1;
        plen = ct_len - pad_len - 32;
        mac_off = plen;
        {
            uint8_t mac[32];
            record_mac(ctx->mac_key_s, ctx->seq_s, *type_out, ver,
                       ctx->rx_left, plen, mac);
            if (memcmp(mac, ctx->rx_left + mac_off, 32) != 0) return -1;
        }
        ctx->seq_s++;
        *out_len = plen;
        return 0;
    }
}

/* ---- handshake ---- */

static int hs_append(tls_ctx *ctx, const uint8_t *msg, size_t len) {
    if (ctx->hs_len + len > sizeof(ctx->hs)) return -1;
    memcpy(ctx->hs + ctx->hs_len, msg, len);
    ctx->hs_len += len;
    return 0;
}

/* Read one handshake message into hs_stream, consuming from it.
 * Returns body ptr/len (valid until next fill) and type.
 * Appends to transcript unless defer_transcript (Finished). */
static int hs_next(tls_ctx *ctx, uint8_t *type_out,
                   const uint8_t **body, size_t *body_len,
                   int defer_transcript) {
    for (;;) {
        size_t avail = ctx->hs_stream_len - ctx->hs_stream_pos;
        if (avail >= 4) {
            const uint8_t *h = ctx->hs_stream + ctx->hs_stream_pos;
            size_t blen = ((size_t)h[1] << 16) | ((size_t)h[2] << 8) | h[3];
            if (avail >= 4 + blen) {
                *type_out = h[0];
                *body = h + 4;
                *body_len = blen;
                ctx->hs_stream_pos += 4 + blen;
                if (!defer_transcript) {
                    if (hs_append(ctx, h, 4 + blen) != 0) return -1;
                }
                return 0;
            }
        }
        /* need more: compact, then read another record */
        if (ctx->hs_stream_pos > 0) {
            memmove(ctx->hs_stream, ctx->hs_stream + ctx->hs_stream_pos,
                    ctx->hs_stream_len - ctx->hs_stream_pos);
            ctx->hs_stream_len -= ctx->hs_stream_pos;
            ctx->hs_stream_pos = 0;
        }
        if (ctx->hs_stream_len >= sizeof(ctx->hs_stream)) return -1;
        {
            uint8_t rtype;
            size_t rlen;
            if (read_record(ctx, 0, &rtype, &rlen) != 0) return -1;
            if (rtype != CT_HANDSHAKE) return -1;
            if (ctx->hs_stream_len + rlen > sizeof(ctx->hs_stream)) return -1;
            memcpy(ctx->hs_stream + ctx->hs_stream_len,
                   ctx->rx_left, rlen);
            ctx->hs_stream_len += rlen;
        }
    }
}

static int hs_send(tls_ctx *ctx, uint8_t type,
                   const uint8_t *body, size_t body_len) {
    uint8_t *rec = (uint8_t *)malloc(body_len + 4);
    int rc;
    if (!rec) return -1;
    rec[0] = type;
    rec[1] = (uint8_t)(body_len >> 16);
    rec[2] = (uint8_t)(body_len >> 8);
    rec[3] = (uint8_t)(body_len);
    if (body_len) memcpy(rec + 4, body, body_len);
    if (hs_append(ctx, rec, body_len + 4) != 0) { free(rec); return -1; }
    rc = write_record_plain(ctx, CT_HANDSHAKE, rec, body_len + 4);
    free(rec);
    return rc;
}

static void hs_hash(tls_ctx *ctx, uint8_t out[32]) {
    sha256(ctx->hs, ctx->hs_len, out);
}

int tls_connect(tls_ctx *ctx, const char *hostname) {
    uint8_t *body;
    size_t blen;
    uint8_t srv_type;
    const uint8_t *srv_body;
    size_t srv_len;
    x509_cert cert;
    uint8_t cert_der_sha[32];

    if (!ctx || !ctx->io_write || !ctx->io_read || !ctx->rng) return -1;
    if (!hostname) hostname = "";

    /* ClientHello */
    {
        size_t host_len = strlen(hostname);
        size_t ext_len = 0;
        body = (uint8_t *)malloc(2 + 32 + 1 + 2 + 2 + 1 + 2 + 1024);
        if (!body) return -1;
        blen = 0;
        put16(body + blen, (uint16_t)TLS_VER); blen += 2;
        if (ctx->rng(body + blen, 32) != 0) { free(body); return -1; }
        memcpy(ctx->client_random, body + blen, 32);
        blen += 32;
        body[blen++] = 0;                        /* session id len */
        put16(body + blen, 2); blen += 2;        /* suites len */
        put16(body + blen, CIPHER_SUITE); blen += 2;
        body[blen++] = 1;                        /* compression len */
        body[blen++] = 0;                        /* null compression */
        if (host_len > 0) ext_len = 2 + 4 + 3 + host_len;
        put16(body + blen, (uint16_t)ext_len); blen += 2;
        if (host_len > 0) {
            put16(body + blen, 0x0000); blen += 2;          /* server_name */
            put16(body + blen, (uint16_t)(3 + host_len)); blen += 2;
            put16(body + blen, (uint16_t)(1 + host_len + 2)); blen += 2;
            body[blen++] = 0;                               /* name_type */
            put16(body + blen, (uint16_t)host_len); blen += 2;
            memcpy(body + blen, hostname, host_len);
            blen += host_len;
        }
        tlog(ctx, "tls: ClientHello");
        if (hs_send(ctx, REC_CLIENT_HELLO, body, blen) != 0) {
            free(body);
            return -1;
        }
        free(body);
    }

    /* ServerHello */
    if (hs_next(ctx, &srv_type, &srv_body, &srv_len, 0) != 0) return -1;
    if (srv_type != REC_SERVER_HELLO) return -1;
    if (srv_len < 2 + 32 + 1 + 2 + 1) return -1;
    if (((srv_body[0] << 8) | srv_body[1]) != TLS_VER) return -1;
    memcpy(ctx->server_random, srv_body + 2, 32);
    {
        size_t p = 34;
        uint8_t sid_len = srv_body[p++];
        p += sid_len;
        if (p + 3 > srv_len) return -1;
        if (((srv_body[p] << 8) | srv_body[p + 1]) != CIPHER_SUITE)
            return -1;
    }
    tlog(ctx, "tls: ServerHello ok");

    /* Certificate */
    if (hs_next(ctx, &srv_type, &srv_body, &srv_len, 0) != 0) return -1;
    if (srv_type != REC_CERTIFICATE) return -1;
    if (srv_len < 3 + 3) return -1;
    {
        size_t list_len = ((size_t)srv_body[0] << 16) |
                          ((size_t)srv_body[1] << 8) | srv_body[2];
        size_t cert_len;
        if (list_len + 3 != srv_len) return -1;
        cert_len = ((size_t)srv_body[3] << 16) |
                   ((size_t)srv_body[4] << 8) | srv_body[5];
        if (3 + 3 + cert_len > srv_len) return -1;
        if (x509_parse(srv_body + 6, cert_len, &cert) != 0) return -1;
        sha256(srv_body + 6, cert_len, cert_der_sha);
        memcpy(ctx->peer_cert_sha256, cert_der_sha, 32);
        memcpy(ctx->peer_cn, cert.subject_cn, sizeof(ctx->peer_cn));
        ctx->cert_verified = (x509_verify_self(&cert) == 0);
        if (ctx->log) {
            char buf[96];
            /* keep the log single-line and malloc-free */
            const char *pre = "tls: cert CN=";
            size_t o = 0;
            const char *s;
            for (s = pre; *s && o < sizeof(buf) - 1; s++) buf[o++] = *s;
            for (s = cert.subject_cn; *s && o < sizeof(buf) - 1; s++) buf[o++] = *s;
            buf[o] = 0;
            ctx->log(buf);
        }
        if (!ctx->cert_verified) {
            tlog(ctx, "tls: cert signature check FAILED");
            return -1;
        }
        tlog(ctx, "tls: Certificate ok (self-signed verified)");
    }

    /* ServerHelloDone */
    if (hs_next(ctx, &srv_type, &srv_body, &srv_len, 0) != 0) return -1;
    if (srv_type != 14) return -1;
    tlog(ctx, "tls: ServerHelloDone");

    /* ClientKeyExchange: RSA-encrypt pre-master secret */
    {
        uint8_t pms[48];
        uint8_t *ct;
        size_t ctl;
        pms[0] = 0x03;
        pms[1] = 0x03;
        if (ctx->rng(pms + 2, 46) != 0) return -1;
        ct = (uint8_t *)malloc(cert.nlen + 16);
        if (!ct) return -1;
        ctl = 0;
        {
            int r = rsa_pkcs1_encrypt(cert.n, cert.nlen, cert.e, cert.elen,
                                      pms, 48, ctx->rng, ct);
            if (r < 0) { free(ct); return -1; }
            ctl = (size_t)r;
        }
        if (hs_send(ctx, REC_KEY_EXCHANGE, ct, ctl) != 0) {
            free(ct);
            return -1;
        }
        free(ct);

        /* master secret + key block */
        {
            uint8_t seed[64];
            uint8_t kb[128];
            memcpy(seed, ctx->client_random, 32);
            memcpy(seed + 32, ctx->server_random, 32);
            /* recompute PMS bytes are still in pms[] */
            tls_prf(pms, 48, "master secret", seed, 64,
                    ctx->master_secret, 48);
            memcpy(seed, ctx->server_random, 32);
            memcpy(seed + 32, ctx->client_random, 32);
            tls_prf(ctx->master_secret, 48, "key expansion", seed, 64,
                    kb, sizeof(kb));
            memcpy(ctx->mac_key_c, kb, 32);
            memcpy(ctx->mac_key_s, kb + 32, 32);
            aes_init(&ctx->aes_c, kb + 64, 16);
            aes_init(&ctx->aes_s, kb + 80, 16);
            /* kb[96..128] are the (unused for TLS 1.2 explicit-IV
             * CBC) implicit IVs */
        }

        /* ChangeCipherSpec + Finished (client) */
        {
            static const uint8_t ccs = 1;
            uint8_t digest[32];
            uint8_t vd[12];
            if (write_record_plain(ctx, CT_CHANGE_CIPHER, &ccs, 1) != 0)
                return -1;
            hs_hash(ctx, digest);
            tls_prf(ctx->master_secret, 48, "client finished",
                    digest, 32, vd, 12);
            /* append Finished to transcript AFTER hashing */
            {
                uint8_t fin[16];
                fin[0] = REC_FINISHED;
                fin[1] = 0; fin[2] = 0; fin[3] = 12;
                memcpy(fin + 4, vd, 12);
                if (hs_append(ctx, fin, 16) != 0) return -1;
                if (write_record_encrypted(ctx, CT_HANDSHAKE, fin, 16) != 0)
                    return -1;
            }
        }
        tlog(ctx, "tls: client Finished sent");

        /* Server ChangeCipherSpec (plaintext), then Finished */
        {
            uint8_t rtype;
            size_t rlen;
            if (read_record(ctx, 0, &rtype, &rlen) != 0) return -1;
            if (rtype != CT_CHANGE_CIPHER || rlen != 1 || ctx->rx_left[0] != 1)
                return -1;
        }
        {
            uint8_t rtype;
            size_t rlen;
            uint8_t expect[12];
            uint8_t digest[32];
            if (read_record(ctx, 1, &rtype, &rlen) != 0) return -1;
            if (rtype != CT_HANDSHAKE) return -1;
            if (rlen != 16 || ctx->rx_left[0] != REC_FINISHED) return -1;
            hs_hash(ctx, digest);
            tls_prf(ctx->master_secret, 48, "server finished",
                    digest, 32, expect, 12);
            if (memcmp(ctx->rx_left + 4, expect, 12) != 0) {
                tlog(ctx, "tls: server Finished verify FAILED");
                return -1;
            }
            /* commit server Finished to transcript */
            {
                uint8_t fin[16];
                memcpy(fin, ctx->rx_left, 16);
                hs_append(ctx, fin, 16);
            }
        }
        tlog(ctx, "tls: handshake complete");
    }
    return 0;
}

int tls_send(tls_ctx *ctx, const uint8_t *data, size_t len) {
    size_t off = 0;
    if (!ctx || (!data && len)) return -1;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > 16384) chunk = 16384;
        if (write_record_encrypted(ctx, CT_APP, data + off, chunk) != 0)
            return -1;
        off += chunk;
    }
    return 0;
}

int tls_recv(tls_ctx *ctx, uint8_t *buf, size_t cap) {
    if (ctx->rx_left_len > 0) {
        size_t n = ctx->rx_left_len < cap ? ctx->rx_left_len : cap;
        memcpy(buf, ctx->rx_left, n);
        if (n < ctx->rx_left_len)
            memmove(ctx->rx_left, ctx->rx_left + n, ctx->rx_left_len - n);
        ctx->rx_left_len -= n;
        return (int)n;
    }
    for (;;) {
        uint8_t rtype;
        size_t rlen;
        if (read_record(ctx, 1, &rtype, &rlen) != 0) return -1;
        if (rtype == CT_APP) {
            size_t n = rlen < cap ? rlen : cap;
            memcpy(buf, ctx->rx_left, n);
            if (rlen > n) {
                memmove(ctx->rx_left, ctx->rx_left + n, rlen - n);
                ctx->rx_left_len = rlen - n;
            }
            return (int)n;
        }
        if (rtype == CT_ALERT) {
            /* close_notify = 0 (level 1, description 0) */
            if (rlen >= 2 && ctx->rx_left[0] == 1 && ctx->rx_left[1] == 0)
                return 0;
            return -1;
        }
        return -1;
    }
}

void tls_close(tls_ctx *ctx) {
    static const uint8_t close_notify[2] = { 1, 0 };
    if (!ctx || !ctx->io_write) return;
    /* best-effort encrypted close_notify; state reset */
    write_record_encrypted(ctx, CT_ALERT, close_notify, 2);
    ctx->seq_c = 0;
    ctx->seq_s = 0;
    ctx->rx_left_len = 0;
    ctx->hs_len = 0;
}
