//=============================================================================
// HilalOS HDD installer — kernel/install.c
//=============================================================================
// Writes the RUNNING kernel to the ATA disk (primary master):
//   LBA 0      : MBR (embedded stage1 code + fresh partition table)
//   LBA 1-63   : embedded stage2 (verified 63 sectors)
//   LBA 64+    : HBO reconstructed from RAM (header + payload)
//   LBA 640+   : fresh FAT32 (~64MB, mirrors mkfs.vfat geometry)
// Then verifies by read-back. No VFS remount, no USB reads needed:
// everything comes from RAM + embedded blobs.
//
// Layout limits: HBO must fit LBA 64..639 (576 sectors = 294912 bytes).
// Target disk must be >= 64MB. Single ATA disk assumed (documented).
//=============================================================================

#include "hilalos.h"
#include "io.h"
#include "ata.h"
#include "pmm.h"
#include "hfs.h"
#include "fat32.h"

void bootcount_reset(void);

#define KERNEL_BASE 0x100000u
#define HBO_LBA 64
#define HBO_B_LBA 351
#define HBO_SLOT_SECTORS 575
#define BC_LBA 639
#define PART_LBA 640
#define FAT_SECTORS 130432u
#define KERNEL_SPACE_SECTORS 576u

extern u8 _binary_stage1_bin_start[];
extern u8 _binary_stage1_bin_end[];
extern u8 _binary_stage2_bin_start[];
extern u8 _binary_stage2_bin_end[];
extern u8 kernel_data_end[];
extern u8 kernel_bss_start[];
extern u8 kernel_bss_end[];

static u8 secbuf[512];

static void put16(u8 *b, int off, u16 v) {
    b[off] = v & 0xFF;
    b[off + 1] = (v >> 8) & 0xFF;
}

static void put32(u8 *b, int off, u32 v) {
    b[off] = v & 0xFF;
    b[off + 1] = (v >> 8) & 0xFF;
    b[off + 2] = (v >> 16) & 0xFF;
    b[off + 3] = (v >> 24) & 0xFF;
}

static u32 get32(const u8 *b, int off) {
    return (u32)b[off] | ((u32)b[off + 1] << 8) |
           ((u32)b[off + 2] << 16) | ((u32)b[off + 3] << 24);
}

static void zsec(void) {
    for (int i = 0; i < 512; i++) secbuf[i] = 0;
}

/* HBO payload byte at file offset f (36 = first payload byte) */
static u8 hbo_byte(const u8 *hdr, u32 f) {
    if (f < 36) return hdr[f];
    return ((const u8 *)(unsigned long long)KERNEL_BASE)[f - 36];
}

/* Build HBO header for the RUNNING image. Returns payload size or 0. */
static u32 hbo_build(u8 *hdr) {
    u64 data_end = (u64)(unsigned long long)kernel_data_end;
    u64 bss_start = (u64)(unsigned long long)kernel_bss_start;
    u64 bss_end = (u64)(unsigned long long)kernel_bss_end;
    if (data_end <= KERNEL_BASE || data_end > KERNEL_BASE + 2 * 1024 * 1024)
        return 0;
    if (bss_end < bss_start || bss_end - bss_start > 2 * 1024 * 1024)
        return 0;
    /* BSS may start after data_end (ALIGN padding gap); entry.c zeroes it */
    if (bss_start < KERNEL_BASE || bss_start >= KERNEL_BASE + 2 * 1024 * 1024)
        return 0;
    u32 ksize = (u32)(data_end - KERNEL_BASE);
    u32 bss = (u32)(bss_end - bss_start);
    if (36u + ksize > KERNEL_SPACE_SECTORS * 512u)
        return 0;
    hdr[0] = 'H'; hdr[1] = 'B'; hdr[2] = 'O'; hdr[3] = 1;
    put16(hdr, 4, 1);
    put16(hdr, 6, 0);
    put32(hdr, 8, 0);
    put32(hdr, 12, 0);
    put32(hdr, 16, ksize);
    put32(hdr, 20, bss);
    u32 cks = 0;
    const u8 *p = (const u8 *)(unsigned long long)KERNEL_BASE;
    for (u32 i = 0; i + 4 <= ksize; i += 4)
        cks ^= get32(p, i);
    put32(hdr, 24, cks);
    put32(hdr, 28, 0);
    put32(hdr, 32, 0);
    return ksize;
}

