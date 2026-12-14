#include "net.h"
#include "task.h"
#include "io.h"

/* Minimal DNS A-record client over UDP (single question, no cache). */

extern u64 isr_get_tick(void);

#define DNS_PORT  53
#define DNS_SPORT 5353

static void dns_put16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static u16 dns_get16(const u8 *p) { return (u16)((p[0] << 8) | p[1]); }

/* Skip a possibly-compressed name at off; *next gets the offset just
 * past it in the original stream. */
static int dns_skip_name(const u8 *pkt, u32 len, u32 off, u32 *next) {
    u32 jumps = 0;
    while (off < len) {
        u8 c = pkt[off];
        if (c == 0) { *next = off + 1; return 0; }
        if ((c & 0xC0) == 0xC0) {
            if (off + 1 >= len) return -1;
            *next = off + 2;
            return 0;
        }
        off += 1u + c;
        if (++jumps > 20) return -1;
    }
    return -1;
}

int dns_resolve(const char *name, u32 server, u32 *out_ip, u32 timeout_ticks) {
    if (!name || !server || !out_ip) return -1;
    u8 pkt[512];
    for (u32 i = 0; i < sizeof(pkt); i++) pkt[i] = 0;
    u16 id = (u16)((isr_get_tick() & 0xFFFFu) ^ 0xBEEFu);
    dns_put16(pkt + 0, id);
    dns_put16(pkt + 2, 0x0100); /* RD */
    dns_put16(pkt + 4, 1);      /* qdcount */
    u32 pos = 12;
    const char *p = name;
    while (*p) {
        const char *dot = p;
        while (*dot && *dot != '.') dot++;
        u32 ll = (u32)(dot - p);
        if (ll == 0 || ll > 63 || pos + 1 + ll + 1 >= sizeof(pkt)) return -1;
        pkt[pos++] = (u8)ll;
        for (u32 i = 0; i < ll; i++) pkt[pos++] = (u8)p[i];
        p = *dot ? dot + 1 : dot;
    }
    pkt[pos++] = 0;
    dns_put16(pkt + pos, 1); pos += 2; /* A */
    dns_put16(pkt + pos, 1); pos += 2; /* IN */

    u32 base = udp_rx_count();
    if (udp_tx(server, DNS_SPORT, DNS_PORT, pkt, pos) != 0) return -1;

    u8 rx[512];
    u64 t0 = isr_get_tick();
    while (isr_get_tick() - t0 < timeout_ticks) {
        u32 cur = udp_rx_count();
        for (u32 sq = base + 1; sq <= cur; sq++) {
            u32 rlen = sizeof(rx);
            u16 sp = 0, dp = 0;
            u32 sa = 0;
            if (!udp_rx_get(sq, rx, &rlen, &sp, &dp, &sa)) continue;
            (void)sp;
            if (dp != DNS_SPORT || sa != server) continue;
            if (rlen < 12) continue;
            if (dns_get16(rx) != id) continue;
            u32 qd = dns_get16(rx + 4);
            u32 an = dns_get16(rx + 6);
            u32 off = 12, nxt;
            int bad = 0;
            for (u32 q = 0; q < qd && !bad; q++) {
                if (dns_skip_name(rx, rlen, off, &nxt) != 0) bad = 1;
                else { off = nxt + 4; if (off > rlen) bad = 1; }
            }
            if (bad) continue;
            for (u32 a = 0; a < an; a++) {
                if (dns_skip_name(rx, rlen, off, &nxt) != 0) break;
                off = nxt;
                if (off + 10 > rlen) break;
                u16 type = dns_get16(rx + off);
                u16 rdlen = dns_get16(rx + off + 8);
                if (type == 1 && rdlen == 4 && off + 14 <= rlen) {
                    *out_ip = ((u32)rx[off + 10] << 24) |
                              ((u32)rx[off + 11] << 16) |
                              ((u32)rx[off + 12] << 8) |
                              (u32)rx[off + 13];
                    return 0;
                }
                off += 10u + rdlen;
            }
        }
        task_yield();
    }
    return -1;
}
