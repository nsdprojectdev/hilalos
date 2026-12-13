#include "ahci.h"
#include "io.h"
#include "pmm.h"

#define PCI_ADDR(b,d,f,o) (0x80000000u|((b)<<16)|((d)<<11)|((f)<<8)|((o)&0xFC))

static u32 pci_read(u8 b, u8 d, u8 f, u8 o) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    return inl(0xCFC);
}
static void pci_write(u8 b, u8 d, u8 f, u8 o, u32 v) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    outl(0xCFC, v);
}

#define PORT_OFF(i) (0x100+(i)*0x80)
#define GHCR_AE    (1u<<31)
#define CMD_ST     0x0001
#define CMD_FRE    0x0010
#define CMD_CR     0x8000
#define CMD_FR     0x4000
#define SCTL_COMRESET 0x301
#define SCTL_ACTIVE   0x300

#pragma pack(push, 1)
typedef struct {
    u32 flags, prdbc, ctba, ctbau, rsv[4];
} cmd_hdr_t;
typedef struct {
    u8  fis_type, flags, command, features;
    u8  lba0, lba1, lba2, device;
    u8  lba3, lba4, lba5, features_exp;
    u8  cnt0, cnt1, icc, control;
    u32 rsv;
} fis_reg_h2d_t;
typedef struct {
    fis_reg_h2d_t cfis;
    u8            acmd[16];
    u8            rsv[48];
} cmd_tbl_t;
typedef struct {
    u32 dba, dbau, rsv, dbc;
} prdt_t;
#pragma pack(pop)

static volatile u32 *abar;
static u64 cl_phys;
static int hba_ok, port_idx = -1;

static u32 rr(volatile u32 *b, int o) { return b[o/4]; }
static void rw(volatile u32 *b, int o, u32 v) { b[o/4]=v; }

int ahci_init(void) {
    int found_bus = -1, found_dev = -1, found_func = -1;
    for (int bus = 0; bus < 256 && found_bus < 0; bus++) {
        for (int dev = 0; dev < 32 && found_bus < 0; dev++) {
            u32 vendev = pci_read(bus, dev, 0, 0);
            if ((vendev & 0xFFFF) == 0xFFFF || (vendev & 0xFFFF) == 0x0000) continue;
            u32 reg = pci_read(bus, dev, 0, 0x08);
            u8 cc = (reg >> 24) & 0xFF;
            u8 sc = (reg >> 16) & 0xFF;
            u8 pi = (reg >> 8) & 0xFF;
            if (cc == 0x01 && sc == 0x06 && pi == 0x01) {
                found_bus = bus; found_dev = dev; found_func = 0;
                break;
            }
            for (int func = 1; func < 8; func++) {
                vendev = pci_read(bus, dev, func, 0);
                if ((vendev & 0xFFFF) == 0xFFFF || (vendev & 0xFFFF) == 0x0000) continue;
                reg = pci_read(bus, dev, func, 0x08);
                cc = (reg >> 24) & 0xFF;
                sc = (reg >> 16) & 0xFF;
                pi = (reg >> 8) & 0xFF;
                if (cc == 0x01 && sc == 0x06 && pi == 0x01) {
                    found_bus = bus; found_dev = dev; found_func = func;
                    break;
                }
            }
            if (found_bus >= 0) break;
        }
    }
    if (found_bus < 0) return -1;
    pci_write(found_bus, found_dev, found_func, 4, pci_read(found_bus, found_dev, found_func, 4) | 6);
    u32 bar5 = pci_read(found_bus, found_dev, found_func, 0x24);
    abar = (volatile u32*)(unsigned long long)(bar5 & ~0x3F);
    rw(abar, 0x04, rr(abar,0x04) | GHCR_AE);

    u32 pi = rr(abar, 0x0C);
    cl_phys = pmm_alloc();
    if (!cl_phys) return -1;

    for (int i = 0; i < 32; i++) {
        if (!(pi & (1u << i))) continue;
        volatile u32 *p = abar + PORT_OFF(i) / 4;

        rw(p, 0x18, rr(p,0x18) & ~CMD_ST);
        u32 tw = 10000;
        while ((rr(p,0x18) & CMD_CR) && --tw);
        rw(p, 0x18, rr(p,0x18) & ~CMD_FRE);

        rw(p, 0x2C, SCTL_COMRESET);
        for (volatile int d = 0; d < 10000; d++);
        rw(p, 0x2C, SCTL_ACTIVE);

        tw = 50000;
        u32 ssts;
        do { ssts = rr(p, 0x28); } while ((ssts & 0x0F) != 3 && --tw);
        if ((ssts & 0x0F) != 3) continue;

        rw(p, 0x30, 0xFFFFFFFF);
        rw(p, 0x00, (u32)cl_phys);
        rw(p, 0x04, 0);
        u64 f = pmm_alloc();
        if (!f) return -1;
        rw(p, 0x08, (u32)f);
        rw(p, 0x0C, 0);
        rw(p, 0x14, 0);
        rw(p, 0x18, CMD_FRE | CMD_ST);

        tw = 50000;
        while ((rr(p,0x20) & 0x80) && --tw);

        u32 sig = rr(p, 0x24);
        u32 tfd = rr(p, 0x20);
        u32 isr = rr(p, 0x10);
        rw(p, 0x10, isr);

        if (sig != 0x00000101 || (tfd & 0x01)) {
            rw(p, 0x18, rr(p,0x18) & ~CMD_ST);
            continue;
        }

        port_idx = i;
        hba_ok = 1;
        break;
    }
    return hba_ok ? 0 : -1;
}

