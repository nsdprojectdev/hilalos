// HilalOS Legacy BIOS Kernel Loader
// Runs in long mode, loads kernel.hbo from ESP (FAT32/GPT)
// Linked at 0x10000 alongside stage2.asm

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

#define COM1 0x3F8

// Exported from stage2.asm
extern u64 _kernel_entry;

// Serial debug output
static void s_putc(char c) {
    while (!(*(volatile u16*)(COM1 + 5) & 0x20));
    *(volatile u8*)COM1 = c;
    if (c == '\n') s_putc('\r');
}
static void s_puts(const char *s) { while (*s) s_putc(*s++); }
static void s_hex(u64 v) {
    const char *h = "0123456789ABCDEF";
    for (int i = 15; i >= 0; i--) s_putc(h[(v >> (i*4)) & 0xF]);
}

// ATA PIO (primary bus)
#define ATA_DATA     0x1F0
#define ATA_ERR      0x1F1
#define ATA_SECTORS  0x1F2
#define ATA_LBA_LO   0x1F3
#define ATA_LBA_MI   0x1F4
#define ATA_LBA_HI   0x1F5
#define ATA_DRV      0x1F6
#define ATA_CMD      0x1F7
#define ATA_STATUS   0x1F7

static int ata_read_sectors(u32 lba, int count, void *buf) {
    u16 *dst = (u16*)buf;
    int tries = 0;
    while (tries < 10000) {
        u8 st = *(volatile u8*)ATA_STATUS;
        if (!(st & 0x80)) break; // BSY clear
        tries++;
    }
    if (tries >= 10000) return -1;

    *(volatile u8*)ATA_DRV     = 0xE0 | ((lba >> 24) & 0x0F);
    *(volatile u8*)ATA_SECTORS = count;
    *(volatile u8*)ATA_LBA_LO  = lba & 0xFF;
    *(volatile u8*)ATA_LBA_MI  = (lba >> 8) & 0xFF;
    *(volatile u8*)ATA_LBA_HI  = (lba >> 16) & 0xFF;
    *(volatile u8*)ATA_CMD     = 0x20; // READ SECTORS

    do {
        tries = 0;
        while (tries < 100000) {
            u8 st = *(volatile u8*)ATA_STATUS;
            if (!(st & 0x80)) break;
            tries++;
        }
        if (tries >= 100000) return -1;
        if (*(volatile u8*)ATA_STATUS & 0x01) return -1; // ERR
    } while (!(*(volatile u8*)ATA_STATUS & 0x08)); // DRQ

    for (int i = 0; i < 256; i++)
        dst[i] = *(volatile u16*)ATA_DATA;

    return 0;
}

// GPT structures
typedef struct {
    u64 signature;
    u32 revision;
    u32 header_size;
    u32 crc32;
    u32 reserved1;
    u64 my_lba;
    u64 alternate_lba;
    u64 first_usable_lba;
    u64 last_usable_lba;
    u8  guid[16];
    u32 partition_entry_lba;
    u32 num_partitions;
    u32 entry_size;
    u32 crc32_partitions;
} __attribute__((packed)) gpt_header_t;

typedef struct {
    u8  type_guid[16];
    u8  unique_guid[16];
    u64 first_lba;
    u64 last_lba;
    u64 attr;
    u8  name[72];
} __attribute__((packed)) gpt_entry_t;

// FAT32 structures
typedef struct {
    u8  jmp[3];
    u8  oem[8];
    u16 bytes_per_sector;
    u8  sectors_per_cluster;
    u16 reserved_sectors;
    u8  fat_count;
    u16 root_entries;
    u16 total_sectors_16;
    u8  media;
    u16 fat_size_16;
    u16 sectors_per_track;
    u16 heads;
    u32 hidden;
    u32 total_sectors_32;
    u32 fat_size_32;
    u16 ext_flags;
    u16 fs_ver;
    u32 root_cluster;
    u16 fs_info;
    u16 backup_boot;
    u8  reserved[12];
    u8  drive;
    u8  nt_flags;
    u8  sig;
    u32 serial;
    u8  label[11];
    u8  type[8];
} __attribute__((packed)) bpb_t;

