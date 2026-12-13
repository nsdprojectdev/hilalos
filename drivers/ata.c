#include "ata.h"
#include "io.h"
#ifndef MINIMAL
#include "ahci.h"
#endif

static int use_ahci;
u16 ata_sel_base = 0;
u8 ata_sel_drive = 0;

static int pio_identify_one(u16 base, u8 drive, char *model_out, u64 *lba_out);

int ata_init(void) {
    use_ahci = 0;
#ifndef MINIMAL
    if (ahci_init() == 0) {
        use_ahci = 1;
        return 0;
    }
#endif

    /* PIO presence scan with spin-up retries (cold boot needs time) */
    char model[41];
    u64 lba;
    struct {u16 base; u8 drive;} tbl[4] = {{0x1F0, ATA_DRIVE_MASTER},{0x1F0, ATA_DRIVE_SLAVE},{0x170, ATA_DRIVE_MASTER},{0x170, ATA_DRIVE_SLAVE}};
    for (int round = 0; round < 3; round++) {
        for (int i = 0; i < 4; i++)
            if (pio_identify_one(tbl[i].base, tbl[i].drive, model, &lba) == 0) {
                ata_sel_base = tbl[i].base;
                ata_sel_drive = tbl[i].drive;
                return 0;
            }
        for (volatile int d = 0; d < 5000000; d++); // spin-up delay
    }
    return -1;
}

/* IDENTIFY primary master. Returns 0 on success.
 * model_out: 41-byte buffer (40 chars + NUL, byte-swapped ASCII).
 * lba_out: total LBA48 sectors (falls back to LBA28).
 * NOTE: PIO path only. On AHCI-only systems this fails -> installer aborts
 * (fail closed). */
static int pio_identify_one(u16 base, u8 drive, char *model_out, u64 *lba_out) {
    outb(base + 6, drive);
    for (int i = 0; i < 4; i++) inb(base + 7);
    if (inb(base + 7) == 0xFF) return -1; // floating bus, no device
    outb(base + 2, 0);
    outb(base + 3, 0);
    outb(base + 4, 0);
    outb(base + 5, 0);
    outb(base + 7, ATA_CMD_IDENTIFY);
    int timeout = 1000000;
    while ((inb(base + 7) & ATA_STATUS_BSY) && --timeout);
    if (!timeout) return -1;
    u8 st = inb(base + 7);
    if (st == 0 || (st & ATA_STATUS_ERR)) return -1;
    timeout = 1000000;
    while (!(inb(base + 7) & ATA_STATUS_DRQ) && --timeout);
    if (!timeout) return -1;
    u16 buf[256];
    for (int i = 0; i < 256; i++) buf[i] = inw(base);
    if (buf[0] == 0x0000 || buf[0] == 0xFFFF) return -1;
    for (int i = 0; i < 20; i++) {
        model_out[i * 2] = (buf[23 + i] >> 8) & 0xFF;
        model_out[i * 2 + 1] = buf[23 + i] & 0xFF;
    }
    model_out[40] = 0;
    u64 lba = ((u64)buf[103] << 48) | ((u64)buf[102] << 32) |
              ((u64)buf[101] << 16) | (u64)buf[100];
    if (lba == 0)
        lba = ((u64)buf[61] << 16) | (u64)buf[60];
    if (lba == 0) return -1;
    *lba_out = lba;
    return 0;
}
int ata_identify(char *model_out, u64 *lba_out) {
    // 1) AHCI first (if available, covers SATA AHCI)
    {
        u16 buf[256];
        if (ahci_identify(buf) == 0) {
            for (int i = 0; i < 20; i++) {
                model_out[i * 2] = (buf[23 + i] >> 8) & 0xFF;
                model_out[i * 2 + 1] = buf[23 + i] & 0xFF;
            }
            model_out[40] = 0;
            u64 lba = ((u64)buf[103] << 48) | ((u64)buf[102] << 32) |
                      ((u64)buf[101] << 16) | (u64)buf[100];
            if (lba == 0)
                lba = ((u64)buf[61] << 16) | (u64)buf[60];
            if (lba != 0) { *lba_out = lba; return 0; }
        }
    }
    // 2) PIO scan: 0x1F0 master/slave, 0x170 master/slave
    struct {u16 base; u8 drive;} tbl[4] = {{0x1F0, ATA_DRIVE_MASTER},{0x1F0, ATA_DRIVE_SLAVE},{0x170, ATA_DRIVE_MASTER},{0x170, ATA_DRIVE_SLAVE}};
    for (int i=0;i<4;i++) if (pio_identify_one(tbl[i].base, tbl[i].drive, model_out, lba_out)==0) return 0;
    u16 base = 0x1F0;
    outb(base + 6, ATA_DRIVE_MASTER);
    for (int i = 0; i < 4; i++) inb(base + 7);
    outb(base + 2, 0);
    outb(base + 3, 0);
    outb(base + 4, 0);
    outb(base + 5, 0);
    outb(base + 7, ATA_CMD_IDENTIFY);
    int timeout = 1000000;
    while ((inb(base + 7) & ATA_STATUS_BSY) && --timeout);
    if (!timeout) return -1;
    u8 st = inb(base + 7);
    if (st == 0 || (st & ATA_STATUS_ERR)) return -1;
    timeout = 1000000;
    while (!(inb(base + 7) & ATA_STATUS_DRQ) && --timeout);
    if (!timeout) return -1;
    u16 buf[256];
    for (int i = 0; i < 256; i++) buf[i] = inw(base);
    if (buf[0] == 0x0000 || buf[0] == 0xFFFF) return -1;
    for (int i = 0; i < 20; i++) {
        model_out[i * 2] = (buf[23 + i] >> 8) & 0xFF;
        model_out[i * 2 + 1] = buf[23 + i] & 0xFF;
    }
    model_out[40] = 0;
    u64 lba = ((u64)buf[103] << 48) | ((u64)buf[102] << 32) |
              ((u64)buf[101] << 16) | (u64)buf[100];
    if (lba == 0)
        lba = ((u64)buf[61] << 16) | (u64)buf[60];
    if (lba == 0) return -1;
    *lba_out = lba;
    return 0;
}

