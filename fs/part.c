#include "part.h"
#include "ata.h"
#include "io.h"

#define ESP_GUID "\x28\x73\x2a\xc1\x1f\xf8\xd2\x11\xba\x4b\x00\xa0\xc9\x3e\xc9\x3b"

part_table_t g_partitions;

int part_init(void) {
    g_partitions.count = 0;
    u8 mbr[512];

    if (ata_read_sectors(0, 1, mbr)) return -1;
    if (mbr[0x1FE] != 0x55 || mbr[0x1FF] != 0xAA) return -1;

    u8 ptype = mbr[0x1C2];

    // Try GPT if first entry is protective (0xEE) or empty (0x00)
    if (ptype == 0xEE || ptype == 0x00) {
        u8 gpt_hdr[512];
        if (ata_read_sectors(1, 1, gpt_hdr) == 0) {
            if (*(u64*)gpt_hdr == 0x5452415020494645ULL) {
                u32 part_start_lba = *(u32*)(gpt_hdr + 0x48);
                u32 num_parts = *(u32*)(gpt_hdr + 0x50);
                u32 entry_size = *(u32*)(gpt_hdr + 0x54);
                if (entry_size == 0) entry_size = 128;
                if (num_parts > 128) num_parts = 128;

                for (u32 i = 0; i < num_parts && g_partitions.count < PART_MAX; i++) {
                    u32 abs_lba = part_start_lba + (i * entry_size) / 512;
                    u32 abs_off = (i * entry_size) % 512;
                    u8 pe[512];
                    if (ata_read_sectors(abs_lba, 1, pe)) break;

                    u8 *e = pe + abs_off;
                    // Check if partition type GUID is non-zero
                    int zero = 1;
                    for (int j = 0; j < 16; j++) {
                        if (e[j]) { zero = 0; break; }
                    }
                    if (zero) continue;

                    part_entry_t *p = &g_partitions.entries[g_partitions.count];
                    for (int j = 0; j < 16; j++)
                        p->guid[j] = e[j];
                    p->lba_start = *(u32*)(e + 32);
                    p->lba_count = *(u32*)(e + 40);
                    p->type = 0xEE;
                    p->valid = 1;
                    g_partitions.count++;
                }
                return 0;
            }
        }
    }

    // MBR: scan all 4 entries
    for (int i = 0; i < 4 && g_partitions.count < PART_MAX; i++) {
        u32 off = 0x1BE + i * 16;
        u8 type = mbr[off + 4];
        if (type == 0x00) continue;

        part_entry_t *p = &g_partitions.entries[g_partitions.count];
        p->type = type;
        p->lba_start = *(u32*)(mbr + off + 8);
        p->lba_count = *(u32*)(mbr + off + 12);
        p->valid = 1;
        g_partitions.count++;
    }
    return 0;
}

int part_find_by_type(u8 mbr_type) {
    for (u32 i = 0; i < g_partitions.count; i++) {
        if (g_partitions.entries[i].type == mbr_type && g_partitions.entries[i].valid)
            return (int)i;
    }
    return -1;
}

int part_find_by_guid(const u8 *guid) {
    for (u32 i = 0; i < g_partitions.count; i++) {
        if (!g_partitions.entries[i].valid) continue;
        int match = 1;
        for (int j = 0; j < 16; j++) {
            if (g_partitions.entries[i].guid[j] != guid[j]) { match = 0; break; }
        }
        if (match) return (int)i;
    }
    return -1;
}