/* Write `count` sectors from a RAM stream starting at file offset `off`. */
static int stream_write(u32 lba, const u8 *hdr, u32 off, u32 count) {
    for (u32 s = 0; s < count; s++) {
        for (int i = 0; i < 512; i++)
            secbuf[i] = hbo_byte(hdr, off + s * 512u + i);
        if (ata_write_sectors(lba + s, 1, secbuf) != 0)
            return -1;
    }
    return 0;
}

static int write_mbr(void) {
    u64 s1len = (u64)(_binary_stage1_bin_end - _binary_stage1_bin_start);
    if (s1len < 446) return -1;
    zsec();
    for (int i = 0; i < 446; i++)
        secbuf[i] = _binary_stage1_bin_start[i];
    /* partition 1: bootable FAT32 LBA */
    secbuf[0x1BE] = 0x80;
    secbuf[0x1BF] = 0x00;
    secbuf[0x1C0] = 0x02;
    secbuf[0x1C1] = 0x00;
    secbuf[0x1C2] = 0x0C;
    secbuf[0x1C3] = 0xFF;
    secbuf[0x1C4] = 0xFF;
    secbuf[0x1C5] = 0xFF;
    put32(secbuf, 0x1C6, PART_LBA);
    put32(secbuf, 0x1CA, FAT_SECTORS);
    put16(secbuf, 510, 0xAA55);
    return ata_write_sectors(0, 1, secbuf);
}

static int write_stage2(void) {
    u64 len = (u64)(_binary_stage2_bin_end - _binary_stage2_bin_start);
    if (len != 63u * 512u) return -1;
    for (u32 s = 0; s < 63; s++) {
        if (ata_write_sectors(1 + s, 1,
                &_binary_stage2_bin_start[s * 512u]) != 0)
            return -1;
    }
    return 0;
}

static int write_hbo(const u8 *hdr, u32 ksize) {
    u32 total = 36u + ksize;
    u32 nsec = (total + 511u) / 512u;
    return stream_write(HBO_LBA, hdr, 0, nsec);
}

