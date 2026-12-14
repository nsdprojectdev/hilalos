/* mkfs.hfs - format a Hilal File System (HFS) v1 image.
 * Usage: mkfs_hfs <image> <size_mb> [rootdir]
 * Layout (4 KiB blocks): [boot][super][journal 16][inode bitmap]
 * [block bitmap][inode table][data]. Root inode = 2.
 * If the image file already exists with >=1 block, block 0 (boot
 * block) is preserved. Optional rootdir is copied in recursively:
 * subdirectories become HFS directories (with "." and ".." entries),
 * names limited to 16 chars per component. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include "../include/hfs.h"

#define TOTAL_INODES 1024ULL
#define JOURNAL_BLOCKS 16ULL
#define MAX_DIR_BLOCKS 8
#define MAX_DEPTH 8

static void die(const char *m) { fprintf(stderr, "mkfs.hfs: %s\n", m); exit(1); }

static void bit_set(uint8_t *bm, uint64_t b) { bm[b >> 3] |= (uint8_t)(1u << (b & 7)); }

static uint32_t crc32c(const uint8_t *d, size_t n) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0x82F63B78u & (uint32_t)-(int32_t)(crc & 1u));
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint8_t *g_img, *g_ibm, *g_bbm, *g_itable;
static uint64_t g_total_blocks, g_next_block, g_next_ino;
static long g_entries;

typedef struct {
    uint64_t ino;
    uint64_t phys[MAX_DIR_BLOCKS];
    int nblocks;
    int entries;
} hdir_t;

static hfs_inode_t *ino_ptr(uint64_t ino) {
    return (hfs_inode_t *)(g_itable + ino * HFS_INODE_SIZE);
}

static void dir_add(hdir_t *d, const char *name, uint32_t nlen,
                    uint32_t type, uint64_t ino) {
    int slot = d->entries;
    int per = (int)(HFS_BLOCK_SIZE / HFS_DIRENT_SIZE);
    int blk = slot / per;
    if (blk >= d->nblocks) {
        if (d->nblocks >= MAX_DIR_BLOCKS) die("directory too big");
        uint64_t p = g_next_block++;
        if (p >= g_total_blocks) die("out of blocks");
        bit_set(g_bbm, p);
        d->phys[d->nblocks++] = p;
    }
    hfs_dirent_t *e = (hfs_dirent_t *)(g_img + d->phys[blk] * HFS_BLOCK_SIZE +
                                       (uint64_t)(slot % per) * HFS_DIRENT_SIZE);
    memset(e, 0, sizeof(*e));
    e->inode = ino;
    e->name_len = nlen;
    e->type = type;
    memcpy(e->name, name, nlen);
    d->entries++;
}

static void dir_finalize(hdir_t *d, uint16_t mode) {
    hfs_inode_t *ino = ino_ptr(d->ino);
    memset(ino, 0, sizeof(*ino));
    ino->mode = (uint16_t)(HFS_S_IFDIR | mode);
    ino->links_count = 2;
    ino->size = (uint64_t)d->nblocks * HFS_BLOCK_SIZE;
    ino->blocks_allocated = (uint64_t)d->nblocks;
    int ec = 0;
    for (int i = 0; i < d->nblocks; i++) {
        if (i == 0 || d->phys[i] != d->phys[i - 1] + 1) {
            if (ec >= (int)HFS_MAX_EXTENTS) die("directory extents overflow");
            ino->extents[ec].logical_block = (uint64_t)i;
            ino->extents[ec].physical_block = d->phys[i];
            ino->extents[ec].length = 1;
            ec++;
        } else {
            ino->extents[ec - 1].length++;
        }
    }
    ino->extent_count = (uint16_t)ec;
}

static void add_regular_file(const char *full, const char *name, hdir_t *parent) {
    struct stat st;
    if (stat(full, &st) != 0) return;
    size_t nlen = strlen(name);
    if (g_next_ino >= TOTAL_INODES) die("out of inodes");
    uint64_t ino_num = g_next_ino++;
    uint64_t fsize = (uint64_t)st.st_size;
    uint64_t nblocks = (fsize + 4087) / 4088; /* wrapped blocks (8B hdr each) */
    if (g_next_block + nblocks > g_total_blocks) die("out of blocks");

    hfs_inode_t *ino = ino_ptr(ino_num);
    memset(ino, 0, sizeof(*ino));
    ino->mode = (uint16_t)(HFS_S_IFREG | 0644);
    ino->links_count = 1;
    ino->size = fsize;
    ino->blocks_allocated = nblocks;
    if (nblocks > 0) {
        FILE *ff = fopen(full, "rb");
        if (!ff) die("cannot read input file");
        uint64_t done = 0;
        for (uint64_t wb = 0; wb < nblocks; wb++) {
            uint8_t *blk = g_img + (g_next_block + wb) * HFS_BLOCK_SIZE;
            uint32_t chunk = (fsize - done > 4088) ? 4088 : (uint32_t)(fsize - done);
            uint8_t *tmp = malloc(4088);
            if (!tmp) die("oom");
            if (fread(tmp, 1, chunk, ff) != chunk) die("short read");
            uint32_t crc = crc32c(tmp, chunk);
            memcpy(blk, &crc, 4);
            memcpy(blk + 4, &chunk, 4);
            memcpy(blk + 8, tmp, chunk);
            free(tmp);
            done += chunk;
        }
        fclose(ff);
        ino->extent_count = 1;
        ino->extents[0].logical_block = 0;
        ino->extents[0].physical_block = g_next_block;
        ino->extents[0].length = nblocks;
        for (uint64_t b = 0; b < nblocks; b++) bit_set(g_bbm, g_next_block + b);
        g_next_block += nblocks;
    }
    dir_add(parent, name, (uint32_t)nlen, 1, ino_num);
    bit_set(g_ibm, ino_num);
    g_entries++;
}

