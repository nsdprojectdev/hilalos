/* Minimal QR encoder (versions 1-3, ECC level L, byte mode, mask 0)
   plus an 80x25 VGA text renderer using CP437 half blocks.
   Algorithm follows ISO/IEC 18004 (finder/timing/alignment patterns,
   BCH(15,5) format info, Reed-Solomon over GF(256) with 0x11D). */
#include "qr.h"

#define QR_MAX 29

static u8 qm[QR_MAX][QR_MAX];   /* 1 = dark module */
static u8 qf[QR_MAX][QR_MAX];   /* 1 = function module */
static int qsz;

static u8 gf_mul(u8 a, u8 b) {
    int r = 0;
    while (b) {
        if (b & 1) r ^= a;
        a = (a & 0x80) ? (u8)((a << 1) ^ 0x11D) : (u8)(a << 1);
        b >>= 1;
    }
    return (u8)r;
}

static u8 gf_pow2(int n) {
    u8 r = 1;
    while (n-- > 0) r = gf_mul(r, 2);
    return r;
}

static void qset(int x, int y, int dark) {
    qm[y][x] = (u8)dark;
    qf[y][x] = 1;
}

static void finder(int cx, int cy) {
    for (int dy = -1; dy <= 7; dy++)
        for (int dx = -1; dx <= 7; dx++) {
            int x = cx + dx, y = cy + dy;
            if (x < 0 || y < 0 || x >= qsz || y >= qsz) continue;
            int dark = 0;
            if (dx >= 0 && dx <= 6 && dy >= 0 && dy <= 6)
                dark = (dx == 0 || dx == 6 || dy == 0 || dy == 6 ||
                        (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4));
            qset(x, y, dark);
        }
}