/* Fresh FAT32 (~64MB) mirroring mkfs.vfat -F32 geometry. */
static int write_fat32(void) {
    u32 i, s;
    /* boot sector */
    zsec();
    secbuf[0] = 0xEB; secbuf[1] = 0x58; secbuf[2] = 0x90;
    const char *oem = "mkfs.fat";
    for (i = 0; i < 8; i++) secbuf[3 + i] = (u8)oem[i];
    put16(secbuf, 11, 512);
    secbuf[13] = 1;
    put16(secbuf, 14, 32);
    secbuf[16] = 2;
    put16(secbuf, 17, 0);
    put16(secbuf, 19, 0);
    secbuf[21] = 0xF8;
    put16(secbuf, 22, 0);
    put16(secbuf, 24, 32);
    put16(secbuf, 26, 8);
    put32(secbuf, 28, 0);
    put32(secbuf, 32, FAT_SECTORS);
    put32(secbuf, 36, 1004);
    put16(secbuf, 40, 0);
    put16(secbuf, 42, 0);
    put32(secbuf, 44, 2);
    put16(secbuf, 48, 1);
    put16(secbuf, 50, 6);
    secbuf[64] = 0x80;
    secbuf[66] = 0x29;
    put32(secbuf, 67, 0x48494C41);
    const char *lbl = "HILALOS    ";
    for (i = 0; i < 11; i++) secbuf[71 + i] = (u8)lbl[i];
    const char *fst = "FAT32   ";
    for (i = 0; i < 8; i++) secbuf[82 + i] = (u8)fst[i];
    put16(secbuf, 510, 0xAA55);
    if (ata_write_sectors(PART_LBA, 1, secbuf) != 0) return -1;
    /* FSInfo @+1 */
    zsec();
    put32(secbuf, 0, 0x41615252);
    put32(secbuf, 484, 0x61417272);
    put32(secbuf, 488, 128391);
    put32(secbuf, 492, 3);
    put16(secbuf, 510, 0xAA55);
    if (ata_write_sectors(PART_LBA + 1, 1, secbuf) != 0) return -1;
    /* backup boot @+6 */
    zsec();
    secbuf[0] = 0xEB; secbuf[1] = 0x58; secbuf[2] = 0x90;
    for (i = 0; i < 8; i++) secbuf[3 + i] = (u8)oem[i];
    put16(secbuf, 11, 512);
    secbuf[13] = 1;
    put16(secbuf, 14, 32);
    secbuf[16] = 2;
    secbuf[21] = 0xF8;
    put16(secbuf, 24, 32);
    put16(secbuf, 26, 8);
    put32(secbuf, 32, FAT_SECTORS);
    put32(secbuf, 36, 1004);
    put32(secbuf, 44, 2);
    put16(secbuf, 48, 1);
    put16(secbuf, 50, 6);
    secbuf[64] = 0x80;
    secbuf[66] = 0x29;
    put32(secbuf, 67, 0x48494C41);
    for (i = 0; i < 11; i++) secbuf[71 + i] = (u8)lbl[i];
    for (i = 0; i < 8; i++) secbuf[82 + i] = (u8)fst[i];
    put16(secbuf, 510, 0xAA55);
    if (ata_write_sectors(PART_LBA + 6, 1, secbuf) != 0) return -1;
    /* FATs: [0]=media, [1]=EOC, [2]=EOC(root), rest zero */
    for (u32 copy = 0; copy < 2; copy++) {
        for (s = 0; s < 1004; s++) {
            zsec();
            if (s == 0) {
                put32(secbuf, 0, 0x0FFFFFF8);
                put32(secbuf, 4, 0x0FFFFFFF);
                put32(secbuf, 8, 0x0FFFFFFF);
            }
            if (ata_write_sectors(PART_LBA + 32 + copy * 1004u + s, 1,
                                  secbuf) != 0)
                return -1;
        }
    }
    /* root dir cluster (sector 2040): empty */
    zsec();
    if (ata_write_sectors(PART_LBA + 2040, 1, secbuf) != 0) return -1;
    return 0;
}

/* Verify: re-read HBO header + checksum from disk. */
static int verify_hbo(u32 ksize, u32 expect_ck) {
    u8 hdr[36];
    /* read first sector of HBO region */
    {
        u8 tmp[512];
        if (ata_read_sectors(HBO_LBA, 1, tmp) != 0) { ser_puts("verify: read1 fail\n"); return -1; }
        for (int i = 0; i < 36; i++) hdr[i] = tmp[i];
    }
    if (hdr[0] != 'H' || hdr[1] != 'B' || hdr[2] != 'O' || hdr[3] != 1) { ser_puts("verify: bad magic "); ser_hex(hdr[0]); ser_puts(" "); ser_hex(hdr[1]); ser_puts(" "); ser_hex(hdr[2]); ser_puts(" "); ser_hex(hdr[3]); ser_putc(10); return -1; }
    if (get32(hdr, 16) != ksize) { ser_puts("verify: ksize mismatch disk="); ser_hex(get32(hdr,16)); ser_puts(" expect="); ser_hex(ksize); ser_putc(10); return -1; }
    if (get32(hdr, 24) != expect_ck) { ser_puts("verify: ck hdr mismatch disk="); ser_hex(get32(hdr,24)); ser_puts(" expect="); ser_hex(expect_ck); ser_putc(10); return -1; }
    /* full payload checksum */
    u32 total = 36u + ksize;
    u32 nsec = (total + 511u) / 512u;
    u32 calc = 0;
    {
        u8 tmp[512];
        u32 got = 0;
        for (u32 s = 0; s < nsec; s++) {
            if (ata_read_sectors(HBO_LBA + s, 1, tmp) != 0) { ser_puts("verify: read fail s="); ser_dec(s); ser_putc(10); return -1; }
            for (int i = 0; i < 512; i += 4) {
                u32 foff = s * 512u + i;
                if (foff < 36) continue;
                if (foff + 4 > total) break;
                calc ^= get32(tmp, i);
            }
            got += 512;
            (void)got;
        }
    }
    if (calc != expect_ck) { ser_puts("verify: payload ck mismatch calc="); ser_hex(calc); ser_puts(" expect="); ser_hex(expect_ck); ser_putc(10); return -1; }
    return 0;
}

