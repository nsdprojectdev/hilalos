#ifndef X509_H
#define X509_H

#include <stddef.h>
#include <stdint.h>

/* Minimal X.509 (DER) certificate parsing for TLS client use:
 * extracts the RSA public key, subject/issuer CN, validity
 * window and the TBS/signature for self-signature checks.
 * Trust decisions stay with the caller (TOFU pinning or a
 * chain verifier built on these primitives). */

#define X509_CN_MAX 64

typedef struct {
    uint8_t n[512];
    size_t nlen;
    uint8_t e[512];
    size_t elen;
    char subject_cn[X509_CN_MAX];
    char issuer_cn[X509_CN_MAX];
    char not_before[24];       /* "YYYY-MM-DD HH:MM:SS" (parsed) */
    char not_after[24];
    const uint8_t *tbs;        /* slice of the cert buffer */
    size_t tbs_len;
    const uint8_t *sig;        /* BIT STRING payload */
    size_t sig_len;
    const uint8_t *subject_der;
    size_t subject_len;
    const uint8_t *issuer_der;
    size_t issuer_len;
    int is_ca;
} x509_cert;

int x509_parse(const uint8_t *der, size_t len, x509_cert *out);
int x509_name_is_self_issued(const x509_cert *c);
int x509_verify_self(const x509_cert *c);

#endif
