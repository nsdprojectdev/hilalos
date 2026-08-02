#include "nvme.h"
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

#define REG_CAP   0x00
#define REG_VS    0x08
#define REG_CC    0x14
#define REG_CSTS  0x1C
#define REG_AQA   0x24
#define REG_ASQ   0x28
#define REG_ACQ   0x30

#define CC_EN     1
#define CSTS_RDY  (1<<0)

typedef struct {
    volatile u32 *mmio;
    u8 bus, dev;
    u64 phys;
} nvme_dev_t;

static nvme_dev_t devs[4];
static int nvme_cnt;

static int probar(u8 b, u8 d) {
    u32 v = pci_rd(b, d, 0, 0);
    if (v == 0xFFFFFFFF) return -1;
    if ((v & 0xFFFF) == 0) return -1;
    if (d == 0 && (v & 0x800000)) return 1;
    return 0;
}

static void find_nvme(void) {
    nvme_cnt = 0;
    for (int b = 0; b < 256; b++)
        for (int d = 0; d < 32; d++) {
            int r = probar(b, d);
            if (r < 0) { if (d == 0) break; else continue; }
            u32 c = pci_rd(b, d, 0, 8) >> 8;
            if ((c & 0xFFFFFF) == 0x010802) {
                u32 lo = pci_rd(b, d, 0, 0x10);
                u32 hi = pci_rd(b, d, 0, 0x14);
                if (lo & 1) continue;
                u64 addr = lo | ((u64)hi << 32);
                pci_wr(b, d, 0, 4, pci_rd(b, d, 0, 4) | 2);
                if (nvme_cnt < 4) {
                    devs[nvme_cnt].mmio = (volatile u32*)(unsigned long long)(addr & ~0xF);
                    devs[nvme_cnt].bus = b;
                    devs[nvme_cnt].dev = d;
                    devs[nvme_cnt].phys = addr & ~0xF;
                    nvme_cnt++;
                }
            }
        }
}

int nvme_init(void) {
    find_nvme();
    for (int i = 0; i < nvme_cnt; i++) {
        nvme_dev_t *d = &devs[i];
        volatile u32 *r = d->mmio;
        r[REG_CC / 4] = 0;
        int t = 10000000;
        while (t-- && (r[REG_CSTS / 4] & CSTS_RDY));
        if (!t) continue;
        u64 asq = (u64)pmm_alloc();
        u64 acq = (u64)pmm_alloc();
        if (!asq || !acq) continue;
        r[REG_AQA / 4] = 63 | (63 << 16);
        r[REG_ASQ / 4] = (u32)asq;
        r[REG_ASQ / 4 + 1] = (u32)(asq >> 32);
        r[REG_ACQ / 4] = (u32)acq;
        r[REG_ACQ / 4 + 1] = (u32)(acq >> 32);
        r[REG_CC / 4] = CC_EN | (6 << 10) | (4 << 14);
        t = 10000000;
        while (t-- && !(r[REG_CSTS / 4] & CSTS_RDY));
    }
    return 0;
}

int nvme_count(void) {
    return nvme_cnt;
}
