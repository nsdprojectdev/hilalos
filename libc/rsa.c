/* RSA on a small fixed-capacity bignum core, written from the
 * PKCS #1 definitions.  Integers are little-endian u32 limb
 * arrays (max 4096 bits).  Modular multiplication uses the
 * double-and-add method (no division/Montgomery): invariantly
 * all intermediates stay below 2*modulus, so one conditional
 * subtraction per step suffices.  Slow but small and obviously
 * correct; scratch space is heap-allocated per operation. */
#include <rsa.h>
#include <stdlib.h>
#include <string.h>

#define BN_LIMBS 128
#define BN_BYTES (BN_LIMBS * 4)

typedef struct {
    uint32_t w[BN_LIMBS];
    int len;                 /* used limbs, 0 = value zero */
} bn_t;

typedef struct {
    bn_t res;
    bn_t base;
    bn_t acc;
    bn_t shifted;
} bn_scratch;

static void bn_norm(bn_t *a) {
    while (a->len > 0 && a->w[a->len - 1] == 0) a->len--;
}

static void bn_zero(bn_t *a) {
    memset(a->w, 0, sizeof(a->w));
    a->len = 0;
}

static void bn_from_be(bn_t *a, const uint8_t *in, size_t len) {
    bn_zero(a);
    if (len > BN_BYTES) len = BN_BYTES;
    for (size_t i = 0; i < len; i++) {
        size_t from_end = len - 1 - i;
        a->w[from_end / 4] |= (uint32_t)in[i] << ((from_end % 4) * 8);
    }
    a->len = (int)((len + 3) / 4);
    bn_norm(a);
}

static void bn_to_be(const bn_t *a, uint8_t *out, size_t outlen) {
    memset(out, 0, outlen);
    for (size_t i = 0; i < outlen; i++) {
        size_t from_end = outlen - 1 - i;
        uint32_t limb = (from_end / 4 < (size_t)a->len) ? a->w[from_end / 4] : 0;
        out[i] = (uint8_t)(limb >> ((from_end % 4) * 8));
    }
}

static int bn_cmp(const bn_t *a, const bn_t *b) {
    if (a->len != b->len) return a->len > b->len ? 1 : -1;
    for (int i = a->len - 1; i >= 0; i--) {
        if (a->w[i] != b->w[i]) return a->w[i] > b->w[i] ? 1 : -1;
    }
    return 0;
}

/* out = a + b (out may alias a or b) */
static void bn_add(bn_t *out, const bn_t *a, const bn_t *b) {
    uint32_t tmp[BN_LIMBS];
    uint64_t carry = 0;
    int n = a->len > b->len ? a->len : b->len;
    for (int i = 0; i < n; i++) {
        uint64_t s = carry + (i < a->len ? a->w[i] : 0) +
                     (i < b->len ? b->w[i] : 0);
        tmp[i] = (uint32_t)s;
        carry = s >> 32;
    }
    if (carry && n < BN_LIMBS) tmp[n++] = (uint32_t)carry;
    memcpy(out->w, tmp, (size_t)n * 4);
    out->len = n;
    bn_norm(out);
}

/* out = a - b, requires a >= b */
static void bn_sub(bn_t *out, const bn_t *a, const bn_t *b) {
    uint32_t tmp[BN_LIMBS];
    uint64_t borrow = 0;
    for (int i = 0; i < a->len; i++) {
        uint64_t sub = (i < b->len ? b->w[i] : 0) + borrow;
        uint64_t av = a->w[i];
        tmp[i] = (uint32_t)(av - sub);
        borrow = av < sub ? 1 : 0;
    }
    memcpy(out->w, tmp, (size_t)a->len * 4);
    out->len = a->len;
    bn_norm(out);
}

/* out = a << 1 (may alias) */
static void bn_shl1(bn_t *out, const bn_t *a) {
    uint32_t tmp[BN_LIMBS];
    uint32_t carry = 0;
    int n = a->len;
    for (int i = 0; i < n; i++) {
        tmp[i] = (a->w[i] << 1) | carry;
        carry = a->w[i] >> 31;
    }
    if (carry && n < BN_LIMBS) tmp[n++] = carry;
    memcpy(out->w, tmp, (size_t)n * 4);
    out->len = n;
    bn_norm(out);
}

/* out = (a * b) mod m, all inputs < m (a,b reduced by caller or
 * by the loop invariant).  Double-and-add over b's bits. */
