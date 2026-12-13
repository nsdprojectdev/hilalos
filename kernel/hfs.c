#include "hfs.h"
#include "ata.h"
#include "io.h"

/* HFS v1 read-only driver (MVP): mount superblock, read inodes,
 * list root directory via linear dirents. Write support later. */

static void hfs_copy(void *dst, const void *src, u32 n) {
    u8 *d = (u8 *)dst; const u8 *q = (const u8 *)src;
    for (u32 i = 0; i < n; i++) d[i] = q[i];
}

static hfs_superblock_t g_sb;
static u32 g_base;
static int g_mounted;
static u8 g_blk_a[HFS_BLOCK_SIZE];
static u8 g_blk_b[HFS_BLOCK_SIZE];
static u8 g_ls_blk[HFS_BLOCK_SIZE]; /* dir block buffer (must not alias inode reads) */

static int read_block(u64 blk, u8 *dst) {
    return ata_read_sectors((u32)(g_base + blk * HFS_SECTORS_PER_BLOCK),
                            HFS_SECTORS_PER_BLOCK, dst);
}

int hfs_mount(u32 base_lba) {
    g_base = base_lba;
    if (read_block(1, g_blk_a) != 0) return -1;
    hfs_copy(&g_sb, g_blk_a, sizeof(g_sb));
    if (g_sb.magic != HFS_MAGIC) return -1;
    if (g_sb.version != HFS_VERSION) return -1;
    if (g_sb.block_size != HFS_BLOCK_SIZE) return -1;
    if (g_sb.inode_size != HFS_INODE_SIZE) return -1;
    if (g_sb.root_inode < 2) return -1;
    g_mounted = 1;
    return 0;
}

const hfs_superblock_t *hfs_sb(void) { return &g_sb; }

static int read_inode(u64 ino, hfs_inode_t *out) {
    u64 off = ino * HFS_INODE_SIZE;
    u64 blk = g_sb.inode_table_start + off / HFS_BLOCK_SIZE;
    u32 intra = (u32)(off % HFS_BLOCK_SIZE);
    if (read_block(blk, g_blk_a) != 0) return -1;
    if (intra + HFS_INODE_SIZE <= HFS_BLOCK_SIZE) {
        hfs_copy(out, g_blk_a + intra, sizeof(*out));
    } else {
        u32 first = HFS_BLOCK_SIZE - intra;
        if (read_block(blk + 1, g_blk_b) != 0) return -1;
        hfs_copy(out, g_blk_a + intra, first);
        hfs_copy((u8 *)out + first, g_blk_b, HFS_INODE_SIZE - first);
    }
    return 0;
}

int hfs_info(void) {
    if (!g_mounted) return -1;
    ser_puts("HFS superblock @LBA ");
    ser_dec(g_base);
    ser_puts(" magic=HFS1 ver=");
    ser_dec(g_sb.version);
    ser_puts(" block=");
    ser_dec(g_sb.block_size);
    ser_puts(" inode_sz=");
    ser_dec(g_sb.inode_size);
    ser_putc('\n');
    ser_puts(" total_blocks="); ser_dec(g_sb.total_blocks);
    ser_puts(" free_blocks="); ser_dec(g_sb.free_blocks);
    ser_puts(" inodes="); ser_dec(g_sb.total_inodes);
    ser_puts(" free_inodes="); ser_dec(g_sb.free_inodes);
    ser_puts(" root=");
    ser_dec(g_sb.root_inode);
    ser_putc('\n');
    ser_puts(" journal="); ser_dec(g_sb.journal_start);
    ser_puts("+"); ser_dec(g_sb.journal_blocks);
    ser_puts(" ibm="); ser_dec(g_sb.inode_bitmap_start);
    ser_puts(" bbm="); ser_dec(g_sb.block_bitmap_start);
    ser_puts(" itable="); ser_dec(g_sb.inode_table_start);
    ser_puts("+"); ser_dec(g_sb.inode_table_blocks);
    ser_puts(" data="); ser_dec(g_sb.data_start);
    ser_puts(" features="); ser_hex(g_sb.features);
    ser_puts(" mount_count="); ser_dec(g_sb.mount_count);
    ser_puts(" gen="); ser_dec(g_sb.generation);
    ser_putc('\n');
    return 0;
}