/* Write MBR (stage1) + stage2 only. Leaves HBO + FAT32 untouched. */
int install_boot(void) {
    static u8 vrf[512];
    ser_puts("installboot: MBR...");
    if (write_mbr() != 0) { ser_puts("FAIL\n"); return -1; }
    if (ata_read_sectors(0, 1, vrf) != 0) { ser_puts("verify read fail\n"); return -1; }
    if (vrf[510] != 0x55 || vrf[511] != 0xAA) { ser_puts("verify sig fail\n"); return -1; }
    {
        u64 s1len = (u64)(_binary_stage1_bin_end - _binary_stage1_bin_start);
        u32 n = (u32)s1len;
        if (n > 446) n = 446;
        for (u32 i = 0; i < n; i++) {
            if (vrf[i] != (u8)_binary_stage1_bin_start[i]) {
                ser_puts("verify mbr mismatch\n");
                return -1;
            }
        }
    }
    ser_puts("ok\nstage2...");
    if (write_stage2() != 0) { ser_puts("FAIL\n"); return -1; }
    if (ata_read_sectors(1, 1, vrf) != 0) { ser_puts("verify read fail\n"); return -1; }
    for (u32 i = 0; i < 512; i++) {
        if (vrf[i] != _binary_stage2_bin_start[i]) {
            ser_puts("verify s2 mismatch\n");
            return -1;
        }
    }
    ser_puts("ok\n");
    return 0;
}

/* Is the on-disk FAT32 boot sector sane? (BPB guards mirror
 * fat32 init_bpb: 512 bps, nonzero spc, FAT32 signature.) */
static int fat32_valid(void) {
    static u8 sec[512];
    const char *sig = "FAT32   ";
    if (ata_read_sectors(PART_LBA, 1, sec) != 0) return 0;
    if (sec[510] != 0x55 || sec[511] != 0xAA) return 0;
    if (sec[11] != 0 || sec[12] != 2) return 0;
    if (sec[13] == 0) return 0;
    for (int i = 0; i < 8; i++)
        if (sec[82 + i] != (u8)sig[i]) return 0;
    return 1;
}

/* Is there a valid HFS superblock at the HFS region? */
static int hfs_valid(void) {
    static u8 sec[512];
    u32 magic;
    if (ata_read_sectors(HFS_BASE_LBA + HFS_SECTORS_PER_BLOCK, 1, sec) != 0)
        return 0;
    magic = (u32)sec[0] | ((u32)sec[1] << 8) | ((u32)sec[2] << 16) |
            ((u32)sec[3] << 24);
    return magic == HFS_MAGIC;
}

/* Record the just-written kernel slot identity (HBO header
 * ksize + payload checksum, as stored on disk) into spare bytes
 * of the boot-counter sector (offset 8..19; byte 0 stays the
 * stage1 boot counter).  heal_needed() uses it to recognise an
 * already-installed disk without comparing against mutable RAM. */
int install_stamp(void) {
    static u8 sec[512];
    static u8 bc[512];
    u32 ksize, cks;
    if (ata_read_sectors(HBO_LBA, 1, sec) != 0) return -1;
    if (sec[0] != 'H' || sec[1] != 'B' || sec[2] != 'O' || sec[3] != 1) return -1;
    ksize = get32(sec, 16);
    cks = get32(sec, 24);
    if (ksize == 0) return -1;
    if (ata_read_sectors(BC_LBA, 1, bc) != 0) return -1;
    bc[8] = 'H'; bc[9] = 'I'; bc[10] = 'N'; bc[11] = 'S';
    put32(bc, 12, ksize);
    put32(bc, 16, cks);
    put32(bc, 20, 0);
    put32(bc, 24, 0);
    return ata_write_sectors(BC_LBA, 1, bc) == 0 ? 0 : -1;
}