static void bn_mulmod(bn_scratch *sc, bn_t *out,
                      const bn_t *a, const bn_t *b, const bn_t *m) {
    bn_zero(&sc->acc);
    sc->shifted = *a;
    int bits = 0;
    for (int i = b->len - 1; i >= 0; i--) {
        if (b->w[i]) {
            bits = i * 32;
            for (int bit = 31; bit >= 0; bit--)
                if ((b->w[i] >> bit) & 1u) { bits += bit + 1; break; }
            break;
        }
    }
    for (int i = 0; i < bits; i++) {
        if ((b->w[i / 32] >> (i % 32)) & 1u) {
            bn_add(&sc->acc, &sc->acc, &sc->shifted);
            if (bn_cmp(&sc->acc, m) >= 0)
                bn_sub(&sc->acc, &sc->acc, m);
        }
        bn_shl1(&sc->shifted, &sc->shifted);
        if (bn_cmp(&sc->shifted, m) >= 0)
            bn_sub(&sc->shifted, &sc->shifted, m);
    }
    *out = sc->acc;
}

/* out = base^exp mod mod (exp read MSB-first) */
static void bn_modexp(bn_scratch *sc, bn_t *out,
                      const bn_t *base, const bn_t *exp, const bn_t *mod) {
    bn_t result;
    bn_zero(&result);
    if (bn_cmp(mod, &result) > 0) result.w[0] = 1, result.len = 1;
    if (bn_cmp(&result, mod) >= 0) bn_zero(&result);  /* mod == 1 */
    int top = -1;
    for (int i = exp->len - 1; i >= 0 && top < 0; i--) {
        if (exp->w[i]) {
            for (int bit = 31; bit >= 0; bit--) {
                if ((exp->w[i] >> bit) & 1u) { top = i * 32 + bit; break; }
            }
        }
    }
    for (int i = top; i >= 0; i--) {
        bn_mulmod(sc, &result, &result, &result, mod);
        if ((exp->w[i / 32] >> (i % 32)) & 1u)
            bn_mulmod(sc, &result, &result, base, mod);
    }
    *out = result;
}

static int rsa_op(const uint8_t *n, size_t nlen,
                  const uint8_t *exp, size_t explen,
                  const uint8_t *in, size_t inlen, uint8_t *out) {
    bn_scratch *sc;
    bn_t mod, e, msg;
    int rc = -1;

    if (!n || !exp || !in || !out) return -1;
    if (nlen == 0 || nlen > BN_BYTES) return -1;
    if (explen == 0 || explen > BN_BYTES) return -1;
    if (inlen > nlen) return -1;

    sc = (bn_scratch *)malloc(sizeof(bn_scratch));
    if (!sc) return -1;

    bn_from_be(&mod, n, nlen);
    bn_from_be(&e, exp, explen);
    bn_from_be(&msg, in, inlen);
    if (bn_cmp(&msg, &mod) >= 0)
        bn_sub(&msg, &msg, &mod);          /* in < 2^bits; one sub is
                                              enough when inlen <= nlen
                                              and mod is full-size; for
                                              safety loop while >=. */
    while (bn_cmp(&msg, &mod) >= 0)
        bn_sub(&msg, &msg, &mod);

    bn_modexp(sc, &sc->res, &msg, &e, &mod);
    bn_to_be(&sc->res, out, nlen);
    rc = 0;
    free(sc);
    return rc;
}

int rsa_pub_op(const uint8_t *n, size_t nlen,
               const uint8_t *e, size_t elen,
               const uint8_t *in, size_t inlen, uint8_t *out) {
    return rsa_op(n, nlen, e, elen, in, inlen, out);
}

int rsa_priv_op(const uint8_t *n, size_t nlen,
                const uint8_t *d, size_t dlen,
                const uint8_t *in, size_t inlen, uint8_t *out) {
    return rsa_op(n, nlen, d, dlen, in, inlen, out);
}

/* ---- PKCS #1 v1.5 ---- */

