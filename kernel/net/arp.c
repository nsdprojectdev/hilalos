#include "net.h"
#include "nic.h"
#include "io.h"
#include "task.h"

static u8   arp_mac[ETH_ALEN];
static u32  arp_ip;
static int  arp_valid;
static int  arp_pending;
static const u8 fallback_mac[ETH_ALEN] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static void acopy(u8 *dst, const u8 *src, u32 n) {
    for (u32 i = 0; i < n; i++) dst[i] = src[i];
}

static void arp_fill(u8 *f, u8 *tha, u32 tpa, u16 oper) {
    eth_hdr_t *e = (eth_hdr_t*)f;
    arp_hdr_t *a = (arp_hdr_t*)(f + ETH_HLEN);
    u8 my_mac[ETH_ALEN];
    net_get_mac(my_mac);
    for (int i = 0; i < ETH_ALEN; i++) e->dst[i] = 0xFF;
    acopy(e->src, my_mac, ETH_ALEN);
    e->type = htons(ETHTYPE_ARP);
    a->htype = htons(1);
    a->ptype = htons(ETHTYPE_IP);
    a->hlen = ETH_ALEN;
    a->plen = 4;
    a->oper = htons(oper);
    acopy(a->sha, my_mac, ETH_ALEN);
    a->spa = htonl(net_ip());
    acopy(a->tha, tha, ETH_ALEN);
    a->tpa = htonl(tpa);
    for (int i = ETH_HLEN + 28; i < 60; i++) f[i] = 0;
}

int arp_send_request(u32 tpa) {
    u8 f[60];
    u8 zero[ETH_ALEN] = {0, 0, 0, 0, 0, 0};
    arp_fill(f, zero, tpa, ARP_REQUEST);
    return nic_tx_packet(0, f, 60);
}

static int arp_send_reply(u8 *target_mac, u32 target_ip) {
    u8 f[60];
    arp_fill(f, target_mac, target_ip, ARP_REPLY);
    return nic_tx_packet(0, f, 60);
}

void arp_handle(u8 *pkt, u32 len) {
    if (len < 28) return;
    arp_hdr_t *a = (arp_hdr_t*)pkt;
    /* PXE-quiet ser_puts("ARP-H: op="); ser_dec(ntohs(a->oper)); ser_puts(" len="); ser_dec(len); ser_putc('\n'); */
    if (ntohs(a->htype) != 1 || ntohs(a->ptype) != ETHTYPE_IP) return;
    if (a->hlen != ETH_ALEN || a->plen != 4) return;
    if (ntohs(a->oper) == ARP_REQUEST && ntohl(a->tpa) == net_ip()) {
        arp_send_reply(a->sha, a->spa);
        arp_pending = 0;
    } else if (ntohs(a->oper) == ARP_REPLY) {
        /* PXE-quiet ser_puts("ARP-RPL..."); */
        if (ntohl(a->tpa) == net_ip()) {
        acopy(arp_mac, a->sha, ETH_ALEN);
        arp_ip = ntohl(a->spa);
        arp_valid = 1;
        arp_pending = 0;
        }
    }
}

int arp_resolve(u32 ip, u8 *mac_out) {
    if (arp_valid && arp_ip == ip) {
        acopy(mac_out, arp_mac, ETH_ALEN);
        return 0;
    }
    arp_valid = 0;
    int r = arp_send_request(ip);
    if (r) return -2;
    { extern int net_poll_once(void);
      for (int tries = 0; tries < 3; tries++) {
          arp_pending = 1;
          int t = 0;
          while (arp_pending && t++ < 200000) { net_poll_once(); task_yield(); }
          if (arp_valid && arp_ip == ip) break;
          if (tries < 2) arp_send_request(ip);
      } }
    if (!arp_valid || arp_ip != ip) {
        ser_puts("ARP:NR\n");
        acopy(mac_out, fallback_mac, ETH_ALEN);
        return 0;
    }
    acopy(mac_out, arp_mac, ETH_ALEN);
    return 0;
}
