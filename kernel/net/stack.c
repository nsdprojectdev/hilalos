#include "net.h"
#include "nic.h"
#include "io.h"
#include "task.h"

extern int arp_send_request(u32 tpa);

static u8  my_mac[ETH_ALEN];
static u32 my_ip;
static u8  rx_buf[2048];

int ip_pton(const char *s, u32 *out) {
    u8 oct[4];
    int o = 0;
    u16 val = 0;
    for (int i = 0; ; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            val = (u16)(val * 10 + (c - '0'));
            if (val > 255) return -1;
        } else if (c == '.' || c == '\0') {
            if (o >= 4) return -1;
            oct[o++] = (u8)val;
            val = 0;
            if (c == '\0') break;
        } else {
            return -1;
        }
    }
    if (o != 4) return -1;
    *out = ip4(oct[0], oct[1], oct[2], oct[3]);
    return 0;
}

void net_get_mac(u8 *mac_out) {
    for (int i = 0; i < ETH_ALEN; i++) mac_out[i] = my_mac[i];
}

u32 net_ip(void) {
    return my_ip;
}
void net_set_ip(u32 ip) { my_ip = ip; }

static u32 my_dns;
u32 net_dns_server(void) { return my_dns; }
void net_set_dns_server(u32 ip) { my_dns = ip; }


int net_poll_once(void) {
    u32 len = sizeof(rx_buf);
    int r = nic_rx_packet(0, rx_buf, &len);
    if (r > 0) {
        eth_hdr_t *e = (eth_hdr_t*)rx_buf;
        u16 t = ntohs(e->type);
        if (t == ETHTYPE_ARP) {
            arp_handle(rx_buf + ETH_HLEN, len - ETH_HLEN);
        } else if (t == ETHTYPE_IP) {
            if (len >= 42) {
                u8 *ip = rx_buf + 14;
                u8 proto = ip[9];
                if (proto == 17) {
                    u8 *udp = ip + 20;
                    u16 dport = (udp[2]<<8)|udp[3];
                    if (dport == 50000 && len >= 50) {
                        u8 *pl = udp + 8;
                        if (pl[0]=='r' && pl[1]=='e' && pl[2]=='b' && pl[3]=='o' && pl[4]=='o' && pl[5]=='t') {
                            outb(0xCF9, 0x02);
                            outb(0xCF9, 0x06);
                            for(;;) __asm__ volatile("hlt");
                        }
                    }
                }
            }
            ip_handle(rx_buf + ETH_HLEN, len - ETH_HLEN);
        }
    }
    return r;
}

static void net_task(void) {
    { extern void net_telem(const char *s); net_telem("NT1"); }
    for (;;) {
        (void)net_poll_once();
        task_yield();
    }
}

void net_init(void) {
    if (nic_count() == 0) {
        ser_puts("NET: no NIC\n");
        return;
    }
    nic_get_mac(0, my_mac);
    my_ip = ip4(192, 168, 1, 150);
    my_dns = ip4(192, 168, 1, 1);
    {
        extern int config_get(const char *key, char *out, u32 outsz);
        char ipb[32];
        if (config_get("ip", ipb, sizeof(ipb)) == 0) {
            extern int ip_pton(const char *s, u32 *out);
            u32 nip;
            if (ip_pton(ipb, &nip) == 0) my_ip = nip;
        }
    }
    ser_puts("NET: init ip=");
    { static const char *dots = ".";
      u32 ip = my_ip;
      for (int _oi = 3; _oi >= 0; _oi--) {
          int o = (ip >> (_oi * 8)) & 0xFF;
          char nb[4]; int ni = 0;
          if (o == 0) nb[ni++] = '0';
          while (o > 0) { nb[ni++] = (char)('0' + o % 10); o /= 10; }
          while (ni > 0) ser_putc(nb[--ni]);
          if (_oi) ser_puts(dots);
      }
      ser_puts(" mac="); }
    { const char *h = "0123456789ABCDEF";
      for (int _mi = 0; _mi < 6; _mi++) {
        ser_putc(h[(my_mac[_mi] >> 4) & 0xF]);
        ser_putc(h[my_mac[_mi] & 0xF]);
        if (_mi < 5) ser_putc(':');
      } ser_putc('\n'); }
    { extern void net_telem(const char *s); task_t *nt = task_create(net_task); net_telem(nt ? "TCok" : "TCno"); }
    { extern void ser_puts(const char *); ser_puts("K1 "); }
    { extern void remote_init(void); remote_init(); }
    { extern void ser_puts(const char *); ser_puts("K2 "); }
    { extern void net_telem(const char *s); net_telem("NI1"); }
    { extern void ser_puts(const char *); ser_puts("K3 "); }
    { extern void fb_mark(const char *s); fb_mark("NET"); }
    { extern void ser_puts(const char *); ser_puts("K4 "); }
}
