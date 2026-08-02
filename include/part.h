#ifndef PART_H
#define PART_H

#include "hilalos.h"

#define PART_MAX 16

typedef struct {
    u8   type;       // MBR partition type (0 = unused/empty)
    u8   valid;      // 1 = entry is populated
    u32  lba_start;
    u32  lba_count;
    u8   guid[16];   // GPT partition type GUID
} part_entry_t;

typedef struct {
    u32  count;
    part_entry_t entries[PART_MAX];
} part_table_t;

extern part_table_t g_partitions;

int part_init(void);
int part_find_by_type(u8 mbr_type);
int part_find_by_guid(const u8 *guid);

#endif