int ahci_read_sectors(u32 lba, u32 count, u8 *buf) {
    if (!hba_ok || port_idx < 0) return -1;
    if (!count) return 0;

    volatile u32 *p = abar + PORT_OFF(port_idx) / 4;
    cmd_hdr_t *cl = (cmd_hdr_t*)(unsigned long long)cl_phys;

    u64 dma_phys = pmm_alloc();
    u64 ct_phys = pmm_alloc();
    if (!dma_phys || !ct_phys) {
        if (dma_phys) pmm_free(dma_phys);
        if (ct_phys) pmm_free(ct_phys);
        return -1;
    }
    cmd_tbl_t *ct = (cmd_tbl_t*)(unsigned long long)ct_phys;

    u32 done = 0;
    int err = 0;
    while (done < count && !err) {
        u32 batch = count - done;
        if (batch > 8) batch = 8;

        u32 tw = 100000;
        while ((rr(p,0x20) & 0x88) && --tw);
        if (!tw) { err = 1; break; }

        for (u32 i = 0; i < 0x80/4; i++) ((volatile u32*)ct)[i] = 0;

        ct->cfis.fis_type = 0x27;
        ct->cfis.flags = 0x80;
        ct->cfis.command = 0x25;
        ct->cfis.lba0 = lba & 0xFF;
        ct->cfis.lba1 = (lba >> 8) & 0xFF;
        ct->cfis.lba2 = (lba >> 16) & 0xFF;
        ct->cfis.device = 0x40;
        ct->cfis.lba3 = (lba >> 24) & 0xFF;
        ct->cfis.lba4 = ((u64)lba >> 32) & 0xFF;
        ct->cfis.lba5 = ((u64)lba >> 40) & 0xFF;
        ct->cfis.cnt0 = batch & 0xFF;
        ct->cfis.cnt1 = (batch >> 8) & 0xFF;

        prdt_t *prdt = (prdt_t*)((u8*)ct + 0x80);
        prdt->dba = (u32)dma_phys;
        prdt->dbc = (batch * 512 - 1) | 0x80000000;

        cl[0].flags = 0x00010000;   /* QEMU: opts=0 (read), prdtl=1 */
        cl[0].prdbc = batch * 512;
        cl[0].ctba = (u32)ct_phys;

        rw(p, 0x10, 0xFFFFFFFF);
        rw(p, 0x38, 1);

        u32 tout = 500000;
        while ((rr(p,0x38) & 1) && --tout);
        if (!tout) { err = 1; break; }

        u32 tfd = rr(p, 0x20);
        if (tfd & 0x01) { rw(p, 0x30, rr(p,0x30)); err = 1; break; }

        u8 *src = (u8*)(unsigned long long)dma_phys;
        for (u32 j = 0; j < batch * 512; j++) buf[done * 512 + j] = src[j];

        done += batch;
        lba += batch;
    }

    pmm_free(dma_phys);
    pmm_free(ct_phys);
    return err ? -1 : 0;
}

