/* Minimal X.509 DER parser (RSA certs), written for the TLS
 * client: pulls the public key, CNs, validity window and the
 * TBS/signature slices needed for self-signature checks.
 * Bounds-checked TLV walking only; anything unexpected is an
 * error, never a guess. */
#include <x509.h>
#include <string.h>
#include <sha256.h>
#include <rsa.h>

typedef struct {
    const uint8_t *p;
    const uint8_t *end;
} der_cur;

/* Read one TLV with an expected single-byte tag.  On success
 * the content pointer/length describe the value bytes and the
 * cursor advances past the element.  Returns 0 or -1. */
static int der_tlv(der_cur *c, uint8_t want,
                   const uint8_t **content, size_t *clen) {
    size_t len;
    uint8_t b0, lb;

    if (c->p >= c->end) return -1;
    b0 = c->p[0];
    if (b0 != want) return -1;
    if ((b0 & 0x1F) == 0x1F) return -1;    /* long tag form unsupported */
    if (c->end - c->p < 2) return -1;
    lb = c->p[1];
    if (lb & 0x80) {
        int n = lb & 0x7F;
        if (n == 0 || n > 4) return -1;    /* indefinite/>4B length */
        if ((size_t)(c->end - (c->p + 2)) < (size_t)n) return -1;
        len = 0;
        for (int i = 0; i < n; i++) len = (len << 8) | c->p[2 + i];
        if ((size_t)(c->end - (c->p + 2 + n)) < len) return -1;
        *content = c->p + 2 + n;
        *clen = len;
        c->p += 2 + n + len;
        return 0;
    }
    len = lb;
    if ((size_t)(c->end - (c->p + 2)) < len) return -1;
    *content = c->p + 2;
    *clen = len;
    c->p += 2 + len;
    return 0;
}

static int der_oid_is(const uint8_t *oid, size_t len,
                      const uint8_t *want, size_t wantlen) {
    return len == wantlen && memcmp(oid, want, wantlen) == 0;
}

static const uint8_t OID_SHA256_RSA[9] = {
    0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b
};
static const uint8_t OID_RSA[9] = {
    0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01
};
static const uint8_t OID_CN[3] = { 0x55, 0x04, 0x03 };
static const uint8_t OID_BASIC_CONSTRAINTS[3] = { 0x55, 0x1d, 0x13 };

/* Pull the CN (2.5.4.3) out of a Name value (content bytes of
 * the Name SEQUENCE). */
static void name_cn(const uint8_t *name, size_t len, char *out) {
    der_cur c = { name, name + len };
    const uint8_t *set, *seq, *oid, *val;
    size_t setlen, seqlen, oidlen, vallen;
    uint8_t vtag;

    out[0] = 0;
    while (c.p < c.end) {
        if (der_tlv(&c, 0x31, &set, &setlen) != 0) return;   /* SET */
        der_cur sc = { set, set + setlen };
        while (sc.p < sc.end) {
            if (der_tlv(&sc, 0x30, &seq, &seqlen) != 0) return;
            der_cur ac = { seq, seq + seqlen };
            const uint8_t *vp;
            size_t vlen;
            if (der_tlv(&ac, 0x06, &oid, &oidlen) != 0) return;
            if (ac.p >= ac.end) return;
            vtag = ac.p[0];
            vp = ac.p;
            {
                der_cur vc = ac;
                if (der_tlv(&vc, vtag, &val, &vallen) != 0) return;
            }
            if (!der_oid_is(oid, oidlen, OID_CN, sizeof(OID_CN))) continue;
            /* recognized string types copied as-is (BMPString
             * UTF-16BE: low byte of each pair when ASCII) */
            size_t n = 0;
            if (vtag == 0x1E) {
                for (size_t i = 1; i + 1 <= vallen && n < X509_CN_MAX - 1; i += 2)
                    out[n++] = (char)val[i];
            } else if (vtag == 0x0C || vtag == 0x13 || vtag == 0x16 ||
                       vtag == 0x14 || vtag == 0x1A || vtag == 0x1D) {
                while (n < vallen && n < X509_CN_MAX - 1) {
                    out[n] = (char)val[n];
                    n++;
                }
            } else {
                return;
            }
            out[n] = 0;
            (void)vp; (void)vlen;
            return;
        }
    }
}

