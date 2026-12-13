#include "net.h"
#include "task.h"
#include "io.h"

#define TCP_FIN 0x01
#define TCP_SYN 0x02
#define TCP_RST 0x04
#define TCP_PSH 0x08
#define TCP_ACK 0x10

#define TC_CLOSED 0
#define TC_SYN_SENT 1
#define TC_ESTAB 2

static u32 tc_sip, tc_dport;
static u32 tc_snd_nxt, tc_rcv_nxt, tc_iss;
static int tc_state;
static u16 tc_lport = 40000;
static u8 tc_rxbuf[8192];
static u32 tc_rxlen;
static u32 tc_last_ack;

extern u64 isr_get_tick(void);

static u16 tc_cksum(u32 saddr, u32 daddr, const u8 *seg, u32 slen) {
    static u8 tmp[2048];
    if (slen + 12 > sizeof(tmp)) return 0;
    tmp[0] = (saddr >> 24) & 0xFF; tmp[1] = (saddr >> 16) & 0xFF;
    tmp[2] = (saddr >> 8) & 0xFF;  tmp[3] = saddr & 0xFF;
    tmp[4] = (daddr >> 24) & 0xFF; tmp[5] = (daddr >> 16) & 0xFF;
    tmp[6] = (daddr >> 8) & 0xFF;  tmp[7] = daddr & 0xFF;
    tmp[8] = 0; tmp[9] = 6;
    tmp[10] = (slen >> 8) & 0xFF; tmp[11] = slen & 0xFF;
    for (u32 i = 0; i < slen; i++) tmp[12 + i] = seg[i];
    return ip_checksum(tmp, slen + 12);
}

static int tc_tx(u8 flags, const u8 *data, u32 dlen) {
    u8 seg[1536];
    if (20 + dlen > sizeof(seg)) return -1;
    u32 my_ip = net_ip();
    seg[0] = (tc_lport >> 8) & 0xFF; seg[1] = tc_lport & 0xFF;
    seg[2] = (tc_dport >> 8) & 0xFF; seg[3] = tc_dport & 0xFF;
    seg[4] = (tc_snd_nxt >> 24) & 0xFF; seg[5] = (tc_snd_nxt >> 16) & 0xFF;
    seg[6] = (tc_snd_nxt >> 8) & 0xFF;  seg[7] = tc_snd_nxt & 0xFF;
    seg[8] = (tc_rcv_nxt >> 24) & 0xFF; seg[9] = (tc_rcv_nxt >> 16) & 0xFF;
    seg[10] = (tc_rcv_nxt >> 8) & 0xFF; seg[11] = tc_rcv_nxt & 0xFF;
    seg[12] = 0x50; seg[13] = flags;
    { u16 wnd = (u16)(sizeof(tc_rxbuf) - tc_rxlen); seg[14] = (wnd >> 8) & 0xFF; seg[15] = wnd & 0xFF; }
    seg[16] = 0; seg[17] = 0;
    seg[18] = 0; seg[19] = 0;
    for (u32 i = 0; i < dlen; i++) seg[20 + i] = data[i];
    {
        u16 c = tc_cksum(my_ip, tc_sip, seg, 20 + dlen);
        seg[16] = (c >> 8) & 0xFF; seg[17] = c & 0xFF;
    }
    return ip_tx(tc_sip, 6, seg, 20 + dlen);
}

