#include "net.h"
#include "arch.h"
#include "io.h"
#include "task.h"

#define TFTP_RRQ   1
#define TFTP_DATA  3
#define TFTP_ACK   4
#define TFTP_ERROR 5

#define TFTP_PORT        69
#define TELEM_PORT       50001
#define TFTP_BLKSIZE     512
#define TFTP_MAX_RETRIES 8

static u16 tftp_client_port = 12345;
void net_telem(const char *s) {
    extern int udp_tx(u32 daddr, u16 sport, u16 dport, const u8 *data, u32 len);
    extern u32 ip4(u8 a, u8 b, u8 c, u8 d);
    u32 sip = ip4(255,255,255,255); // broadcast so no ARP needed
    u32 sl = 0; while (s[sl]) sl++;
    udp_tx(sip, tftp_client_port, TELEM_PORT, (const u8*)s, sl);
}

static const char spin_chars[] = "|/-\\";
static unsigned spin_idx = 0;
static void pxe_print_ip(u32 ip) {
    ser_dec((ip >> 24) & 0xFF); ser_putc('.');
    ser_dec((ip >> 16) & 0xFF); ser_putc('.');
    ser_dec((ip >> 8) & 0xFF); ser_putc('.');
    ser_dec(ip & 0xFF);
}
static void pxe_status(u32 server_ip, const char *filename, u32 blk) {
    ser_putc('\r');
    ser_puts("[PXE] ");
    pxe_print_ip(server_ip);
    ser_putc(':');
    ser_puts(filename);
    ser_puts(" blk=");
    ser_dec(blk);
    ser_putc(' ');
    ser_putc(spin_chars[spin_idx++ & 3]);
}

static u32 tftp_build_rrq(u8 *buf, const char *filename) {
    u32 pos = 0;
    buf[pos++] = 0; buf[pos++] = TFTP_RRQ;
    while (*filename && pos < 128)
        buf[pos++] = (u8)*filename++;
    buf[pos++] = 0;
    const char *mode = "octet";
    while (*mode) buf[pos++] = (u8)*mode++;
    buf[pos++] = 0;
    return pos;
}

static u32 tftp_build_ack(u8 *buf, u16 block) {
    buf[0] = 0; buf[1] = TFTP_ACK;
    buf[2] = (block >> 8) & 0xFF;
    buf[3] = block & 0xFF;
    return 4;
}

static const char *tftp_error_str(u16 code) {
    switch (code) {
        case 1:  return "File not found";
        case 2:  return "Access violation";
        case 4:  return "Illegal operation";
        case 5:  return "Unknown transfer ID";
        default: return "Error";
    }
}

/* Wait for a NEW udp packet (count increases). Returns 1 if arrived. */
static int tftp_wait_new(u32 old_count) {
    for (int i = 0; i < 60000000; i++) {
        if (udp_rx_count() != old_count)
            return 1;
        { extern int net_poll_once(void); if ((i & 0x3F) == 0) net_poll_once(); }
        if ((i & 0xFFF) == 0)
            task_yield();
    }
    return 0;
}