/* Parse an ASN.1 time into "YYYY-MM-DD HH:MM:SS". */
static void fmt_time(const uint8_t *s, size_t len, uint8_t tag, char out[24]) {
    const char *mo, *dy, *hh, *mm, *ss;
    int year;

    out[0] = 0;
    if (tag == 0x17) {                     /* UTCTime YYMMDDHHMMSSZ */
        if (len < 12) return;
        int yy = (s[0] - '0') * 10 + (s[1] - '0');
        year = yy < 70 ? 2000 + yy : 1900 + yy;
        mo = (const char *)s + 2; dy = (const char *)s + 4;
        hh = (const char *)s + 6; mm = (const char *)s + 8; ss = (const char *)s + 10;
    } else if (tag == 0x18) {              /* GeneralizedTime YYYYMMDDHHMMSSZ */
        if (len < 14) return;
        year = (s[0] - '0') * 1000 + (s[1] - '0') * 100 +
               (s[2] - '0') * 10 + (s[3] - '0');
        mo = (const char *)s + 4; dy = (const char *)s + 6;
        hh = (const char *)s + 8; mm = (const char *)s + 10; ss = (const char *)s + 12;
    } else {
        return;
    }
    /* manual formatting (no snprintf dependency on %d widths) */
    {
        char *o = out;
        int y = year;
        char ydig[4];
        for (int i = 3; i >= 0; i--) { ydig[i] = (char)('0' + y % 10); y /= 10; }
        for (int i = 0; i < 4; i++) *o++ = ydig[i];
        *o++ = '-';
        *o++ = mo[0]; *o++ = mo[1]; *o++ = '-';
        *o++ = dy[0]; *o++ = dy[1]; *o++ = ' ';
        *o++ = hh[0]; *o++ = hh[1]; *o++ = ':';
        *o++ = mm[0]; *o++ = mm[1]; *o++ = ':';
        *o++ = ss[0]; *o++ = ss[1];
        *o = 0;
    }
}

static int oid_of_algid(const uint8_t *content, size_t len,
                        const uint8_t **oid, size_t *oidlen) {
    der_cur c = { content, content + len };
    return der_tlv(&c, 0x06, oid, oidlen);
}

static void strip_lead_zero(const uint8_t **p, size_t *len) {
    while (*len > 1 && (*p)[0] == 0x00) {
        (*p)++;
        (*len)--;
    }
}

