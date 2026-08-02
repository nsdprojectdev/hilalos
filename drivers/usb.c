#include "usb.h"
#include "io.h"
#include "pmm.h"

#define PCI_ADDR(b,d,f,o) (0x80000000u|((b)<<16)|((d)<<11)|((f)<<8)|((o)&0xFC))

static u32 pci_rd(u8 b, u8 d, u8 f, u8 o) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    return inl(0xCFC);
}

#define UHCI_CMD     0
#define UHCI_STS     2
#define UHCI_INTR    4
#define UHCI_FRNUM   6
#define UHCI_FLBASE  8
#define UHCI_SOF     0x0C
#define UHCI_PORTSC1 0x10
#define UHCI_PORTSC2 0x12

#define CMD_HCRESET 2
#define CMD_RS      1
#define CMD_CF      0x40
#define PORTSC_CCS  1

typedef struct {
    u16 io_base;
    u8 bus, dev, func;
} uhci_t;

static uhci_t uhcis[8];
static int uhci_count;

static int probar(u8 b, u8 d) {
    u32 v = pci_rd(b, d, 0, 0);
    if (v == 0xFFFFFFFF) return -1;
    if ((v & 0xFFFF) == 0) return -1;
    if (d == 0 && (v & 0x800000)) return 1;
    return 0;
}

static void find_uhci(void) {
    uhci_count = 0;
    for (int b = 0; b < 256; b++)
        for (int d = 0; d < 32; d++) {
            int r = probar(b, d);
            if (r < 0) { if (d == 0) break; else continue; }
            for (int f = 0; f < 8; f++) {
                u32 c = pci_rd(b, d, f, 8) >> 8;
                if ((c & 0xFFFFFF) == 0x0C0300) {
                    u32 bar0 = pci_rd(b, d, f, 0x10);
                    if (uhci_count < 8 && (bar0 & 1)) {
                        uhcis[uhci_count].io_base = bar0 & ~1;
                        uhcis[uhci_count].bus = b;
                        uhcis[uhci_count].dev = d;
                        uhcis[uhci_count].func = f;
                        uhci_count++;
                    }
                }
                if (!(pci_rd(b, d, 0, 0) & 0x800000)) break;
            }
        }
}

int usb_init(void) {
    find_uhci();
    for (int i = 0; i < uhci_count; i++) {
        uhci_t *u = &uhcis[i];
        outw(u->io_base + UHCI_CMD, CMD_HCRESET);
        int t = 100000;
        while (t-- && (inw(u->io_base + UHCI_CMD) & CMD_HCRESET));
        u64 fl = (u64)pmm_alloc();
        if (!fl) continue;
        for (int j = 0; j < 1024; j++)
            *(u32*)(unsigned long long)(fl + j*4) = 1;
        outl(u->io_base + UHCI_FLBASE, (u32)fl);
        outw(u->io_base + UHCI_SOF, 0x40);
        outw(u->io_base + UHCI_CMD, CMD_RS | CMD_CF);
    }
    return 0;
}

int usb_count(void) {
    return uhci_count;
}