static void process_dir(const char *hostpath, hdir_t *d, int depth) {
    if (depth > MAX_DEPTH) die("tree too deep");
    DIR *dd = opendir(hostpath);
    if (!dd) die("cannot open directory");
    struct dirent *de;
    while ((de = readdir(dd)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char full[1024];
        snprintf(full, sizeof(full), "%s/%s", hostpath, de->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        size_t nlen = strlen(de->d_name);
        if (nlen == 0 || nlen > HFS_NAME_MAX) {
            fprintf(stderr, "mkfs.hfs: skip long name %s\n", de->d_name);
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            if (g_next_ino >= TOTAL_INODES) die("out of inodes");
            hdir_t child;
            memset(&child, 0, sizeof(child));
            child.ino = g_next_ino++;
            bit_set(g_ibm, child.ino);
            dir_add(&child, ".", 1, 2, child.ino);
            dir_add(&child, "..", 2, 2, d->ino);
            dir_add(d, de->d_name, (uint32_t)nlen, 2, child.ino);
            g_entries++;
            process_dir(full, &child, depth + 1);
            dir_finalize(&child, 0755);
        } else if (S_ISREG(st.st_mode)) {
            add_regular_file(full, de->d_name, d);
        } else {
            fprintf(stderr, "mkfs.hfs: skip non-regular %s\n", de->d_name);
        }
    }
    closedir(dd);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: mkfs_hfs <image> <size_mb> [rootdir]\n");
        return 1;
    }
    const char *path = argv[1];
    long size_mb = strtol(argv[2], NULL, 10);
    const char *rootdir = (argc > 3) ? argv[3] : NULL;
    if (size_mb < 1 || size_mb > 1048576) die("bad size");
    uint64_t total_blocks = (uint64_t)size_mb * 256ULL; /* 1 MiB = 256 blocks */
    uint64_t total_bytes = total_blocks * HFS_BLOCK_SIZE;

    /* Preserve existing block 0 (boot block) if present. */
    uint8_t boot_block[HFS_BLOCK_SIZE];
    int have_boot = 0;
    {
        FILE *f = fopen(path, "rb");
        if (f) {
            if (fseek(f, 0, SEEK_END) == 0 && ftell(f) >= (long)HFS_BLOCK_SIZE) {
                rewind(f);
                if (fread(boot_block, 1, HFS_BLOCK_SIZE, f) == HFS_BLOCK_SIZE) have_boot = 1;
            }
            fclose(f);
        }
    }

    /* Layout */
    uint64_t journal_start = 2;
    uint64_t inode_bitmap_start = journal_start + JOURNAL_BLOCKS;
    uint64_t inode_bitmap_blocks = 1;
    uint64_t block_bitmap_blocks = (total_blocks + 32767) / 32768;
    uint64_t block_bitmap_start = inode_bitmap_start + inode_bitmap_blocks;
    uint64_t inode_table_blocks = (TOTAL_INODES * HFS_INODE_SIZE + HFS_BLOCK_SIZE - 1) / HFS_BLOCK_SIZE;
    uint64_t inode_table_start = block_bitmap_start + block_bitmap_blocks;
    uint64_t data_start = inode_table_start + inode_table_blocks;
    if (data_start >= total_blocks) die("image too small for layout");

    uint8_t *img = calloc(1, (size_t)total_bytes);
    if (!img) die("out of memory");
    g_img = img;
    g_ibm = img + inode_bitmap_start * HFS_BLOCK_SIZE;
    g_bbm = img + block_bitmap_start * HFS_BLOCK_SIZE;
    uint8_t *ibm = g_ibm;
    uint8_t *bbm = g_bbm;
    g_itable = img + inode_table_start * HFS_BLOCK_SIZE;
    g_total_blocks = total_blocks;
    g_next_block = data_start + 1; /* block after root dir block */
    g_next_ino = 3;
    g_entries = 0;

    for (uint64_t b = 0; b < data_start; b++) bit_set(bbm, b);
    bit_set(bbm, data_start); /* root dir block is allocated */
    bit_set(ibm, 0); bit_set(ibm, 1); bit_set(ibm, 2);

    if (rootdir) {
        hdir_t root;
        memset(&root, 0, sizeof(root));
        root.ino = 2;
        root.phys[0] = data_start;
        root.nblocks = 1;
        process_dir(rootdir, &root, 0);
        dir_finalize(&root, 0755);
    } else {
        hfs_inode_t *root = ino_ptr(2);
        memset(root, 0, sizeof(*root));
        root->mode = (uint16_t)(HFS_S_IFDIR | 0755);
        root->links_count = 2;
        root->size = HFS_BLOCK_SIZE;
        root->blocks_allocated = 1;
        root->extent_count = 1;
        root->extents[0].logical_block = 0;
        root->extents[0].physical_block = data_start;
        root->extents[0].length = 1;
    }

    /* superblock */
    hfs_superblock_t *sb = (hfs_superblock_t *)(img + HFS_BLOCK_SIZE);
    memset(sb, 0, sizeof(*sb));
    sb->magic = HFS_MAGIC;
    sb->version = HFS_VERSION;
    sb->block_size = HFS_BLOCK_SIZE;
    sb->inode_size = HFS_INODE_SIZE;
    sb->total_blocks = total_blocks;
    sb->free_blocks = total_blocks - g_next_block;
    sb->total_inodes = TOTAL_INODES;
    sb->free_inodes = TOTAL_INODES - g_next_ino;
    sb->root_inode = 2;
    sb->journal_start = journal_start;
    sb->journal_blocks = JOURNAL_BLOCKS;
    sb->inode_bitmap_start = inode_bitmap_start;
    sb->inode_bitmap_blocks = inode_bitmap_blocks;
    sb->block_bitmap_start = block_bitmap_start;
    sb->block_bitmap_blocks = block_bitmap_blocks;
    sb->inode_table_start = inode_table_start;
    sb->inode_table_blocks = inode_table_blocks;
    sb->data_start = data_start;
    sb->features = HFS_FEAT_JOURNAL | HFS_FEAT_EXTENTS | HFS_FEAT_CRC32C;
    sb->mount_count = 0;
    sb->generation = 1;
    sb->checksum = 0;

    if (have_boot) memcpy(img, boot_block, HFS_BLOCK_SIZE);

    FILE *out = fopen(path, "wb");
    if (!out) die("cannot create image");
    if (fwrite(img, 1, (size_t)total_bytes, out) != (size_t)total_bytes) die("short write");
    fclose(out);
    printf("mkfs.hfs: %s %ld MiB blocks=%llu data_start=%llu inodes=%llu files=%ld\n",
           path, size_mb, (unsigned long long)total_blocks,
           (unsigned long long)data_start, (unsigned long long)g_next_ino - 3, g_entries);
    free(img);
    return 0;
}