int x509_parse(const uint8_t *der, size_t len, x509_cert *out) {
    der_cur top = { der, der + len };
    const uint8_t *cert, *tbs, *alg, *sigbits;
    size_t certlen, tbslen, alglen, siglen;
    der_cur c, tc;
    const uint8_t *oid;
    size_t oidlen;

    if (!der || !out || len < 16) return -1;
    memset(out, 0, sizeof(*out));

    if (der_tlv(&top, 0x30, &cert, &certlen) != 0) return -1;
    if (top.p != top.end) return -1;
    c.p = cert; c.end = cert + certlen;

    /* tbsCertificate (record exact slice for verification) */
    {
        const uint8_t *start = c.p;
        if (der_tlv(&c, 0x30, &tbs, &tbslen) != 0) return -1;
        out->tbs = start;
        out->tbs_len = (size_t)(c.p - start);
    }
    tc.p = tbs; tc.end = tbs + tbslen;

    /* outer signatureAlgorithm must be sha256WithRSAEncryption */
    if (der_tlv(&c, 0x30, &alg, &alglen) != 0) return -1;
    if (oid_of_algid(alg, alglen, &oid, &oidlen) != 0) return -1;
    if (!der_oid_is(oid, oidlen, OID_SHA256_RSA, sizeof(OID_SHA256_RSA)))
        return -1;

    /* signatureValue BIT STRING */
    if (der_tlv(&c, 0x03, &sigbits, &siglen) != 0) return -1;
    if (siglen < 1 || sigbits[0] != 0) return -1;
    out->sig = sigbits + 1;
    out->sig_len = siglen - 1;

    /* TBS body */
    if (tc.p < tc.end && tc.p[0] == 0xA0) {           /* [0] version */
        const uint8_t *v;
        size_t vl;
        if (der_tlv(&tc, 0xA0, &v, &vl) != 0) return -1;
    }
    {
        const uint8_t *serial;
        size_t slen;
        if (der_tlv(&tc, 0x02, &serial, &slen) != 0) return -1;   /* serial */
    }
    if (der_tlv(&tc, 0x30, &alg, &alglen) != 0) return -1;         /* signature */
    if (oid_of_algid(alg, alglen, &oid, &oidlen) != 0) return -1;
    if (!der_oid_is(oid, oidlen, OID_SHA256_RSA, sizeof(OID_SHA256_RSA)))
        return -1;

    /* issuer Name (record full TLV slice) */
    {
        const uint8_t *start = tc.p;
        const uint8_t *nm;
        size_t nmlen;
        if (der_tlv(&tc, 0x30, &nm, &nmlen) != 0) return -1;
        out->issuer_der = start;
        out->issuer_len = (size_t)(tc.p - start);
        name_cn(nm, nmlen, out->issuer_cn);
    }

    /* validity */
    {
        const uint8_t *val, *t1, *t2;
        size_t vallen, l1, l2;
        uint8_t tag1, tag2;
        if (der_tlv(&tc, 0x30, &val, &vallen) != 0) return -1;
        der_cur vc = { val, val + vallen };
        if (vc.p >= vc.end) return -1;
        tag1 = vc.p[0];
        if (der_tlv(&vc, tag1, &t1, &l1) != 0) return -1;
        if (vc.p >= vc.end) return -1;
        tag2 = vc.p[0];
        if (der_tlv(&vc, tag2, &t2, &l2) != 0) return -1;
        fmt_time(t1, l1, tag1, out->not_before);
        fmt_time(t2, l2, tag2, out->not_after);
    }

    /* subject Name */
    {
        const uint8_t *start = tc.p;
        const uint8_t *nm;
        size_t nmlen;
        if (der_tlv(&tc, 0x30, &nm, &nmlen) != 0) return -1;
        out->subject_der = start;
        out->subject_len = (size_t)(tc.p - start);
        name_cn(nm, nmlen, out->subject_cn);
    }

    /* subjectPublicKeyInfo */
    {
        const uint8_t *spki, *a2, *bits;
        size_t spkilen, a2len, bitslen;
        der_cur sc, ic;
        const uint8_t *rsaseq;
        size_t rsaseqlen;
        if (der_tlv(&tc, 0x30, &spki, &spkilen) != 0) return -1;
        sc.p = spki; sc.end = spki + spkilen;
        if (der_tlv(&sc, 0x30, &a2, &a2len) != 0) return -1;
        if (oid_of_algid(a2, a2len, &oid, &oidlen) != 0) return -1;
        if (!der_oid_is(oid, oidlen, OID_RSA, sizeof(OID_RSA))) return -1;
        if (der_tlv(&sc, 0x03, &bits, &bitslen) != 0) return -1;
        if (bitslen < 1 || bits[0] != 0) return -1;
        ic.p = bits + 1; ic.end = bits + bitslen;
        if (der_tlv(&ic, 0x30, &rsaseq, &rsaseqlen) != 0) return -1;
        {
            der_cur rc = { rsaseq, rsaseq + rsaseqlen };
            const uint8_t *num;
            size_t numlen;
            if (der_tlv(&rc, 0x02, &num, &numlen) != 0) return -1;
            strip_lead_zero(&num, &numlen);
            if (numlen > sizeof(out->n)) return -1;
            memcpy(out->n, num, numlen);
            out->nlen = numlen;
            if (der_tlv(&rc, 0x02, &num, &numlen) != 0) return -1;
            strip_lead_zero(&num, &numlen);
            if (numlen > sizeof(out->e)) return -1;
            memcpy(out->e, num, numlen);
            out->elen = numlen;
        }
    }

    /* optional [1]/[2] unique IDs, [3] extensions: scan for
     * BasicConstraints to note CA status. */
    while (tc.p < tc.end) {
        uint8_t tag = tc.p[0];
        const uint8_t *content;
        size_t clen;
        if (tag == 0xA3) {
            if (der_tlv(&tc, 0xA3, &content, &clen) != 0) return -1;
            der_cur ec = { content, content + clen };
            const uint8_t *seqs;
            size_t seqlen;
            if (der_tlv(&ec, 0x30, &seqs, &seqlen) != 0) return -1;
            der_cur xc = { seqs, seqs + seqlen };
            while (xc.p < xc.end) {
                const uint8_t *ext, *eoid, *eval;
                size_t extlen, eoidlen, evallen;
                if (der_tlv(&xc, 0x30, &ext, &extlen) != 0) return -1;
                der_cur ac = { ext, ext + extlen };
                if (der_tlv(&ac, 0x06, &eoid, &eoidlen) != 0) return -1;
                if (ac.p < ac.end && ac.p[0] == 0x01) {  /* critical BOOLEAN */
                    const uint8_t *b;
                    size_t bl;
                    if (der_tlv(&ac, 0x01, &b, &bl) != 0) return -1;
                }
                if (der_tlv(&ac, 0x04, &eval, &evallen) != 0) return -1;
                if (der_oid_is(eoid, eoidlen, OID_BASIC_CONSTRAINTS,
                               sizeof(OID_BASIC_CONSTRAINTS))) {
                    der_cur bc = { eval, eval + evallen };
                    const uint8_t *bseq;
                    size_t bseqlen;
                    if (der_tlv(&bc, 0x30, &bseq, &bseqlen) == 0) {
                        der_cur ic2 = { bseq, bseq + bseqlen };
                        if (ic2.p < ic2.end && ic2.p[0] == 0x01) {
                            const uint8_t *b;
                            size_t bl;
                            if (der_tlv(&ic2, 0x01, &b, &bl) == 0 &&
                                bl >= 1 && b[0] != 0)
                                out->is_ca = 1;
                        }
                    }
                }
            }
        } else {
            if (der_tlv(&tc, tag, &content, &clen) != 0) return -1;
        }
    }

    return 0;
}

int x509_name_is_self_issued(const x509_cert *c) {
    if (!c || !c->issuer_der || !c->subject_der) return 0;
    return c->issuer_len == c->subject_len &&
           memcmp(c->issuer_der, c->subject_der, c->issuer_len) == 0;
}

int x509_verify_self(const x509_cert *c) {
    uint8_t digest[32];
    if (!c || !c->tbs || c->nlen == 0) return -1;
    sha256(c->tbs, c->tbs_len, digest);
    return rsa_verify_sha256(c->n, c->nlen, c->e, c->elen,
                             digest, c->sig, c->sig_len);
}