int hfs_ls_root(void) {
    if (!g_mounted) return -1;
    hfs_inode_t root;
    if (read_inode(g_sb.root_inode, &root) != 0) return -1;
    if ((root.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -1;
    u64 total = root.size;
    int shown = 0;
    for (u32 e = 0; e < root.extent_count; e++) {
        hfs_extent_t *ex = &root.extents[e];
        for (u64 b = 0; b < ex->length; b++) {
            u64 phys = ex->physical_block + b;
            u64 logical_off = (ex->logical_block + b) * HFS_BLOCK_SIZE;
            if (logical_off >= total) break;
            if (read_block(phys, g_ls_blk) != 0) return -1;
            u64 block_bytes = total - logical_off;
            if (block_bytes > HFS_BLOCK_SIZE) block_bytes = HFS_BLOCK_SIZE;
            for (u64 off = 0; off + HFS_DIRENT_SIZE <= block_bytes; off += HFS_DIRENT_SIZE) {
                hfs_dirent_t de;
                hfs_copy(&de, g_ls_blk + off, sizeof(de));
                if (de.inode == 0) return shown;
                char name[HFS_NAME_MAX + 1];
                u32 nl = de.name_len;
                if (nl > HFS_NAME_MAX) nl = HFS_NAME_MAX;
                for (u32 i = 0; i < nl; i++) name[i] = de.name[i];
                name[nl] = 0;
                ser_puts("  ");
                ser_puts(name);
                ser_puts("  ino=");
                ser_dec(de.inode);
                if (de.type == 1) {
                    hfs_inode_t fi;
                    if (read_inode(de.inode, &fi) == 0) {
                        ser_puts("  size=");
                        ser_dec(fi.size);
                    }
                }
                ser_putc('\n');
                shown++;
            }
        }
    }
    return shown;
}

/* ---- write support (HFS-3): bitmap RMW helpers + create/cat ---- */

static u8 g_sb_blk[HFS_BLOCK_SIZE];
static u8 g_work[HFS_BLOCK_SIZE];

static int write_block(u64 blk, const u8 *src) {
    return ata_write_sectors((u32)(g_base + blk * HFS_SECTORS_PER_BLOCK),
                             HFS_SECTORS_PER_BLOCK, src);
}

/* Test/set/clear one bit in a persisted bitmap (block = start + bit/32768). */
static int bm_test(u64 start, u64 bit) {
    if (read_block(start + bit / 32768, g_work) != 0) return -1;
    return (g_work[(bit >> 3) & 4095] >> (bit & 7)) & 1;
}
static int bm_set(u64 start, u64 bit) {
    u64 blk = start + bit / 32768;
    if (read_block(blk, g_work) != 0) return -1;
    g_work[(bit >> 3) & 4095] |= (u8)(1u << (bit & 7));
    return write_block(blk, g_work);
}

static int write_inode(u64 ino, const hfs_inode_t *in) {
    u64 off = ino * HFS_INODE_SIZE;
    u64 blk = g_sb.inode_table_start + off / HFS_BLOCK_SIZE;
    u32 intra = (u32)(off % HFS_BLOCK_SIZE);
    if (intra + HFS_INODE_SIZE <= HFS_BLOCK_SIZE) {
        if (read_block(blk, g_blk_a) != 0) return -1;
        hfs_copy(g_blk_a + intra, in, sizeof(*in));
        return write_block(blk, g_blk_a);
    }
    u32 first = HFS_BLOCK_SIZE - intra;
    if (read_block(blk, g_blk_a) != 0) return -1;
    if (read_block(blk + 1, g_blk_b) != 0) return -1;
    hfs_copy(g_blk_a + intra, in, first);
    hfs_copy(g_blk_b, (const u8 *)in + first, HFS_INODE_SIZE - first);
    if (write_block(blk, g_blk_a) != 0) return -1;
    return write_block(blk + 1, g_blk_b);
}

/* Find root dir slot: loads root dir block into g_ls_blk, returns slot idx or -1. */
static int root_dir_block(hfs_inode_t *root_out, u64 *phys_out) {
    if (read_inode(g_sb.root_inode, root_out) != 0) return -1;
    if (root_out->extent_count < 1) return -1;
    *phys_out = root_out->extents[0].physical_block;
    if (read_block(*phys_out, g_ls_blk) != 0) return -1;
    return 0;
}

int hfs_mkfile(const char *name, const char *data, u32 len) {
    if (!g_mounted) return -1;
    u32 nlen = 0;
    while (name[nlen]) nlen++;
    if (nlen == 0 || nlen > HFS_NAME_MAX) return -2;
    hfs_inode_t root;
    u64 dir_phys;
    if (root_dir_block(&root, &dir_phys) != 0) return -1;
    /* find free dirent slot (root dir = first extent block in MVP) */
    int slot = -1;
    for (u32 off = 0; off + HFS_DIRENT_SIZE <= HFS_BLOCK_SIZE; off += HFS_DIRENT_SIZE) {
        hfs_dirent_t de;
        hfs_copy(&de, g_ls_blk + off, sizeof(de));
        if (de.inode == 0) { slot = (int)(off / HFS_DIRENT_SIZE); break; }
        if (de.name_len == nlen) {
            int eq = 1;
            for (u32 i = 0; i < nlen; i++) if (de.name[i] != name[i]) eq = 0;
            if (eq) return -3; /* exists */
        }
    }
    if (slot < 0) return -4; /* root dir full */
    /* alloc inode (first free bit) */
    u64 ino = 0;
    int found = 0;
    for (u64 i = 0; i < g_sb.total_inodes; i++) {
        int b = bm_test(g_sb.inode_bitmap_start, i);
        if (b < 0) return -1;
        if (!b) { ino = i; found = 1; break; }
    }
    if (!found) return -5;
    /* alloc contiguous data blocks (first fit) */
    u64 nblocks = (len + HFS_BLOCK_SIZE - 1) / HFS_BLOCK_SIZE;
    u64 phys = 0;
    if (nblocks > 0) {
        u64 run = 0, run_start = 0;
        int ok = 0;
        for (u64 b = g_sb.data_start; b < g_sb.total_blocks; b++) {
            if (b == dir_phys) { run = 0; continue; } /* root dir block: never allocate (old mkfs images) */
            int used = bm_test(g_sb.block_bitmap_start, b);
            if (used < 0) return -1;
            if (!used) {
                if (run == 0) run_start = b;
                if (++run >= nblocks) { phys = run_start; ok = 1; break; }
            } else run = 0;
        }
        if (!ok) return -6;
    }
    /* write data blocks */
    for (u64 b = 0; b < nblocks; b++) {
        for (u32 i = 0; i < HFS_BLOCK_SIZE; i++) g_work[i] = 0;
        u64 done = b * HFS_BLOCK_SIZE;
        u32 chunk = (len - done > HFS_BLOCK_SIZE) ? HFS_BLOCK_SIZE : (u32)(len - done);
        for (u32 i = 0; i < chunk; i++) g_work[i] = (u8)data[done + i];
        if (write_block(phys + b, g_work) != 0) return -1;
    }
    /* inode */
    hfs_inode_t in;
    for (u32 i = 0; i < sizeof(in); i++) ((u8 *)&in)[i] = 0;
    in.mode = (u16)(HFS_S_IFREG | 0644);
    in.links_count = 1;
    in.size = len;
    in.blocks_allocated = nblocks;
    if (nblocks > 0) {
        in.extent_count = 1;
        in.extents[0].logical_block = 0;
        in.extents[0].physical_block = phys;
        in.extents[0].length = nblocks;
    }
    if (write_inode(ino, &in) != 0) return -1;
    /* dirent into root dir block (g_ls_blk still holds it) */
    {
        hfs_dirent_t de;
        for (u32 i = 0; i < sizeof(de); i++) ((u8 *)&de)[i] = 0;
        de.inode = ino;
        de.name_len = nlen;
        de.type = 1;
        for (u32 i = 0; i < nlen; i++) de.name[i] = name[i];
        hfs_copy(g_ls_blk + (u32)slot * HFS_DIRENT_SIZE, &de, sizeof(de));
        if (write_block(dir_phys, g_ls_blk) != 0) return -1;
    }
    /* bitmaps + superblock free counts */
    if (bm_set(g_sb.inode_bitmap_start, ino) != 0) return -1;
    for (u64 b = 0; b < nblocks; b++)
        if (bm_set(g_sb.block_bitmap_start, phys + b) != 0) return -1;
    if (g_sb.free_inodes > 0) g_sb.free_inodes--;
    if (g_sb.free_blocks >= nblocks) g_sb.free_blocks -= nblocks;
    hfs_copy(g_sb_blk, &g_sb, sizeof(g_sb));
    if (write_block(1, g_sb_blk) != 0) return -1;
    return 0;
}

int hfs_cat(const char *name) {
    if (!g_mounted) return -1;
    u32 nlen = 0;
    while (name[nlen]) nlen++;
    hfs_inode_t root;
    u64 dir_phys;
    if (root_dir_block(&root, &dir_phys) != 0) return -1;
    u64 target = 0;
    for (u32 off = 0; off + HFS_DIRENT_SIZE <= HFS_BLOCK_SIZE; off += HFS_DIRENT_SIZE) {
        hfs_dirent_t de;
        hfs_copy(&de, g_ls_blk + off, sizeof(de));
        if (de.inode == 0) break;
        if (de.name_len == nlen) {
            int eq = 1;
            for (u32 i = 0; i < nlen; i++) if (de.name[i] != name[i]) eq = 0;
            if (eq) { target = de.inode; break; }
        }
    }
    if (!target) return -2;
    hfs_inode_t in;
    if (read_inode(target, &in) != 0) return -1;
    u64 remaining = in.size;
    for (u32 e = 0; e < in.extent_count && remaining > 0; e++) {
        hfs_extent_t *ex = &in.extents[e];
        for (u64 b = 0; b < ex->length && remaining > 0; b++) {
            if (read_block(ex->physical_block + b, g_blk_a) != 0) return -1;
            u32 chunk = remaining > HFS_BLOCK_SIZE ? HFS_BLOCK_SIZE : (u32)remaining;
            for (u32 i = 0; i < chunk; i++) ser_putc((char)g_blk_a[i]);
            remaining -= chunk;
        }
    }
    ser_putc('\n');
    return 0;
}

