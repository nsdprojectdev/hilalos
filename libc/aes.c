/* AES block cipher (FIPS 197), written from the specification.
 * SubBytes uses an S-box generated at run time: multiplicative
 * inverse in GF(2^8) modulo x^8+x^4+x^3+x+1, then the affine
 * transform s = 0x63 ^ x ^ rotl(x,1..4).  MixColumns uses the
 * xtime carry rule of the same field. */
#include <aes.h>
#include <string.h>

static uint8_t sbox[256];
static uint8_t inv_sbox[256];
static int tables_ready;

static uint8_t gf_xtime(uint8_t a) {
    return (uint8_t)((a << 1) ^ ((a & 0x80) ? 0x1b : 0x00));
}

static uint8_t gf_mul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    while (b) {
        if (b & 1) r ^= a;
        a = gf_xtime(a);
        b >>= 1;
    }
    return r;
}

static uint8_t gf_inv(uint8_t a) {
    uint8_t r = 1, base = a;
    int e = 254;
    if (a == 0) return 0;
    while (e) {
        if (e & 1) r = gf_mul(r, base);
        base = gf_mul(base, base);
        e >>= 1;
    }
    return r;
}

static uint8_t rotl8(uint8_t x, int n) {
    return (uint8_t)((x << n) | (x >> (8 - n)));
}

static void aes_make_tables(void) {
    if (tables_ready) return;
    for (int i = 0; i < 256; i++) {
        uint8_t inv = gf_inv((uint8_t)i);
        uint8_t s = (uint8_t)(inv ^ rotl8(inv, 1) ^ rotl8(inv, 2) ^
                              rotl8(inv, 3) ^ rotl8(inv, 4) ^ 0x63);
        sbox[i] = s;
        inv_sbox[s] = (uint8_t)i;
    }
    tables_ready = 1;
}

static const uint8_t AES_RCON[11] = {
    0x00, 0x01, 0x02, 0x04, 0x08, 0x10,
    0x20, 0x40, 0x80, 0x1b, 0x36
};

int aes_init(aes_ctx *ctx, const uint8_t *key, size_t key_len) {
    uint32_t w[60];
    int Nk, Nr, i;

    if (!ctx || !key) return -1;
    if (key_len == 16) Nk = 4;
    else if (key_len == 24) Nk = 6;
    else if (key_len == 32) Nk = 8;
    else return -1;
    Nr = Nk + 6;
    aes_make_tables();

    for (i = 0; i < Nk; i++)
        w[i] = ((uint32_t)key[i * 4] << 24) | ((uint32_t)key[i * 4 + 1] << 16) |
               ((uint32_t)key[i * 4 + 2] << 8) | (uint32_t)key[i * 4 + 3];

    for (i = Nk; i < 4 * (Nr + 1); i++) {
        uint32_t t = w[i - 1];
        if (i % Nk == 0) {
            /* RotWord then SubWord, xor Rcon into the top byte */
            t = ((uint32_t)sbox[(t >> 16) & 0xFF] << 24) |
                ((uint32_t)sbox[(t >> 8) & 0xFF] << 16) |
                ((uint32_t)sbox[t & 0xFF] << 8) |
                (uint32_t)sbox[(t >> 24) & 0xFF];
            t ^= (uint32_t)AES_RCON[i / Nk] << 24;
        } else if (Nk > 6 && i % Nk == 4) {
            t = ((uint32_t)sbox[(t >> 24) & 0xFF] << 24) |
                ((uint32_t)sbox[(t >> 16) & 0xFF] << 16) |
                ((uint32_t)sbox[(t >> 8) & 0xFF] << 8) |
                (uint32_t)sbox[t & 0xFF];
        }
        w[i] = w[i - Nk] ^ t;
    }

    for (i = 0; i < 4 * (Nr + 1); i++) {
        ctx->rk[i * 4]     = (uint8_t)(w[i] >> 24);
        ctx->rk[i * 4 + 1] = (uint8_t)(w[i] >> 16);
        ctx->rk[i * 4 + 2] = (uint8_t)(w[i] >> 8);
        ctx->rk[i * 4 + 3] = (uint8_t)(w[i]);
    }
    ctx->rounds = Nr;
    return 0;
}

/* State layout: st[c*4 + r] is row r, column c (FIPS input mapping). */

static void add_round_key(uint8_t st[16], const uint8_t *rk) {
    for (int i = 0; i < 16; i++) st[i] ^= rk[i];
}

static void sub_bytes(uint8_t st[16]) {
    for (int i = 0; i < 16; i++) st[i] = sbox[st[i]];
}