/* Read-only check used at boot: does the disk already match the
 * running image bit-for-bit where it matters (MBR code, all of
 * stage2, kernel slot checksum)?  0 = installed, skip HEAL
 * writes; 1 = (re)install needed.  Disk state is the stamp —
 * no extra on-disk metadata to keep in sync. */
int heal_needed(void) {
    u8 hdr[36];
    u32 ksize = hbo_build(hdr);
    static u8 vrf[512];
    u32 cks;
    if (ksize == 0) return 1;
    cks = get32(hdr, 24);
    if (ata_read_sectors(0, 1, vrf) != 0) return 1;
    if (vrf[510] != 0x55 || vrf[511] != 0xAA) return 1;
    {
        u64 s1len = (u64)(_binary_stage1_bin_end - _binary_stage1_bin_start);
        u32 n = (u32)s1len;
        if (n > 446) n = 446;
        for (u32 i = 0; i < n; i++)
            if (vrf[i] != (u8)_binary_stage1_bin_start[i]) return 1;
    }
    {
        u64 len = (u64)(_binary_stage2_bin_end - _binary_stage2_bin_start);
        if (len != 63u * 512u) return 1;
        for (u32 s = 0; s < 63; s++) {
            if (ata_read_sectors(1 + s, 1, vrf) != 0) return 1;
            for (int i = 0; i < 512; i++)
                if (vrf[i] != _binary_stage2_bin_start[s * 512u + i]) return 1;
        }
    }
    /* Kernel slot identity comes from the on-disk stamp: the
     * HBO payload checksum in RAM mutates between boots (.data),
     * so it can never serve as cross-boot identity.  The stamp
     * (recorded by install_stamp after a successful write)
     * holds the slot header's ksize+cksum as written; here we
     * recompute the payload XOR from disk and compare. */
    {
        static u8 bsec[512];
        u32 sks, sck;
        unsigned char tmp[512];
        if (ata_read_sectors(BC_LBA, 1, bsec) != 0) return 1;
        if (bsec[8] != 'H' || bsec[9] != 'I' || bsec[10] != 'N' || bsec[11] != 'S')
            return 1;
        sks = get32(bsec, 12);
        sck = get32(bsec, 16);
        if (sks == 0 || sks != ksize) return 1;
        if (ata_read_sectors(HBO_LBA, 1, tmp) != 0) return 1;
        if (tmp[0] != 'H' || tmp[1] != 'B' || tmp[2] != 'O' || tmp[3] != 1) return 1;
        if (get32(tmp, 16) != sks || get32(tmp, 24) != sck) return 1;
        {
            u32 total = 36u + sks;
            u32 nsec = (total + 511u) / 512u;
            u32 calc = 0;
            for (u32 sn = 0; sn < nsec; sn++) {
                u32 foff_base = sn * 512u;
                if (ata_read_sectors(HBO_LBA + sn, 1, tmp) != 0) return 1;
                for (int i = 0; i < 512; i += 4) {
                    u32 foff = foff_base + i;
                    if (foff < 36) continue;
                    if (foff + 4 > total) break;
                    calc ^= get32(tmp, i);
                }
            }
            if (calc != sck) return 1;
        }
    }
    (void)cks;
    return 0;
}