int ata_read_sectors(u32 lba, u32 count, u8 *buf) {
#ifndef MINIMAL
    if (use_ahci) {
        int _r = ahci_read_sectors(lba, count, buf);
        if (_r == 0) return 0;
    }
#endif
    u16 bases[2]; u8 drives[2];
    if (ata_sel_base != 0) {
        bases[0] = ata_sel_base; drives[0] = ata_sel_drive;
        bases[1] = (ata_sel_base == 0x1F0) ? 0x170 : 0x1F0; drives[1] = 0xE0;
    } else {
        bases[0] = 0x1F0; drives[0] = 0xE0;
        bases[1] = 0x170; drives[1] = 0xE0;
    }
    for (int _b=0; _b<2; _b++) {
        u16 base = bases[_b];
        u8 drv = drives[_b];
        int _ok = 1;
        u32 _lba = lba;
        for (u32 s = 0; s < count; s++) {
            int timeout = 1000000;
            while ((inb(base + 7) & 0x80) && --timeout);
            if (!timeout) { _ok=0; break; }
            outb(base + 6, drv | ((_lba >> 24) & 0x0F));
            outb(base + 1, 0);
            outb(base + 2, 1);
            outb(base + 3, _lba & 0xFF);
            outb(base + 4, (_lba >> 8) & 0xFF);
            outb(base + 5, (_lba >> 16) & 0xFF);
            outb(base + 7, 0x20);
            timeout = 1000000;
            while ((inb(base + 7) & 0x80) && --timeout);
            if (!timeout) { _ok=0; break; }
            timeout = 1000000;
            while (!(inb(base + 7) & 0x08) && --timeout);
            if (!timeout) { _ok=0; break; }
            for (int i = 0; i < 256; i++) {
                u16 w = inw(base);
                buf[s * 512 + i * 2] = w & 0xFF;
                buf[s * 512 + i * 2 + 1] = (w >> 8) & 0xFF;
            }
            _lba++;
        }
        if (_ok) return 0;
    }
    return -1;
    u16 base = 0x1F0;
    for (u32 s = 0; s < count; s++) {
        int timeout = 1000000;
        while ((inb(base + 7) & 0x80) && --timeout);
        if (!timeout) return -1;

        outb(base + 6, 0xE0 | ((lba >> 24) & 0x0F));
        outb(base + 1, 0);
        outb(base + 2, 1);
        outb(base + 3, lba & 0xFF);
        outb(base + 4, (lba >> 8) & 0xFF);
        outb(base + 5, (lba >> 16) & 0xFF);
        outb(base + 7, 0x20);

        timeout = 1000000;
        while ((inb(base + 7) & 0x80) && --timeout);
        if (!timeout) return -1;
        timeout = 1000000;
        while (!(inb(base + 7) & 0x08) && --timeout);
        if (!timeout) return -1;

        for (int i = 0; i < 256; i++) {
            u16 w = inw(base);
            buf[s * 512 + i * 2] = w & 0xFF;
            buf[s * 512 + i * 2 + 1] = (w >> 8) & 0xFF;
        }
        lba++;
    }
    return 0;
}