static void inv_sub_bytes(uint8_t st[16]) {
    for (int i = 0; i < 16; i++) st[i] = inv_sbox[st[i]];
}

static void shift_rows(uint8_t st[16]) {
    uint8_t t[16];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            t[c * 4 + r] = st[((c + r) & 3) * 4 + r];
    memcpy(st, t, 16);
}

static void inv_shift_rows(uint8_t st[16]) {
    uint8_t t[16];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            t[c * 4 + r] = st[((c - r) & 3) * 4 + r];
    memcpy(st, t, 16);
}

static void mix_columns(uint8_t st[16]) {
    for (int c = 0; c < 4; c++) {
        uint8_t *s = st + c * 4;
        uint8_t a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
        uint8_t x0 = gf_xtime(a0), x1 = gf_xtime(a1),
                x2 = gf_xtime(a2), x3 = gf_xtime(a3);
        s[0] = (uint8_t)(x0 ^ (x1 ^ a1) ^ a2 ^ a3);
        s[1] = (uint8_t)(a0 ^ x1 ^ (x2 ^ a2) ^ a3);
        s[2] = (uint8_t)(a0 ^ a1 ^ x2 ^ (x3 ^ a3));
        s[3] = (uint8_t)((x0 ^ a0) ^ a1 ^ a2 ^ x3);
    }
}

static void inv_mix_columns(uint8_t st[16]) {
    for (int c = 0; c < 4; c++) {
        uint8_t *s = st + c * 4;
        uint8_t a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
        s[0] = (uint8_t)(gf_mul(a0, 14) ^ gf_mul(a1, 11) ^
                         gf_mul(a2, 13) ^ gf_mul(a3, 9));
        s[1] = (uint8_t)(gf_mul(a0, 9) ^ gf_mul(a1, 14) ^
                         gf_mul(a2, 11) ^ gf_mul(a3, 13));
        s[2] = (uint8_t)(gf_mul(a0, 13) ^ gf_mul(a1, 9) ^
                         gf_mul(a2, 14) ^ gf_mul(a3, 11));
        s[3] = (uint8_t)(gf_mul(a0, 11) ^ gf_mul(a1, 13) ^
                         gf_mul(a2, 9) ^ gf_mul(a3, 14));
    }
}

void aes_encrypt_block(const aes_ctx *ctx, const uint8_t in[16], uint8_t out[16]) {
    uint8_t st[16];
    memcpy(st, in, 16);
    add_round_key(st, ctx->rk);
    for (int round = 1; round < ctx->rounds; round++) {
        sub_bytes(st);
        shift_rows(st);
        mix_columns(st);
        add_round_key(st, ctx->rk + round * 16);
    }
    sub_bytes(st);
    shift_rows(st);
    add_round_key(st, ctx->rk + ctx->rounds * 16);
    memcpy(out, st, 16);
}

void aes_decrypt_block(const aes_ctx *ctx, const uint8_t in[16], uint8_t out[16]) {
    uint8_t st[16];
    memcpy(st, in, 16);
    add_round_key(st, ctx->rk + ctx->rounds * 16);
    for (int round = ctx->rounds - 1; round >= 1; round--) {
        inv_shift_rows(st);
        inv_sub_bytes(st);
        add_round_key(st, ctx->rk + round * 16);
        inv_mix_columns(st);
    }
    inv_shift_rows(st);
    inv_sub_bytes(st);
    add_round_key(st, ctx->rk);
    memcpy(out, st, 16);
}

void aes_cbc_encrypt(const aes_ctx *ctx, uint8_t iv[16],
                     const uint8_t *in, uint8_t *out, size_t len) {
    uint8_t blk[16];
    for (size_t off = 0; off + 16 <= len; off += 16) {
        for (int i = 0; i < 16; i++) blk[i] = (uint8_t)(in[off + i] ^ iv[i]);
        aes_encrypt_block(ctx, blk, out + off);
        memcpy(iv, out + off, 16);
    }
}

void aes_cbc_decrypt(const aes_ctx *ctx, uint8_t iv[16],
                     const uint8_t *in, uint8_t *out, size_t len) {
    uint8_t blk[16];
    for (size_t off = 0; off + 16 <= len; off += 16) {
        uint8_t save[16];
        memcpy(save, in + off, 16);
        aes_decrypt_block(ctx, in + off, blk);
        for (int i = 0; i < 16; i++) out[off + i] = (uint8_t)(blk[i] ^ iv[i]);
        memcpy(iv, save, 16);
    }
}
