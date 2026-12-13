#include "net.h"
#include "io.h"

#define UDP_RX_MAX 2048
#define UDP_Q_SLOTS 8

struct udp_qent {
    u16 sport;
    u16 dport;
    u32 saddr;
    u16 len;
    u8 data[UDP_RX_MAX];
};

static struct udp_qent udp_q[UDP_Q_SLOTS];
static volatile u32 udp_count;

/* last snapshot (debug only) */
static u32 udp_last_len;
static u8  udp_last[UDP_RX_MAX];
static u16 udp_last_sport;
static u16 udp_last_dport;
static u32 udp_last_saddr;

static void ucopy(u8 *dst, const u8 *src, u32 n) {
    for (u32 i = 0; i < n; i++) dst[i] = src[i];
}

int udp_tx(u32 daddr, u16 sport, u16 dport, const u8 *data, u32 len) {
    u8 f[2048];
    if (len > sizeof(f) - 8) len = sizeof(f) - 8;
    udp_hdr_t *u = (udp_hdr_t*)f;
    u->sport = htons(sport);
    u->dport = htons(dport);
    u->len = htons(8 + len);
    u->chksum = 0;
    ucopy(f + 8, data, len);
    return ip_tx(daddr, IP_PROTO_UDP, f, 8 + len);
}

void udp_handle(u8 *pkt, u32 len, u32 saddr) {
    if (len < 8) return;
    udp_hdr_t *u = (udp_hdr_t*)pkt;
    u32 plen = ntohs(u->len);
    if (plen < 8 || plen > len) return;
    u32 dlen = plen - 8;
    u32 n = dlen < UDP_RX_MAX ? dlen : UDP_RX_MAX;
    udp_count++;
    struct udp_qent *e = &udp_q[udp_count % UDP_Q_SLOTS];
    e->sport = ntohs(u->sport);
    e->dport = ntohs(u->dport);
    e->saddr = saddr;
    e->len = (u16)n;
    ucopy(e->data, pkt + 8, n);
    udp_last_len = n;
    ucopy(udp_last, e->data, n);
    udp_last_sport = e->sport;
    udp_last_dport = e->dport;
    udp_last_saddr = saddr;
}

u32 udp_rx_count(void) {
    return udp_count;
}

int udp_rx_get(u32 seq, u8 *buf, u32 *len, u16 *sport, u16 *dport, u32 *saddr) {
    if (seq == 0 || seq > udp_count) return 0;
    if (udp_count - seq >= UDP_Q_SLOTS) return 0;
    struct udp_qent *e = &udp_q[seq % UDP_Q_SLOTS];
    u32 cap = *len;
    u32 n = e->len < cap ? e->len : cap;
    ucopy(buf, e->data, n);
    *len = n;
    if (sport) *sport = e->sport;
    if (dport) *dport = e->dport;
    if (saddr) *saddr = e->saddr;
    return 1;
}

void udp_rx_last(u8 *buf, u32 *len) {
    u32 cap = *len;
    u32 n = udp_last_len < cap ? udp_last_len : cap;
    *len = n;
    ucopy(buf, udp_last, n);
}

u16 udp_rx_last_src_port(void) {
    return udp_last_sport;
}

u16 udp_rx_last_dport(void) {
    return udp_last_dport;
}

u32 udp_rx_last_saddr(void) {
    return udp_last_saddr;
}
