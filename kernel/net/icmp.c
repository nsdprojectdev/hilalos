#include "net.h"
#include "io.h"
#include "task.h"

static int   ping_ok;
static u16   ping_id;
static u16   ping_seq;

int icmp_ping(u32 ip, u16 id, u16 seq) {
    u8 f[64];
    icmp_hdr_t *ic = (icmp_hdr_t*)f;
    ic->type = ICMP_ECHO_REQUEST;
    ic->code = 0;
    ic->chksum = 0;
    ic->id = htons(id);
    ic->seq = htons(seq);
    ic->chksum = htons(ip_checksum(f, 8));
    ping_ok = 0;
    ping_id = id;
    ping_seq = seq;
    int r = ip_tx(ip, IP_PROTO_ICMP, f, 8);
    if (r) { ser_puts("ICMP:ip_tx-fail\n"); return r; }
    ser_puts("ICMP:sent\n");
    int t = 0;
    while (!ping_ok && t++ < 3000) task_yield();
    return ping_ok ? 0 : -2;
}

void icmp_handle(u8 *pkt, u32 len, u32 saddr) {
    /* PXE-quiet: per-packet ICMP log disabled */
    if (len < 8) return;
    icmp_hdr_t *ic = (icmp_hdr_t*)pkt;
    if (ic->type == ICMP_ECHO_REPLY &&
        ntohs(ic->id) == ping_id && ntohs(ic->seq) == ping_seq) {
        ping_ok = 1;
    } else if (ic->type == ICMP_ECHO_REQUEST) {
        ic->type = ICMP_ECHO_REPLY;
        ic->code = 0;
        ic->chksum = 0;
        ic->chksum = htons(ip_checksum(pkt, len));
        ip_tx(saddr, IP_PROTO_ICMP, pkt, len);
    }
}