static u32 fmt_bits(int mask) {
    int data = (1 << 3) | mask;             /* ECC level L = 0b01 */
    int rem = data;
    for (int i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    return (u32)(((data << 10) | rem) ^ 0x5412);
}

static void place_format(int mask) {
    u32 fb = fmt_bits(mask);
    for (int i = 0; i <= 5; i++) qset(8, i, (fb >> i) & 1);
    qset(8, 7, (fb >> 6) & 1);
    qset(8, 8, (fb >> 7) & 1);
    qset(7, 8, (fb >> 8) & 1);
    for (int i = 9; i <= 14; i++) qset(14 - i, 8, (fb >> i) & 1);
    for (int i = 0; i <= 7; i++) qset(qsz - 1 - i, 8, (fb >> i) & 1);
    for (int i = 8; i <= 14; i++) qset(8, qsz - 15 + i, (fb >> i) & 1);
    qset(8, qsz - 8, 1);                    /* always-dark module */
}

static int qbuild(const u8 *data, int len) {
    static const int cap[4] = {0, 19, 34, 55};   /* data codewords, ECC L */
    static const int ecc[4] = {0, 7, 10, 15};
    int ver = 0;
    for (int v = 1; v <= 3; v++)
        if (len <= cap[v] - 2) { ver = v; break; }   /* -2: mode + count */
    if (!ver) return -1;
    qsz = 17 + 4 * ver;
    int ndata = cap[ver], necc = ecc[ver], ntot = ndata + necc;

    u8 cw[70] = {0};
    int nb = 0;
    for (int i = 3; i >= 0; i--) cw[nb >> 3] |= (u8)(((0x4 >> i) & 1) << (7 - (nb & 7))), nb++;
    for (int i = 7; i >= 0; i--) cw[nb >> 3] |= (u8)(((len >> i) & 1) << (7 - (nb & 7))), nb++;
    for (int i = 0; i < len; i++)
        for (int b = 7; b >= 0; b--) cw[nb >> 3] |= (u8)(((data[i] >> b) & 1) << (7 - (nb & 7))), nb++;
    for (int t = 0; t < 4 && nb < ndata * 8; t++) nb++;      /* terminator */
    nb = (nb + 7) & ~7;                                       /* byte align */
    int pad = 0;
    while (nb < ndata * 8) {
        u8 pb = (pad & 1) ? 0x11 : 0xEC;
        pad++;
        for (int b = 7; b >= 0; b--) cw[nb >> 3] |= (u8)(((pb >> b) & 1) << (7 - (nb & 7))), nb++;
    }

    u8 gen[32];
    gen[0] = 1;
    int gl = 1;
    for (int i = 0; i < necc; i++) {
        u8 root = gf_pow2(i);
        for (int j = gl; j >= 0; j--) {
            u8 a = (j > 0) ? gen[j - 1] : 0;
            u8 b = (j < gl) ? gen[j] : 0;
            gen[j] = (u8)(a ^ gf_mul(b, root));
        }
        gl++;
    }

    u8 tmp[70];
    for (int i = 0; i < ndata; i++) tmp[i] = cw[i];
    for (int i = 0; i < necc; i++) tmp[ndata + i] = 0;
    for (int i = 0; i < ndata; i++) {
        u8 f = tmp[i];
        if (f)
            for (int j = 1; j <= necc; j++) tmp[i + j] ^= gf_mul(gen[necc - j], f);
    }
    for (int i = 0; i < necc; i++) cw[ndata + i] = tmp[ndata + i];

    for (int y = 0; y < qsz; y++)
        for (int x = 0; x < qsz; x++) { qm[y][x] = 0; qf[y][x] = 0; }

    finder(0, 0);
    finder(qsz - 7, 0);
    finder(0, qsz - 7);
    for (int i = 8; i < qsz - 8; i++) {
        qset(6, i, (i % 2) == 0);
        qset(i, 6, (i % 2) == 0);
    }
    if (ver >= 2) {
        int ax = (ver == 2) ? 18 : 22, ay = ax;
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -2; dx <= 2; dx++)
                qset(ax + dx, ay + dy,
                     (dx == -2 || dx == 2 || dy == -2 || dy == 2 ||
                      (dx == 0 && dy == 0)));
    }
    place_format(0);

    int bit = 0, row = qsz - 1, dir = -1;
    for (int col = qsz - 1; col > 0; col -= 2) {
        if (col == 6) col = 5;
        for (;;) {
            for (int c = 0; c < 2; c++) {
                int x = col - c;
                if (!qf[row][x]) {
                    int b = (bit < ntot * 8)
                          ? ((cw[bit >> 3] >> (7 - (bit & 7))) & 1) : 0;
                    bit++;
                    if (((row + x) & 1) == 0) b ^= 1;    /* mask 0 */
                    qm[row][x] = (u8)b;
                }
            }
            row += dir;
            if (row < 0 || row >= qsz) { row -= dir; dir = -dir; break; }
        }
    }
    return 0;
}

int qr_debug_dump(const u8 *data, int len) {
    extern void ser_putc(char c);
    if (qbuild(data, len) != 0) return -1;
    for (int y = 0; y < qsz; y++) {
        for (int x = 0; x < qsz; x++) ser_putc(qm[y][x] ? '1' : '0');
        ser_putc('\n');
    }
    return qsz;
}

int qr_render_vga(int x0, int y0, const u8 *data, int len) {
    if (qbuild(data, len) != 0) return 0;
    const int quiet = 2;
    int total = qsz + quiet * 2;
    int rows = (total + 1) / 2;
    volatile u16 *vga = (volatile u16 *)0xB8000;
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < total; c++) {
            int mx = c - quiet, my = 2 * r - quiet;
            int top = (mx >= 0 && mx < qsz && my >= 0 && my < qsz) ? qm[my][mx] : 0;
            int bot = (mx >= 0 && mx < qsz && my + 1 >= 0 && my + 1 < qsz)
                    ? qm[my + 1][mx] : 0;
            int ch;
            u8 at;
            if (top && bot)        { ch = ' ';  at = 0x00; }   /* black cell */
            else if (!top && !bot) { ch = ' ';  at = 0xF0; }   /* white cell */
            else if (top)          { ch = 0xDC; at = 0x0F; }   /* lower white */
            else                   { ch = 0xDF; at = 0x0F; }   /* upper white */
            vga[(y0 + r) * 80 + (x0 + c)] = (u16)((at << 8) | (ch & 0xFF));
        }
    }
    return rows;
}