int tftp_get(u32 server_ip, const char *filename, u8 *buf, u32 buf_size) {
    u8  tx_buf[564];
    u8  rx_buf[564];
    u32 tx_len;
    u16 block_num = 0;
    u32 total = 0;
    int first = 1;
    u16 server_port = TFTP_PORT;
    static int rrq_rounds = 0;

    ser_puts("[PXE] ");
    pxe_print_ip(server_ip);
    ser_putc(':');
    ser_puts(filename);
    ser_putc('\n');

    tftp_client_port++;
    rrq_rounds = 0;

    tx_len = tftp_build_rrq(tx_buf, filename);
    net_telem("Q");
    if (udp_tx(server_ip, tftp_client_port, TFTP_PORT, tx_buf, tx_len) < 0) {
        ser_puts("TFTP: send RRQ failed\n");
        return -1;
    }

    while (1) {
        int got = 0;
        for (int retry = 0; retry < TFTP_MAX_RETRIES; retry++) {
            u32 base = udp_rx_count();
            if (!tftp_wait_new(base)) {
                net_telem("W"); pxe_status(server_ip, filename, block_num);
                continue;
            }

            u32 cur = udp_rx_count();
            u32 pick = 0;
            for (u32 sq = base + 1; sq <= cur; sq++) {
                u32 plen = sizeof(rx_buf);
                u16 psp = 0, pdp = 0; u32 psa = 0;
                if (!udp_rx_get(sq, rx_buf, &plen, &psp, &pdp, &psa)) continue;
                if (plen < 4) continue;
                u16 op = (rx_buf[0] << 8) | rx_buf[1];
                if (op == TFTP_ERROR) { pick = sq; break; }
                if (op == TFTP_DATA) {
                    u16 b = (rx_buf[2] << 8) | rx_buf[3];
                    if (b == block_num + 1 || (b == block_num && b > 0)) { pick = sq; break; }
                }
            }
            if (!pick) continue;

            u32 rlen = sizeof(rx_buf);
            u16 psport = 0;
            udp_rx_get(pick, rx_buf, &rlen, &psport, 0, 0);
            if (rlen < 4) continue;

            u16 opcode = (rx_buf[0] << 8) | rx_buf[1];

            if (opcode == TFTP_DATA) {
                u16 blk = (rx_buf[2] << 8) | rx_buf[3];
                u32 data_len = rlen - 4;

                if (blk == block_num + 1) {
                    block_num++;
                    if (first) {
                        server_port = psport;
                        first = 0;
                    }
                    if (total + data_len <= buf_size) {
                        for (u32 i = 0; i < data_len; i++)
                            buf[total + i] = rx_buf[4 + i];
                        total += data_len;
                    } else {
                        ser_puts("TFTP: buffer overflow\n");
                        return -1;
                    }
                    tx_len = tftp_build_ack(tx_buf, block_num);
                    udp_tx(server_ip, tftp_client_port, server_port, tx_buf, tx_len);
                    // yield to let net stack drain before next block
                    for (volatile int _d=0; _d<5000; _d++) arch_pause();
                    task_yield();
                    net_telem("A1");
                    pxe_status(server_ip, filename, block_num);
                    if (data_len < TFTP_BLKSIZE) {
                        net_telem("D");
                        ser_putc('\r');
                        ser_puts("[PXE] done ");
                        ser_dec(total);
                        ser_puts(" bytes\n");
                        return (int)total;
                    }
                    got = 1;
                    break;
                } else if (blk == block_num && blk > 0) {
                    tx_len = tftp_build_ack(tx_buf, blk);
                    udp_tx(server_ip, tftp_client_port, server_port, tx_buf, tx_len);
                }
            } else if (opcode == TFTP_ERROR) {
                u16 ecode = (rx_buf[2] << 8) | rx_buf[3];
                net_telem("E");
                ser_puts("\nTFTP ERROR ");
                ser_dec(ecode);
                ser_puts(": ");
                ser_puts(tftp_error_str(ecode));
                ser_putc('\n');
                return -1;
            }
        }

        if (!got) {
            net_telem("R");
            pxe_status(server_ip, filename, block_num);
            if (block_num > 0) {
                if (++rrq_rounds > 60) {
                    rrq_rounds = 0;
                    ser_puts("\nTFTP: server not responding, abort\n");
                    return -1;
                }
                tx_len = tftp_build_ack(tx_buf, block_num);
                udp_tx(server_ip, tftp_client_port, server_port, tx_buf, tx_len);
            } else {
                if (++rrq_rounds > 10) {
                    rrq_rounds = 0;
                    ser_puts("\nTFTP: server not responding, abort\n");
                    return -1;
                }
                tx_len = tftp_build_rrq(tx_buf, filename);
                udp_tx(server_ip, tftp_client_port, TFTP_PORT, tx_buf, tx_len);
                first = 1;
                server_port = TFTP_PORT;
            }
        }
    }
}