typedef struct {
    u8  name[11];
    u8  attr;
    u8  nt_res;
    u8  tenths;
    u16 create_time;
    u16 create_date;
    u16 access_date;
    u16 cluster_hi;
    u16 mod_time;
    u16 mod_date;
    u16 cluster_lo;
    u32 size;
} __attribute__((packed)) dir_t;

// HBO kernel payload header
typedef struct {
    u32 magic;
    u32 size;
    u32 entry_off;
    u32 bss_size;
    u32 checksum;
} hbo_hdr_t;

#define HBO_MAGIC 0x304F4248

static u32 part_lba = 0;
static u32 bps, spc, rsvd, fat_cnt, fat_size, root_cluster;

static u32 cluster_to_sector(u32 cluster) {
    u32 first_data = rsvd + fat_cnt * fat_size;
    return part_lba + first_data + (cluster - 2) * spc;
}

static int read_cluster(u32 cluster, u32 sector_in_cluster, void *buf) {
    return ata_read_sectors(cluster_to_sector(cluster) + sector_in_cluster, 1, buf);
}

static u32 next_cluster(u32 cluster) {
    u8 buf[512];
    u32 fat_off = cluster * 4;
    u32 fat_sector = rsvd + (fat_off / bps);
    if (ata_read_sectors(part_lba + fat_sector, 1, buf)) return 0x0FFFFFFF;
    u32 entry = *(u32*)(buf + (fat_off % bps));
    return entry & 0x0FFFFFFF;
}

static int find_file(const char *name, u32 *out_cluster, u32 *out_size) {
    u32 cluster = root_cluster;
    dir_t dir;

    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        for (u32 s = 0; s < spc; s++) {
            u8 buf[512];
            if (read_cluster(cluster, s, buf)) return -1;
            for (int i = 0; i < (int)(bps / sizeof(dir_t)); i++) {
                dir = *(dir_t*)(buf + i * sizeof(dir_t));
                if (dir.name[0] == 0) return -1; // end of dir
                if (dir.name[0] == 0xE5) continue; // deleted
                if (dir.attr & 0x08) continue; // volume label

                // Compare short name (uppercase)
                int match = 1;
                for (int j = 0; j < 11; j++) {
                    char c = dir.name[j];
                    if (c >= 'a' && c <= 'z') c -= 32;
                    if (c != name[j]) { match = 0; break; }
                    if (name[j] == 0) break;
                }
                if (match) {
                    *out_cluster = ((u32)dir.cluster_hi << 16) | dir.cluster_lo;
                    *out_size = dir.size;
                    return 0;
                }
            }
        }
        cluster = next_cluster(cluster);
    }
    return -1;
}