int install_write(void) {
    u8 hdr[36];
    u32 ksize = hbo_build(hdr);
    if (ksize == 0) {
        ser_puts("install: bad image layout\n");
        return -1;
    }
    u32 cks = get32(hdr, 24);
    ser_puts("install: kernel ");
    ser_dec(ksize);
    ser_puts(" bytes, bss ");
    ser_dec(get32(hdr, 20));
    ser_puts(" bytes\n");

    ser_puts("install: MBR...");
    if (write_mbr() != 0) {
        ser_puts("FAIL\n");
        return -1;
    }
    ser_puts("ok\ninstall: stage2...");
    if (write_stage2() != 0) {
        ser_puts("FAIL\n");
        return -1;
    }
    ser_puts("ok\ninstall: kernel...");
    if (write_hbo(hdr, ksize) != 0) {
        ser_puts("FAIL\n");
        return -1;
    }
    ser_puts("ok\ninstall: verify kernel...");
    if (verify_hbo(ksize, cks) != 0) {
        ser_puts("FAIL (aborting before filesystems)\n");
        return -1;
    }
    ser_puts("ok\ninstall: FAT32...");
    if (fat32_valid()) {
        ser_puts("ok (kept)\n");
    } else {
        if (write_fat32() != 0) {
            ser_puts("FAIL\n");
            return -1;
        }
        /* kernel FAT cache still holds the invalid boot-time BPB:
         * re-init so this session sees the fresh volume */
        if (fat32_init() != 0) {
            ser_puts("FAIL (remount)\n");
            return -1;
        }
        ser_puts("formatted\n");
    }
    ser_puts("install: HFS...");
    if (hfs_valid()) {
        ser_puts("ok (kept)\n");
    } else {
        if (hfs_format() != 0) {
            ser_puts("FAIL\n");
            return -1;
        }
        ser_puts("formatted\n");
    }
    if (install_stamp() != 0) {
        ser_puts("install: stamp FAIL\n");
        return -1;
    }
    bootcount_reset();
    ser_puts("install: done. Reboot to boot from disk.\n");
    return 0;
}

/* Boot counter (LBA 639 byte 0): stage1 boots backup slot if >= 3.
 * Increment after drivers work; reset once shell is reached. */
static int bc_rw(u8 *val, int write) {
    static u8 sec[512];
    if (ata_read_sectors(BC_LBA, 1, sec) != 0) return -1;
    if (write) {
        sec[0] = *val;
        if (ata_write_sectors(BC_LBA, 1, sec) != 0) return -1;
    } else {
        *val = sec[0];
    }
    return 0;
}

void bootcount_inc(void) {
    u8 v = 0;
    if (bc_rw(&v, 0) != 0) return;
    if (v < 255) v++;
    bc_rw(&v, 1);
}

void bootcount_reset(void) {
    u8 v = 0;
    bc_rw(&v, 1);
}

u32 bootcount_get(void) {
    u8 v = 0xFF;
    if (bc_rw(&v, 0) != 0) return 0xFFFFFFFF;
    return v;
}

/* Fetch HBO via TFTP to RAM, validate, backup primary slot, write+verify. */
/* Byte f of the HBO file image under construction. */
static u8 hbk_byte(const u8 *hdr, const u8 *lhdr, const u8 *payload,
                   int from_ram, u32 f) {
    if (from_ram)
        return (f < 36) ? lhdr[f] : payload[f - 36];
    return hdr[f];
}

static int hddkernel_commit(const u8 *hdr, const u8 *lhdr, const u8 *payload,
                            int from_ram, u32 ksize) {
    if (ksize == 0 || 36u + ksize > HBO_SLOT_SECTORS * 512u) return -1;
    u32 nsec = (36u + ksize + 511u) / 512u;
    static u8 sec[512];
    ser_puts("writ new...");
    for (u32 s = 0; s < nsec; s++) {
        for (u32 i = 0; i < 512; i++) {
            u32 f = s * 512u + i;
            sec[i] = (f < 36u + ksize) ? hbk_byte(hdr, lhdr, payload, from_ram, f) : 0;
        }
        if (ata_write_sectors(HBO_LBA + s, 1, sec) != 0) {
            ser_puts("write fail\n");
            return -1;
        }
    }
    ser_puts("ok\nverify...");
    for (u32 s = 0; s < nsec; s++) {
        if (ata_read_sectors(HBO_LBA + s, 1, sec) != 0) {
            ser_puts("verify read fail\n");
            return -1;
        }
        for (u32 i = 0; i < 512; i++) {
            u32 f = s * 512u + i;
            u8 want = (f < 36u + ksize) ? hbk_byte(hdr, lhdr, payload, from_ram, f) : 0;
            if (sec[i] != want) {
                ser_puts("verify mismatch\n");
                return -1;
            }
        }
    }
    ser_puts("ok\n");
    {
        u8 z = 0;
        bc_rw(&z, 1);
    }
    return 0;
}