void tcp_handle(u8 *pkt, u32 len, u32 saddr) {
    if (len < 20) return;
    if (tc_state == TC_CLOSED) return;
    if (saddr != tc_sip) return;
    u16 sport = ((u16)pkt[0] << 8) | pkt[1];
    if (sport != tc_dport) return;
    u32 seq = ((u32)pkt[4] << 24) | ((u32)pkt[5] << 16) | ((u32)pkt[6] << 8) | pkt[7];
    u32 ack = ((u32)pkt[8] << 24) | ((u32)pkt[9] << 16) | ((u32)pkt[10] << 8) | pkt[11];
    u8 flags = pkt[13];
    u32 hlen = (pkt[12] >> 4) * 4;
    if (hlen < 20 || hlen > len) return;
    if (flags & TCP_RST) { tc_state = TC_CLOSED; return; }
    if (tc_state == TC_SYN_SENT) {
        if ((flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK)) {
            tc_rcv_nxt = seq + 1;
            tc_snd_nxt = tc_iss + 1;
            tc_last_ack = ack;
            tc_state = TC_ESTAB;
            tc_tx(TCP_ACK, 0, 0);
        }
        return;
    }
    if (tc_state == TC_ESTAB) {
        if (flags & TCP_ACK) tc_last_ack = ack;
        u32 dlen = len - hlen;
        if (dlen > 0 && seq == tc_rcv_nxt) {
            u32 space = sizeof(tc_rxbuf) - tc_rxlen;
            u32 n = dlen < space ? dlen : space;
            for (u32 i = 0; i < n; i++) tc_rxbuf[tc_rxlen + i] = pkt[hlen + i];
            tc_rxlen += n;
            tc_rcv_nxt += n;
            tc_tx(TCP_ACK, 0, 0);
        } else if (dlen > 0) {
            tc_tx(TCP_ACK, 0, 0);
        }
        if (flags & TCP_FIN) {
            tc_rcv_nxt++;
            tc_tx(TCP_ACK | TCP_FIN, 0, 0);
            tc_state = TC_CLOSED;
        }
    }
}

int tcp_connect(u32 ip, u16 port) {
    tc_sip = ip;
    tc_dport = port;
    tc_lport++;
    if (tc_lport < 40000) tc_lport = 40000;
    tc_iss = (u32)isr_get_tick() + 0x10000;
    tc_snd_nxt = tc_iss;
    tc_rcv_nxt = 0;
    tc_rxlen = 0;
    tc_state = TC_SYN_SENT;
    u64 t0 = isr_get_tick();
    u64 last_tx = 0;
    while (tc_state == TC_SYN_SENT) {
        u64 now = isr_get_tick();
        if (now - last_tx >= 200) {
            tc_tx(TCP_SYN, 0, 0);
            last_tx = now;
        }
        if (now - t0 > 1000) { tc_state = TC_CLOSED; return -1; }
        task_yield();
    }
    return (tc_state == TC_ESTAB) ? 0 : -1;
}

int tcp_send(const u8 *data, u32 len) {
    if (tc_state != TC_ESTAB) return -1;
    u32 off = 0;
    while (off < len) {
        u32 n = len - off;
        if (n > 536) n = 536;
        u32 seq0 = tc_snd_nxt;
        u64 t0 = isr_get_tick();
        u64 last_tx = 0;
        for (;;) {
            u64 now = isr_get_tick();
            if (now - last_tx >= 200) {
                tc_snd_nxt = seq0;
                tc_tx(TCP_PSH | TCP_ACK, data + off, n);
                last_tx = now;
            }
            if ((int)(tc_last_ack - (seq0 + n)) >= 0) break;
            if (tc_state != TC_ESTAB) return -1;
            if (now - t0 > 1500) return -1;
            task_yield();
        }
        tc_snd_nxt = seq0 + n;
        off += n;
    }
    return 0;
}

int tcp_recv(u8 *buf, u32 maxlen, u32 timeout_ticks) {
    u64 t0 = isr_get_tick();
    while (tc_rxlen == 0) {
        if (tc_state == TC_CLOSED) return -1;
        if (isr_get_tick() - t0 > timeout_ticks) return 0;
        task_yield();
    }
    u32 n = tc_rxlen < maxlen ? tc_rxlen : maxlen;
    for (u32 i = 0; i < n; i++) buf[i] = tc_rxbuf[i];
    for (u32 i = n; i < tc_rxlen; i++) tc_rxbuf[i - n] = tc_rxbuf[i];
    tc_rxlen -= n;
    return (int)n;
}

int tcp_close(void) {
    if (tc_state == TC_ESTAB)
        tc_tx(TCP_ACK | TCP_FIN, 0, 0);
    tc_state = TC_CLOSED;
    return 0;
}
