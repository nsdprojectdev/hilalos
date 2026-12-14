#ifndef NET_H
#define NET_H

#include "hilalos.h"
#include "net/endian.h"

#define ETH_ALEN   6
#define ETH_HLEN   14
#define ETHTYPE_ARP 0x0806
#define ETHTYPE_IP  0x0800

#define IP_PROTO_ICMP 1
#define IP_PROTO_UDP  17
#define IP_PROTO_TCP  6

#define ICMP_ECHO_REPLY   0
#define ICMP_ECHO_REQUEST 8

#define ARP_REQUEST 1
#define ARP_REPLY   2

/* network-order u32 IPv4 address builder */
static inline u32 ip4(u8 a, u8 b, u8 c, u8 d) {
    return ((u32)a << 24) | ((u32)b << 16) | ((u32)c << 8) | d;
}

#pragma pack(push, 1)
typedef struct {
    u8  dst[ETH_ALEN];
    u8  src[ETH_ALEN];
    u16 type;
} eth_hdr_t;

typedef struct {
    u16 htype;
    u16 ptype;
    u8  hlen;
    u8  plen;
    u16 oper;
    u8  sha[ETH_ALEN];
    u32 spa;
    u8  tha[ETH_ALEN];
    u32 tpa;
} arp_hdr_t;

typedef struct {
    u8  ver_ihl;
    u8  tos;
    u16 tot_len;
    u16 id;
    u16 frag;
    u8  ttl;
    u8  proto;
    u16 chksum;
    u32 saddr;
    u32 daddr;
} ip_hdr_t;

typedef struct {
    u8  type;
    u8  code;
    u16 chksum;
    u16 id;
    u16 seq;
} icmp_hdr_t;

typedef struct {
    u16 sport;
    u16 dport;
    u16 len;
    u16 chksum;
} udp_hdr_t;
#pragma pack(pop)

/* stack API */
void net_init(void);
int  ip_pton(const char *s, u32 *out);
void net_get_mac(u8 *mac_out);
u32 net_ip(void);
void net_set_ip(u32 ip);
u32 net_dns_server(void);
void net_set_dns_server(u32 ip);
int dns_resolve(const char *name, u32 server, u32 *out_ip, u32 timeout_ticks);
u16  ip_checksum(const u8 *data, u32 len);
int  arp_resolve(u32 ip, u8 *mac_out);
int  ip_tx(u32 daddr, u8 proto, const u8 *payload, u32 len);
int  icmp_ping(u32 ip, u16 id, u16 seq);
int  udp_tx(u32 daddr, u16 sport, u16 dport, const u8 *data, u32 len);
u32  udp_rx_count(void);
int  udp_rx_get(u32 seq, u8 *buf, u32 *len, u16 *sport, u16 *dport, u32 *saddr);
void udp_rx_last(u8 *buf, u32 *len);
u16 udp_rx_last_src_port(void);
u16 udp_rx_last_dport(void);
u32 udp_rx_last_saddr(void);
int tftp_get(u32 server_ip, const char *filename, u8 *buf, u32 buf_size);

/* internal handlers (called from stack task) */
void arp_handle(u8 *pkt, u32 len);
void ip_handle(u8 *pkt, u32 len);
void icmp_handle(u8 *pkt, u32 len, u32 saddr);
void udp_handle(u8 *pkt, u32 len, u32 saddr);

#endif

void tcp_handle(u8 *pkt, u32 len, u32 saddr);
int tcp_connect(u32 ip, u16 port);
int tcp_send(const u8 *data, u32 len);
int tcp_recv(u8 *buf, u32 maxlen, u32 timeout_ticks);
int tcp_close(void);
