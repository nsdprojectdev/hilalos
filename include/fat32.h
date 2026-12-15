#ifndef FAT32_H
#define FAT32_H

#include "hilalos.h"

#define FAT32_MAX_FILES 256
#define FAT32_NAME_LEN  64

typedef struct {
    char name[FAT32_NAME_LEN];
    u32  size;
    u32  first_cluster;
    u8   is_dir;
} fat32_file_t;

typedef struct {
    u32  count;
    fat32_file_t files[FAT32_MAX_FILES];
} fat32_fs_t;

extern fat32_fs_t fat32_fs;

int  fat32_init(void);
int  fat32_read_file(const char *name, u8 *buf, u32 offset, u32 size);
u32  fat32_file_size(const char *name);
int  fat32_exists(const char *name);
int  fat32_create(const char *name, u8 is_dir);
int  fat32_delete(const char *name);
int  fat32_write_file_data(const char *name, const u8 *buf, u32 offset, u32 size);
int  fat32_truncate(const char *name, u32 len);
int  fat32_rename(const char *oldname, const char *newname);

#endif