void bios_load_kernel(u8 boot_drive) {
    (void)boot_drive;
    u8 buf[512];
    s_puts("BIOS: loading kernel...\n");

    // Read protective MBR
    if (ata_read_sectors(0, 1, buf)) { s_puts("MBR read failed\n"); return; }
    if (buf[0x1FE] != 0x55 || buf[0x1FF] != 0xAA) { s_puts("Bad MBR sig\n"); return; }

    // Check for GPT at LBA 1
    if (ata_read_sectors(1, 1, buf)) { s_puts("GPT read failed\n"); return; }
    gpt_header_t *gpt = (gpt_header_t*)buf;
    if (gpt->signature != 0x5452415020494645ULL) { s_puts("No GPT\n"); return; }

    u32 pe_lba = gpt->partition_entry_lba;
    u32 num = gpt->num_partitions;
    u32 esz = gpt->entry_size;

    // Find ESP (FAT32) partition
    u8 esp_guid[16] = {0xC1,0x28,0x73,0x28,0xC7,0x12,0xD2,0x11,0x9B,0x41,0x00,0xC0,0x4F,0xA3,0x68,0x5E};
    int found = 0;
    for (u32 i = 0; i < num && i < 128; i++) {
        u32 entry_lba = pe_lba + (i * esz) / 512;
        u32 entry_off = (i * esz) % 512;
        if (entry_off == 0 || i == 0) {
            if (ata_read_sectors(entry_lba, 1, buf)) break;
        }
        gpt_entry_t *pe = (gpt_entry_t*)(buf + entry_off);
        int guid_match = 1;
        for (int j = 0; j < 16; j++) {
            if (pe->type_guid[j] != esp_guid[j]) { guid_match = 0; break; }
        }
        if (guid_match && pe->first_lba) {
            part_lba = (u32)pe->first_lba;
            found = 1;
            break;
        }
    }

    if (!found) { s_puts("No ESP\n"); return; }

    // Read FAT32 BPB
    if (ata_read_sectors(part_lba, 1, buf)) { s_puts("BPB read fail\n"); return; }
    bpb_t *bpb = (bpb_t*)buf;
    bps = bpb->bytes_per_sector;
    spc = bpb->sectors_per_cluster;
    rsvd = bpb->reserved_sectors;
    fat_cnt = bpb->fat_count;
    fat_size = bpb->fat_size_32;
    root_cluster = bpb->root_cluster;

    if (bps != 512) { s_puts("Bad BPS\n"); return; }

    // Find HILALOS.SYS
    u32 file_cluster, file_size;
    if (find_file("HILALOS SYS", &file_cluster, &file_size)) {
        s_puts("Kernel not found\n");
        return;
    }

    s_puts("BIOS: kernel found, size="); s_hex(file_size); s_putc('\n');

    // Read kernel into buffer at 0x100000 (1MB)
    u8 *load_addr = (u8*)0x100000;
    u32 remain = file_size;
    u32 cluster = file_cluster;
    u32 off = 0;

    while (cluster >= 2 && cluster < 0x0FFFFFF8 && remain > 0) {
        for (u32 s = 0; s < spc && remain > 0; s++) {
            u8 tmp[512];
            if (read_cluster(cluster, s, tmp)) break;
            if (off + 512 <= file_size) {
                for (int i = 0; i < 512; i++) load_addr[off + i] = tmp[i];
            } else {
                u32 left = file_size - off;
                for (u32 i = 0; i < left; i++) load_addr[off + i] = tmp[i];
            }
            off += 512;
            remain -= 512;
        }
        cluster = next_cluster(cluster);
    }

    // Parse HBO header
    hbo_hdr_t *hbo = (hbo_hdr_t*)load_addr;
    if (hbo->magic != HBO_MAGIC) { s_puts("Bad HBO\n"); return; }

    u32 kernel_size = hbo->size;
    u32 entry_off = hbo->entry_off;
    u32 bss_size = hbo->bss_size;

    s_puts("BIOS: kernel size="); s_hex(kernel_size);
    s_puts(" entry="); s_hex(entry_off);
    s_puts(" bss="); s_hex(bss_size); s_putc('\n');

    // Copy kernel to target address (entry_off is where kernel expects to be loaded)
    // The kernel is compiled at address 0x100000 (link.ld). The HBO data starts
    // right after the header (at load_addr + 36).
    u8 *src = load_addr + sizeof(hbo_hdr_t);
    u8 *dst = (u8*)0x100000; // kernel is linked at 0x100000

    for (u32 i = 0; i < kernel_size; i++) {
        dst[i] = src[i];
    }

    // Zero BSS
    if (bss_size) {
        u8 *bss_start = dst + kernel_size;
        for (u32 i = 0; i < bss_size; i++) {
            bss_start[i] = 0;
        }
    }

    // Set kernel entry point
    _kernel_entry = (u64)(dst + entry_off);

    s_puts("BIOS: jumping to kernel @ "); s_hex(_kernel_entry); s_putc('\n');
}
