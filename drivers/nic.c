#include "nic.h"
#include "io.h"
#include "pmm.h"

#define PCI_ADDR(b,d,f,o) (0x80000000u|((b)<<16)|((d)<<11)|((f)<<8)|((o)&0xFC))

static u32 pci_rd(u8 b, u8 d, u8 f, u8 o) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    return inl(0xCFC);
}
static void pci_wr(u8 b, u8 d, u8 f, u8 o, u32 v) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    outl(0xCFC, v);
}

#define REG_CTRL   0x0000
#define REG_STATUS 0x0008
#define REG_RCTL   0x0100
#define REG_TCTL   0x0400

#define RCTL_EN  (1<<1)
#define RCTL_UPE (1<<2)
#define RCTL_MPE (1<<3)
#define TCTL_EN  (1<<1)
#define TCTL_PSP (1<<3)
#define CTRL_SLU (1<<6)
#define CTRL_RST (1<<26)

typedef struct {
    volatile u32 *mmio;
    u8 bus, dev;
    u16 vendor, device;
} nic_dev_t;

static nic_dev_t devs[4];
static int nic_cnt;

static void find_nic(void) {
    nic_cnt = 0;
    for (int b = 0; b < 256; b++)
        for (int d = 0; d < 32; d++) {
            /* V1: vendor ID check BEFORE any class/BAR access. An absent
             * device returns 0xFFFFFFFF (or 0x0000) on config reads. */
            u32 cid = pci_rd(b, d, 0, 0);
            if (cid == 0xFFFFFFFF || (cid & 0xFFFF) == 0) break;
            u32 cls = (pci_rd(b, d, 0, 8) >> 8) & 0xFFFFFF;
            if (cls != 0x020000) continue;
            /* V2/V3: BAR0 present + memory-space type checks. */
            u32 lo = pci_rd(b, d, 0, 0x10);
            u32 hi = 0;
            if ((lo & ~0xF) == 0) {
                ser_puts("NIC: reject "); ser_hex(b); ser_puts(":"); ser_hex(d);
                ser_puts(" vend="); ser_hex(cid & 0xFFFF);
                ser_puts(" dev="); ser_hex((cid >> 16) & 0xFFFF);
                ser_puts(" BAR not programmed\n");
                continue;
            }
            if (lo & 1) {
                ser_puts("NIC: reject "); ser_hex(b); ser_puts(":"); ser_hex(d);
                ser_puts(" vend="); ser_hex(cid & 0xFFFF);
                ser_puts(" dev="); ser_hex((cid >> 16) & 0xFFFF);
                ser_puts(" IO-space BAR\n");
                continue;
            }
            if (((lo >> 1) & 3) == 2)
                hi = pci_rd(b, d, 0, 0x14);   /* 64-bit BAR: high dword */
            u64 addr = (u64)(lo & ~0xF) | ((u64)hi << 32);
            /* V4: canonical address check (bits 47..63 all 0 or all 1). */
            if ((addr >> 47) != 0 && (addr >> 47) != 0x1FFFF) {
                ser_puts("NIC: reject "); ser_hex(b); ser_puts(":"); ser_hex(d);
                ser_puts(" vend="); ser_hex(cid & 0xFFFF);
                ser_puts(" dev="); ser_hex((cid >> 16) & 0xFFFF);
                ser_puts(" BAR="); ser_hex(addr);
                ser_puts(" non-canonical\n");
                continue;
            }
            pci_wr(b, d, 0, 4, pci_rd(b, d, 0, 4) | 2);
            if (nic_cnt < 4) {
                devs[nic_cnt].mmio = (volatile u32*)(unsigned long long)addr;
                devs[nic_cnt].bus = b;
                devs[nic_cnt].dev = d;
                devs[nic_cnt].vendor = cid & 0xFFFF;
                devs[nic_cnt].device = (cid >> 16) & 0xFFFF;
                nic_cnt++;
                ser_puts("NIC: found "); ser_hex(b); ser_puts(":"); ser_hex(d);
                ser_puts(" vend="); ser_hex(cid & 0xFFFF);
                ser_puts(" dev="); ser_hex((cid >> 16) & 0xFFFF);
                ser_puts(" mmio="); ser_hex(addr); ser_putc('\n');
            }
        }
    if (!nic_cnt)
        ser_puts("NIC: none found, continuing without NIC\n");
}

int nic_init(void) {
    find_nic();
    for (int i = 0; i < nic_cnt; i++) {
        nic_dev_t *n = &devs[i];
        volatile u32 *r = n->mmio;
        r[REG_CTRL / 4] = (r[REG_CTRL / 4] | CTRL_SLU) & ~CTRL_RST;
        int t = 10000;
        while (t-- && (r[REG_CTRL / 4] & CTRL_RST));
        r[REG_RCTL / 4] = RCTL_EN | RCTL_UPE | RCTL_MPE | (3 << 16);
        r[REG_TCTL / 4] = TCTL_EN | TCTL_PSP | (0x40 << 0) | (0x40 << 12);
    }
    return 0;
}

int nic_count(void) {
    return nic_cnt;
}
// Add to nic.c after nic_init

int nic_get_mac(int idx, u8 *mac_out) {
    if (idx < 0 || idx >= nic_cnt) return -1;
    nic_dev_t *n = &devs[idx];
    volatile u32 *r = n->mmio;
    
    u32 ral = r[0x5400/4];  // RAL
    u32 rah = r[0x5404/4];  // RAH
    
    mac_out[0] = ral & 0xFF;
    mac_out[1] = (ral >> 8) & 0xFF;
    mac_out[2] = (ral >> 16) & 0xFF;
    mac_out[3] = (ral >> 24) & 0xFF;
    mac_out[4] = rah & 0xFF;
    mac_out[5] = (rah >> 8) & 0xFF;
    return 0;
}
