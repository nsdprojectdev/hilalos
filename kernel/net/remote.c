#include "net.h"
#include "remote.h"
#include "task.h"
#include "io.h"

u8 remote_cap_on = 0;
u8 remote_cap_buf[REMOTE_CAP_MAX];
u32 remote_cap_len = 0;

void remote_cap_putc(char c) {
    if (remote_cap_on && remote_cap_len < REMOTE_CAP_MAX)
        remote_cap_buf[remote_cap_len++] = (u8)c;
}

/* Poll UDP port 50002; exec received line; reply output chunks + END. */
static void remote_task(void) {
    { extern void net_telem(const char *s); net_telem("RT1"); }
    u32 seen = 0;
    u8 pkt[1024];
    seen = udp_rx_count();
    for (;;) {
        u32 cur = udp_rx_count();
        while (seen < cur) {
            seen++;
            u32 rlen = sizeof(pkt) - 1;
            u16 sport = 0, dport = 0;
            u32 saddr = 0;
            if (!udp_rx_get(seen, pkt, &rlen, &sport, &dport, &saddr)) {
                { extern void net_telem(const char *s); net_telem("RD"); }
                continue;
            }
            { extern void net_telem(const char *s); net_telem("RC"); }
            if (dport == REMOTE_PORT && rlen > 0) {
                { extern void net_telem(const char *s); net_telem("RP"); }
                pkt[rlen] = 0;
                remote_cap_len = 0;
                remote_cap_on = 1;
                cli_exec((char *)pkt);
                remote_cap_on = 0;
                { extern void net_telem(const char *s); net_telem("RE"); }
                u32 off = 0;
                while (off < remote_cap_len) {
                    u32 n = remote_cap_len - off;
                    if (n > 1000) n = 1000;
                    udp_tx(saddr, REMOTE_PORT, sport, &remote_cap_buf[off], n);
                    off += n;
                }
                udp_tx(saddr, REMOTE_PORT, sport, (const u8 *)"\x04" "END", 4);
            }
        }
        task_yield();
    }
}

void remote_init(void) {
    task_create(remote_task);
}