int rsa_pkcs1_encrypt(const uint8_t *n, size_t nlen,
                      const uint8_t *e, size_t elen,
                      const uint8_t *msg, size_t msglen,
                      rsa_rng_fn rng, uint8_t *out) {
    uint8_t *em;
    size_t pslen, i;
    int rc = -1;

    if (!n || !e || !msg || !rng || !out) return -1;
    if (msglen + 11 > nlen) return -1;
    em = (uint8_t *)malloc(nlen);
    if (!em) return -1;
    pslen = nlen - msglen - 3;
    em[0] = 0x00;
    em[1] = 0x02;
    i = 2;
    while (i < 2 + pslen) {
        uint8_t rb[64];
        size_t want = 2 + pslen - i;
        if (want > sizeof(rb)) want = sizeof(rb);
        if (rng(rb, want) != 0) goto done;
        for (size_t j = 0; j < want; j++) {
            uint8_t b = rb[j];
            if (b) em[i++] = b;
        }
    }
    em[2 + pslen] = 0x00;
    memcpy(em + 3 + pslen, msg, msglen);
    rc = rsa_pub_op(n, nlen, e, elen, em, nlen, out);
done:
    free(em);
    return rc == 0 ? (int)nlen : -1;
}

int rsa_pkcs1_decrypt(const uint8_t *n, size_t nlen,
                      const uint8_t *d, size_t dlen,
                      const uint8_t *in, size_t inlen,
                      uint8_t *out, size_t outcap) {
    uint8_t *em;
    size_t i = 2, mlen;
    int rc = -1;

    if (!n || !d || !in || !out) return -1;
    if (inlen != nlen) return -1;
    em = (uint8_t *)malloc(nlen);
    if (!em) return -1;
    if (rsa_priv_op(n, nlen, d, dlen, in, inlen, em) != 0) goto done;
    if (em[0] != 0x00 || em[1] != 0x02) goto done;
    while (i < nlen && em[i] != 0x00) i++;
    if (i >= nlen) goto done;              /* no separator */
    if (i < 10) goto done;                 /* PS at least 8 bytes */
    mlen = nlen - i - 1;
    if (mlen > outcap) goto done;
    memcpy(out, em + i + 1, mlen);
    rc = (int)mlen;
done:
    free(em);
    return rc;
}

/* DigestInfo prefix for SHA-256 (RFC 8017 §9.2 note 1):
 * SEQUENCE { SEQUENCE { OID sha256, NULL }, OCTET STRING } */
static const uint8_t DIGESTINFO_SHA256[19] = {
    0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48,
    0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20
};

int rsa_sign_sha256(const uint8_t *n, size_t nlen,
                    const uint8_t *d, size_t dlen,
                    const uint8_t digest[32], uint8_t *sig) {
    uint8_t *em;
    size_t pslen, i;
    int rc = -1;

    if (!n || !d || !digest || !sig) return -1;
    if (nlen < sizeof(DIGESTINFO_SHA256) + 32 + 11) return -1;
    em = (uint8_t *)malloc(nlen);
    if (!em) return -1;
    pslen = nlen - (sizeof(DIGESTINFO_SHA256) + 32) - 3;
    em[0] = 0x00;
    em[1] = 0x01;
    for (i = 0; i < pslen; i++) em[2 + i] = 0xFF;
    em[2 + pslen] = 0x00;
    memcpy(em + 3 + pslen, DIGESTINFO_SHA256, sizeof(DIGESTINFO_SHA256));
    memcpy(em + 3 + pslen + sizeof(DIGESTINFO_SHA256), digest, 32);
    rc = rsa_priv_op(n, nlen, d, dlen, em, nlen, sig);
    free(em);
    return rc;
}

int rsa_verify_sha256(const uint8_t *n, size_t nlen,
                      const uint8_t *e, size_t elen,
                      const uint8_t digest[32],
                      const uint8_t *sig, size_t siglen) {
    uint8_t *em;
    size_t pslen, i;
    int ok = 0;

    if (!n || !e || !digest || !sig) return -1;
    if (siglen != nlen) return -1;
    if (nlen < sizeof(DIGESTINFO_SHA256) + 32 + 11) return -1;
    em = (uint8_t *)malloc(nlen);
    if (!em) return -1;
    if (rsa_pub_op(n, nlen, e, elen, sig, siglen, em) != 0) goto done;
    pslen = nlen - (sizeof(DIGESTINFO_SHA256) + 32) - 3;
    if (em[0] != 0x00 || em[1] != 0x01) goto done;
    for (i = 0; i < pslen; i++)
        if (em[2 + i] != 0xFF) goto done;
    if (em[2 + pslen] != 0x00) goto done;
    if (memcmp(em + 3 + pslen, DIGESTINFO_SHA256,
               sizeof(DIGESTINFO_SHA256)) != 0) goto done;
    if (memcmp(em + 3 + pslen + sizeof(DIGESTINFO_SHA256),
               digest, 32) != 0) goto done;
    ok = 1;
done:
    free(em);
    return ok ? 0 : -1;
}
