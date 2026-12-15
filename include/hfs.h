#ifndef HFS_H
#define HFS_H

#include "hilalos.h"

/* Hilal File System (HFS) v1 - on-disk structures (see PLAN.md).
 * 4 KiB logical blocks. Layout: [boot][super][journal][inode bitmap]
 * [block bitmap][inode table][data]. Root inode is 2. */

#define HFS_MAGIC      0x48465331u   /* "HFS1" */
#define HFS_VERSION    1u
#define HFS_BLOCK_SIZE 4096u
#define HFS_SECTORS_PER_BLOCK (HFS_BLOCK_SIZE / 512u)
#define HFS_MAX_EXTENTS 4u
#define HFS_INODE_SIZE 162u
#define HFS_DIRENT_SIZE 32u
#define HFS_NAME_MAX   16u

#define HFS_BASE_LBA   1048576u      /* MVP test offset on HDD (LBA), clear of FAT32 (640..131072) */

#define HFS_S_IFREG    0x8000u
#define HFS_S_IFDIR    0x4000u
#define HFS_MODE_MASK  0xF000u

#define HFS_FEAT_JOURNAL  (1u << 0)
#define HFS_FEAT_CRC32C   (1u << 1)
#define HFS_FEAT_EXTENTS  (1u << 2)
#define HFS_FEAT_HTREE    (1u << 3)
#define HFS_FEAT_COW      (1u << 4)

typedef struct __attribute__((packed)) {
    u32 magic;
    u32 version;
    u32 block_size;
    u32 inode_size;
    u64 total_blocks;
    u64 free_blocks;
    u64 total_inodes;
    u64 free_inodes;
    u64 root_inode;
    u64 journal_start;
    u64 journal_blocks;
    u64 inode_bitmap_start;
    u64 inode_bitmap_blocks;
    u64 block_bitmap_start;
    u64 block_bitmap_blocks;
    u64 inode_table_start;
    u64 inode_table_blocks;
    u64 data_start;
    u32 features;
    u32 mount_count;
    u64 generation;
    u32 checksum;
} hfs_superblock_t;

typedef struct __attribute__((packed)) {
    u64 logical_block;
    u64 physical_block;
    u64 length;
} hfs_extent_t;

typedef struct __attribute__((packed)) {
    u16 mode;
    u16 links_count;
    u32 uid;
    u32 gid;
    u64 size;
    u64 atime;
    u64 mtime;
    u64 ctime;
    u32 flags;
    u64 blocks_allocated;
    u16 extent_count;
    hfs_extent_t extents[HFS_MAX_EXTENTS];
    u64 indirect_block;
} hfs_inode_t;

typedef struct __attribute__((packed)) {
    u64 inode;
    u32 name_len;
    u32 type; /* 1=file, 2=dir */
    char name[HFS_NAME_MAX];
} hfs_dirent_t;

_Static_assert(sizeof(hfs_superblock_t) == 148, "superblock size");
_Static_assert(sizeof(hfs_inode_t) == HFS_INODE_SIZE, "inode size");
_Static_assert(sizeof(hfs_extent_t) == 24, "extent size");
_Static_assert(sizeof(hfs_dirent_t) == HFS_DIRENT_SIZE, "dirent size");

int hfs_mount(u32 base_lba);
int hfs_format(void);
int hfs_info(void);
int hfs_ls_root(void);
const hfs_superblock_t *hfs_sb(void);
u32 hfs_file_size(const char *name);
int hfs_read_file(const char *name, u8 *buf, u32 offset, u32 size);
int hfs_mkfile(const char *name, const char *data, u32 len);
int hfs_cat(const char *name);
int hfs_stat(const char *name, u32 *mode, u32 *uid, u32 *gid);
int hfs_chmod(const char *name, u32 mode);
int hfs_chown(const char *name, u32 uid, u32 gid);
int hfs_unlink(const char *name);
int hfs_write_file(const char *name, const u8 *data, u32 len);
int hfs_write_file_mode(const char *path, const u8 *data, u32 len,
                        u32 mode, u32 uid, u32 gid);
int hfs_create_file(const char *path, const u8 *data, u32 len,
                    u32 mode, u32 uid, u32 gid);
int hfs_create_empty(const char *path, u32 mode, u32 uid, u32 gid);
int hfs_mkdir(const char *path, u32 mode, u32 uid, u32 gid);
int hfs_rmdir(const char *path);
int hfs_rename(const char *oldpath, const char *newpath);

/* Iterate a directory by path ("" or "/" = root).  The callback
 * receives a NUL-terminated name (at most HFS_NAME_MAX) and the inode
 * metadata. */
typedef void (*hfs_dir_cb_t)(const char *name, u32 type, u64 size,
                             u32 mode, void *ctx);
int hfs_readdir(const char *path, hfs_dir_cb_t cb, void *ctx);

#endif