int hddkernel_write(u32 server_ip, const char *filename) {
    extern int tftp_get(u32 server_ip, const char *filename, u8 *buf, u32 buf_size);
    u32 maxsz = HBO_SLOT_SECTORS * 512u;
    u64 npg = (maxsz + 4095) / 4096;
    u64 phys = pmm_alloc_n(npg);
    if (!phys) { ser_puts("hddkernel: no memory\n"); return -1; }
    u8 *stage = (u8 *)(unsigned long long)phys;
    int sz = tftp_get(server_ip, filename, stage, maxsz);
    int r = -1;
    if (sz > 36) {
        if (stage[0] != 'H' || stage[1] != 'B' || stage[2] != 'O' || stage[3] != 1) {
            ser_puts("hddkernel: bad magic\n");
        } else {
            u32 ksize = (u32)stage[16] | ((u32)stage[17] << 8) |
                        ((u32)stage[18] << 16) | ((u32)stage[19] << 24);
            if (ksize == 0 || 36u + ksize > maxsz) {
                ser_puts("hddkernel: bad size\n");
            } else {
                r = hddkernel_commit(stage, 0, 0, 0, ksize);
            }
        }
    } else {
        ser_puts("hddkernel: tftp failed\n");
    }
    pmm_free_n(phys, npg);
    return r;
}

int hddkernel_local(void) {
    u8 hdr[36];
    u32 ksize = hbo_build(hdr);
    if (ksize == 0) { ser_puts("hddkernel: build failed\n"); return -1; }
    ser_puts("hddkernel: local build ");
    ser_dec(ksize);
    ser_puts(" bytes\n");
    return hddkernel_commit(0, hdr,
        (const u8 *)(unsigned long long)KERNEL_BASE, 1, ksize);
}

/* Returns 0: proceed normal boot (already installed or no disk).
 * Returns 1: fresh install done, halt (reboot to use HDD). */
int autoinstall_run(void) {
    static u8 sec[512];
    if (ata_read_sectors(BC_LBA, 1, sec) != 0)
        return 0; /* no disk: normal boot */
    if (sec[1] == 0xA5)
        return 0; /* already installed: normal boot */
    ser_puts("\n== HDD installer ==\n");
    if (install_boot() != 0) { ser_puts("INSTALL FAIL (boot)\n"); return 1; }
    if (hddkernel_local() != 0) { ser_puts("INSTALL FAIL (kernel)\n"); return 1; }
    if (ata_read_sectors(BC_LBA, 1, sec) != 0) { ser_puts("INSTALL FAIL (marker)\n"); return 1; }
    sec[1] = 0xA5;
    if (ata_write_sectors(BC_LBA, 1, sec) != 0) { ser_puts("INSTALL FAIL (marker)\n"); return 1; }
    ser_puts("INSTALL OK - reboot to HDD\n");
    return 1;
}

#define NETBOOT_CNT_LBA (HBO_LBA + HBO_SLOT_SECTORS - 1)
#define NETBOOT_CNT_MAGIC 0x48424E43u

u32 hdd_netboot_count_get(void) {
    static u8 sec[512];
    if (ata_read_sectors(NETBOOT_CNT_LBA, 1, sec) != 0) return 0;
    u32 m = (u32)sec[0] | ((u32)sec[1] << 8) | ((u32)sec[2] << 16) | ((u32)sec[3] << 24);
    if (m != NETBOOT_CNT_MAGIC) return 0;
    return (u32)sec[4] | ((u32)sec[5] << 8) | ((u32)sec[6] << 16) | ((u32)sec[7] << 24);
}

void hdd_netboot_count_set(u32 n) {
    static u8 sec[512];
    for (int i = 0; i < 512; i++) sec[i] = 0;
    sec[0] = NETBOOT_CNT_MAGIC & 0xFF; sec[1] = (NETBOOT_CNT_MAGIC >> 8) & 0xFF;
    sec[2] = (NETBOOT_CNT_MAGIC >> 16) & 0xFF; sec[3] = (NETBOOT_CNT_MAGIC >> 24) & 0xFF;
    sec[4] = n & 0xFF; sec[5] = (n >> 8) & 0xFF; sec[6] = (n >> 16) & 0xFF; sec[7] = (n >> 24) & 0xFF;
    (void)ata_write_sectors(NETBOOT_CNT_LBA, 1, sec);
}
