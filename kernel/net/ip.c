#include "net.h"
#include "nic.h"
#include "task.h"
#include "io.h"

static u16 ip_id_counter = 1;

u16 ip_checksum(const u8 *data, u32 len) {
    u32 sum = 0;
    while (len > 1) {
        sum += ((u16)data[0] << 8) | data[1];
        data += 2;
        len -= 2;
    }
    if (len) sum += (u16)(data[0] << 8);
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (u16)~sum;
}

static void icopy(u8 *dst, const u8 *src, u32 n) {
    for (u32 i = 0; i < n; i++) dst[i] = src[i];
}

int ip_tx(u32 daddr, u8 proto, const u8 *payload, u32 len) {
    u8 mac[ETH_ALEN];
    int r;
    if (daddr == 0xFFFFFFFFu) {
        for (int i=0;i<ETH_ALEN;i++) mac[i]=0xFF;
        r=0;
    } else {
        r = arp_resolve(daddr, mac);
        if (r) { ser_puts("IP-TX:arp-fail\n"); return r; }
    }

    u32 total = ETH_HLEN + 20 + len;
    if (total < 60) total = 60;
    u8 f[2048];
    eth_hdr_t *e = (eth_hdr_t*)f;
    ip_hdr_t *ip = (ip_hdr_t*)(f + ETH_HLEN);
    u8 my_mac[ETH_ALEN];
    net_get_mac(my_mac);
    icopy(e->dst, mac, ETH_ALEN);
    icopy(e->src, my_mac, ETH_ALEN);
    e->type = htons(ETHTYPE_IP);
    ip->ver_ihl = 0x45;
    ip->tos = 0;
    ip->tot_len = htons(20 + len);
    ip->id = htons(ip_id_counter++);
    ip->frag = 0;
    ip->ttl = 64;
    ip->proto = proto;
    ip->chksum = 0;
    ip->saddr = htonl(net_ip());
    ip->daddr = htonl(daddr);
    ip->chksum = htons(ip_checksum(f + ETH_HLEN, 20));
    icopy(f + ETH_HLEN + 20, payload, len);
    for (u32 i = ETH_HLEN + 20 + len; i < total; i++) f[i] = 0;

    /* PXE-quiet: per-packet TX log disabled
    ser_puts("TX-ICMP: dst=");
    for(int _i=0;_i<6;_i++) { ser_hex(((u8*)f)[_i]); ser_putc(58); }
    ser_puts(" src=");
    for(int _i=6;_i<12;_i++) { ser_hex(((u8*)f)[_i]); ser_putc(58); }
    ser_puts(" proto="); ser_hex(ip->proto);
    ser_puts(" saddr="); ser_hex(ntohl(ip->saddr));
    ser_puts(" daddr="); ser_hex(ntohl(ip->daddr));
    ser_puts(" icmp_type="); ser_hex(f[ETH_HLEN+20]);
    ser_puts(" chksum="); ser_hex(ntohs(*(u16*)(f+ETH_HLEN+22)));
    ser_putc(10);
    */

    return nic_tx_packet(0, f, total);
}

void ip_handle(u8 *pkt, u32 len) {
    if (len < 20) return;
    ip_hdr_t *ip = (ip_hdr_t*)pkt;
    if ((ip->ver_ihl >> 4) != 4) return;
    if (ntohl(ip->daddr) != net_ip() && ntohl(ip->daddr) != 0xFFFFFFFFu) return; // allow broadcast for telem
    u32 ihlen = (u32)(ip->ver_ihl & 0xF) * 4;
    if (len < ihlen) return;
    u32 plen = ntohs(ip->tot_len);
    if (plen < ihlen) return;
    plen -= ihlen;
    if (plen > len - ihlen) plen = len - ihlen;
    u32 saddr = ntohl(ip->saddr);
    /* PXE-quiet
    ser_puts("IP-H: proto="); ser_dec(ip->proto);
    ser_puts(" from="); ser_hex(saddr);
    ser_puts(" to="); ser_hex(ntohl(ip->daddr));
    ser_puts(" len="); ser_dec(len); ser_putc(10);
    */
    switch (ip->proto) {
    case IP_PROTO_ICMP:
        icmp_handle(pkt + ihlen, plen, saddr);
        break;
    case IP_PROTO_UDP:
        udp_handle(pkt + ihlen, plen, saddr);
        break;
    case IP_PROTO_TCP:
        tcp_handle(pkt + ihlen, plen, saddr);
        break;
    default:
        break;
    }
}
