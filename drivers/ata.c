#include "ata.h"
#include "io.h"
#ifndef MINIMAL
#include "ahci.h"
#endif

static int use_ahci;

int ata_init(void) {
    use_ahci = 0;
#ifndef MINIMAL
    if (ahci_init() == 0) {
        use_ahci = 1;
        return 0;
    }
#endif

    u16 base = 0x1F0;
    for (int i = 0; i < 4; i++) inb(base + 7);
    outb(base + 6, 0xE0);
    for (int i = 0; i < 4; i++) inb(base + 7);
    outb(base + 2, 0);
    outb(base + 3, 0);
    outb(base + 4, 0);
    outb(base + 5, 0);
    outb(base + 7, 0xEC);

    u8 st = inb(base + 7);
    if (st == 0) return -1;

    int timeout = 1000000;
    while ((inb(base + 7) & 0x80) && --timeout);
    if (!timeout) return -1;
    timeout = 1000000;
    while (!(inb(base + 7) & 0x08) && --timeout);
    if (!timeout) return -1;

    u16 buf[256];
    for (int i = 0; i < 256; i++) buf[i] = inw(base);
    if (buf[0] == 0x0000 || buf[0] == 0xFFFF) return -1;
    return 0;
}

int ata_read_sectors(u32 lba, u32 count, u8 *buf) {
#ifndef MINIMAL
    if (use_ahci) return ahci_read_sectors(lba, count, buf);
#endif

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
    if (use_ahci) return ahci_write_sectors(lba, count, buf);
#endif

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