int ata_write_sectors(u32 lba, u32 count, const u8 *buf) {
#ifndef MINIMAL
    if (use_ahci) {
        int _r = ahci_write_sectors(lba, count, buf);
        if (_r == 0) return 0;
    }
#endif
    // PIO: detected port first, then fallback
    u16 bases[2]; u8 drives[2];
    if (ata_sel_base != 0) {
        bases[0] = ata_sel_base; drives[0] = ata_sel_drive;
        bases[1] = (ata_sel_base == 0x1F0) ? 0x170 : 0x1F0; drives[1] = 0xE0;
    } else {
        bases[0] = 0x1F0; drives[0] = 0xE0;
        bases[1] = 0x170; drives[1] = 0xE0;
    }
    for (int _b=0; _b<2; _b++) {
        u16 base = bases[_b];
        u8 drv = drives[_b];
        int _ok = 1;
        u32 _lba = lba;
        for (u32 s = 0; s < count; s++) {
            int timeout = 1000000;
            while ((inb(base + 7) & 0x80) && --timeout);
            if (!timeout) { _ok=0; break; }
            outb(base + 6, drv | ((_lba >> 24) & 0x0F));
            outb(base + 1, 0);
            outb(base + 2, 1);
            outb(base + 3, _lba & 0xFF);
            outb(base + 4, (_lba >> 8) & 0xFF);
            outb(base + 5, (_lba >> 16) & 0xFF);
            outb(base + 7, 0x30);
            timeout = 1000000;
            while ((inb(base + 7) & 0x80) && --timeout);
            if (!timeout) { _ok=0; break; }
            timeout = 1000000;
            while (!(inb(base + 7) & 0x08) && --timeout);
            if (!timeout) { _ok=0; break; }
            for (int i = 0; i < 256; i++) {
                u16 w = buf[s * 512 + i * 2] | ((u16)buf[s * 512 + i * 2 + 1] << 8);
                outw(base, w);
            }
            timeout = 1000000;
            while ((inb(base + 7) & 0x80) && --timeout);
            if (!timeout) { _ok=0; break; }
            if (inb(base + 7) & 0x01) { _ok=0; break; }
            _lba++;
        }
        if (_ok) return 0;
    }
    return -1;
    // legacy single-base tail (unreachable after multi-base loop, kept for reference)
    u16 base = 0x1F0;
    for (u32 s = 0; s < count; s++) {
        int timeout = 1000000;
        while ((inb(base + 7) & 0x80) && --timeout);
        if (!timeout) return -1;

        outb(base + 6, 0xE0 | ((lba >> 24) & 0x0F));
        outb(base + 1, 0);
        outb(base + 2, 1);
        outb(base + 3, lba & 0xFF);
        outb(base + 4, (lba >> 8) & 0xFF);
        outb(base + 5, (lba >> 16) & 0xFF);
        outb(base + 7, 0x30);

        timeout = 1000000;
        while ((inb(base + 7) & 0x80) && --timeout);
        if (!timeout) return -1;
        timeout = 1000000;
        while (!(inb(base + 7) & 0x08) && --timeout);
        if (!timeout) return -1;

        for (int i = 0; i < 256; i++) {
            u16 w = buf[s * 512 + i * 2] | ((u16)buf[s * 512 + i * 2 + 1] << 8);
            outw(base, w);
        }

        timeout = 1000000;
        while ((inb(base + 7) & 0x80) && --timeout);
        if (!timeout) return -1;
        if (inb(base + 7) & 0x01) return -1;

        lba++;
    }
    return 0;
}
