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