int ahci_write_sectors(u32 lba, u32 count, const u8 *buf) {
    if (!hba_ok || port_idx < 0) return -1;
    if (!count) return 0;

    volatile u32 *p = abar + PORT_OFF(port_idx) / 4;
    cmd_hdr_t *cl = (cmd_hdr_t*)(unsigned long long)cl_phys;

    u64 dma_phys = pmm_alloc();
    u64 ct_phys = pmm_alloc();
    if (!dma_phys || !ct_phys) {
        if (dma_phys) pmm_free(dma_phys);
        if (ct_phys) pmm_free(ct_phys);
        return -1;
    }
    cmd_tbl_t *ct = (cmd_tbl_t*)(unsigned long long)ct_phys;

    u32 done = 0;
    int err = 0;
    while (done < count && !err) {
        u32 batch = count - done;
        if (batch > 8) batch = 8;

        u32 tw = 100000;
        while ((rr(p,0x20) & 0x88) && --tw);
        if (!tw) { err = 1; break; }

        for (u32 i = 0; i < 0x80/4; i++) ((volatile u32*)ct)[i] = 0;

        ct->cfis.fis_type = 0x27;
        ct->cfis.flags = 0x80;
        ct->cfis.command = 0x35;
        ct->cfis.lba0 = lba & 0xFF;
        ct->cfis.lba1 = (lba >> 8) & 0xFF;
        ct->cfis.lba2 = (lba >> 16) & 0xFF;
        ct->cfis.device = 0x40;
        ct->cfis.lba3 = (lba >> 24) & 0xFF;
        ct->cfis.lba4 = ((u64)lba >> 32) & 0xFF;
        ct->cfis.lba5 = ((u64)lba >> 40) & 0xFF;
        ct->cfis.cnt0 = batch & 0xFF;
        ct->cfis.cnt1 = (batch >> 8) & 0xFF;

        u8 *dst = (u8*)(unsigned long long)dma_phys;
        for (u32 j = 0; j < batch * 512; j++) dst[j] = buf[done * 512 + j];

        prdt_t *prdt = (prdt_t*)((u8*)ct + 0x80);
        prdt->dba = (u32)dma_phys;
        prdt->dbc = (batch * 512 - 1);

        cl[0].flags = 0x00010040;   /* QEMU: opts W=1 (bit6), prdtl=1 */
        cl[0].prdbc = batch * 512;
        cl[0].ctba = (u32)ct_phys;

        rw(p, 0x10, 0xFFFFFFFF);
        rw(p, 0x38, 1);

        u32 tout = 500000;
        while ((rr(p,0x38) & 1) && --tout);
        if (!tout) { err = 1; break; }

        u32 tfd = rr(p, 0x20);
        if (tfd & 0x01) { rw(p, 0x30, rr(p,0x30)); err = 1; break; }

        done += batch;
        lba += batch;
    }

    pmm_free(dma_phys);
    pmm_free(ct_phys);
    return err ? -1 : 0;
}
int ahci_identify(u16 *out) {
    if (!hba_ok || port_idx < 0) return -1;
    volatile u32 *p = abar + PORT_OFF(port_idx) / 4;
    cmd_hdr_t *cl = (cmd_hdr_t*)(unsigned long long)cl_phys;
    u64 dma_phys = pmm_alloc();
    u64 ct_phys = pmm_alloc();
    if (!dma_phys || !ct_phys) {
        if (dma_phys) pmm_free(dma_phys);
        if (ct_phys) pmm_free(ct_phys);
        return -1;
    }
    cmd_tbl_t *ct = (cmd_tbl_t*)(unsigned long long)ct_phys;
    for (u32 i = 0; i < 0x80/4; i++) ((volatile u32*)ct)[i] = 0;
    ct->cfis.fis_type = 0x27;
    ct->cfis.flags = 0x80;
    ct->cfis.command = 0xEC;
    ct->cfis.device = 0x00;
    prdt_t *prdt = (prdt_t*)((u8*)ct + 0x80);
    prdt->dba = (u32)dma_phys;
    prdt->dbc = (512 - 1) | 0x80000000;
    cl[0].flags = 0x00010000;
    cl[0].prdbc = 512;
    cl[0].ctba = (u32)ct_phys;
    u32 tw = 100000;
    while ((rr(p,0x20) & 0x88) && --tw);
    if (!tw) { pmm_free(dma_phys); pmm_free(ct_phys); return -1; }
    rw(p, 0x10, 0xFFFFFFFF);
    rw(p, 0x38, 1);
    u32 tout = 500000;
    while ((rr(p,0x38) & 1) && --tout);
    int ok = 1;
    if (!tout) ok = 0;
    else {
        u32 tfd = rr(p, 0x20);
        if (tfd & 0x01) { rw(p, 0x30, rr(p,0x30)); ok = 0; }
    }
    if (ok) {
        u8 *src = (u8*)(unsigned long long)dma_phys;
        for (int i=0;i<256;i++) out[i] = src[i*2] | (src[i*2+1]<<8);
        if (out[0]==0x0000 || out[0]==0xFFFF) ok=0;
    }
    pmm_free(dma_phys);
    pmm_free(ct_phys);
    return ok ? 0 : -1;
}

