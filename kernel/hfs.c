#include "hfs.h"
#include "ata.h"
#include "io.h"

static int write_block(u64 blk, const u8 *src);
static int jwrite(u64 blk, const u8 *src);
static int journal_replay(void);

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
static u8 g_dir2[HFS_BLOCK_SIZE];   /* second dir block (compaction) */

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
    if (journal_replay() != 0) return -1;
    /* refresh superblock (replay may have replaced it), bump mount_count */
    if (read_block(1, g_blk_a) != 0) return -1;
    hfs_copy(&g_sb, g_blk_a, sizeof(g_sb));
    if (g_sb.magic != HFS_MAGIC) return -1;
    g_sb.mount_count++;
    if (sizeof(g_sb) <= HFS_BLOCK_SIZE) {
        /* write back through journal (g_blk_a currently holds sb block) */
        hfs_copy(g_blk_a, &g_sb, sizeof(g_sb));
        if (jwrite(1, g_blk_a) != 0) return -1;
    }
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

static u32 hfs_crc32c(const u8 *d, u32 n) {
    u32 crc = 0xFFFFFFFFu;
    for (u32 i = 0; i < n; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0x82F63B78u & (0u - (crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

static u8 g_sb_blk[HFS_BLOCK_SIZE];
static u8 g_work[HFS_BLOCK_SIZE];
static u32 g_jseq;
static u8 g_jhdr[HFS_BLOCK_SIZE];

struct jhdr { u32 magic; u32 seq; u64 target; u32 state; };
#define JRN_MAGIC 0x314E524Au /* "JRN1" */

/* Journaled block write: data slot -> commit header -> target -> invalidate.
 * Recovery at mount replays committed records. */
static int jwrite(u64 blk, const u8 *src) {
    if (!g_mounted || !(g_sb.features & HFS_FEAT_JOURNAL) || g_sb.journal_blocks < 2)
        return write_block(blk, src);
    u32 slots = (u32)(g_sb.journal_blocks / 2);
    u32 seq = ++g_jseq;
    u64 hdr_blk = g_sb.journal_start + (u64)((seq - 1) % slots) * 2;
    if (write_block(hdr_blk + 1, src) != 0) return -1;
    for (u32 i = 0; i < sizeof(g_jhdr); i++) g_jhdr[i] = 0;
    struct jhdr *h = (struct jhdr *)g_jhdr;
    h->magic = JRN_MAGIC; h->seq = seq; h->target = blk; h->state = 1;
    if (write_block(hdr_blk, g_jhdr) != 0) return -1;
    if (write_block(blk, src) != 0) return -1;
    h->state = 0;
    return write_block(hdr_blk, g_jhdr);
}

static int journal_replay(void) {
    if (!(g_sb.features & HFS_FEAT_JOURNAL) || g_sb.journal_blocks < 2) return 0;
    u32 slots = (u32)(g_sb.journal_blocks / 2);
    for (u32 sl = 0; sl < slots; sl++) {
        u64 hdr_blk = g_sb.journal_start + (u64)sl * 2;
        if (read_block(hdr_blk, g_jhdr) != 0) return -1;
        struct jhdr *h = (struct jhdr *)g_jhdr;
        if (h->magic != JRN_MAGIC) continue;
        if (h->seq > g_jseq) g_jseq = h->seq;
        if (h->state != 1) continue;
        if (read_block(hdr_blk + 1, g_work) != 0) return -1;
        if (write_block(h->target, g_work) != 0) return -1;
        h->state = 0;
        if (write_block(hdr_blk, g_jhdr) != 0) return -1;
    }
    return 0;
}

static int write_block(u64 blk, const u8 *src) {
    return ata_write_sectors((u32)(g_base + blk * HFS_SECTORS_PER_BLOCK),
                             HFS_SECTORS_PER_BLOCK, src);
}

static void hfs_bzero(u8 *p, u32 n) {
    for (u32 i = 0; i < n; i++) p[i] = 0;
}

/* Format a fresh 4 MiB HFS volume at HFS_BASE_LBA.  Layout mirrors
 * tools/mkfs_hfs.c exactly: [boot][super][journal 16][inode bitmap]
 * [block bitmap][inode table][data], root inode 2 with an empty
 * (zeroed) root directory block.  The boot block is preserved.
 * On success the volume is mounted (hfs_mount re-reads and
 * validates the superblock we just wrote). */
int hfs_format(void) {
    const u64 total_blocks = 1024;                    /* 4 MiB region */
    const u64 journal_blocks = 16;
    const u64 ibm_start = 2 + journal_blocks;         /* 18 */
    const u64 bbm_blocks = (total_blocks + 32767) / 32768;
    const u64 bbm_start = ibm_start + 1;              /* 19 */
    const u64 itable_blocks =
        (1024ULL * HFS_INODE_SIZE + HFS_BLOCK_SIZE - 1) / HFS_BLOCK_SIZE;
    const u64 itable_start = bbm_start + bbm_blocks;  /* 20 */
    const u64 data_start = itable_start + itable_blocks;

    g_base = HFS_BASE_LBA;
    g_mounted = 0;
    int have_boot = (read_block(0, g_sb_blk) == 0);
    if (!have_boot) hfs_bzero(g_sb_blk, HFS_BLOCK_SIZE);

    /* superblock (block 1) */
    hfs_bzero(g_work, HFS_BLOCK_SIZE);
    {
        hfs_superblock_t *sb = (hfs_superblock_t *)g_work;
        sb->magic = HFS_MAGIC;
        sb->version = HFS_VERSION;
        sb->block_size = HFS_BLOCK_SIZE;
        sb->inode_size = HFS_INODE_SIZE;
        sb->total_blocks = total_blocks;
        sb->free_blocks = total_blocks - (data_start + 1);
        sb->total_inodes = 1024;
        sb->free_inodes = 1024 - 3;
        sb->root_inode = 2;
        sb->journal_start = 2;
        sb->journal_blocks = journal_blocks;
        sb->inode_bitmap_start = ibm_start;
        sb->inode_bitmap_blocks = 1;
        sb->block_bitmap_start = bbm_start;
        sb->block_bitmap_blocks = bbm_blocks;
        sb->inode_table_start = itable_start;
        sb->inode_table_blocks = itable_blocks;
        sb->data_start = data_start;
        sb->features = HFS_FEAT_JOURNAL | HFS_FEAT_EXTENTS | HFS_FEAT_CRC32C;
        sb->mount_count = 0;
        sb->generation = 1;
        sb->checksum = 0;
    }
    if (write_block(1, g_work) != 0) return -1;

    /* journal: zeroed (no pending transactions) */
    hfs_bzero(g_work, HFS_BLOCK_SIZE);
    for (u64 b = 2; b < 2 + journal_blocks; b++)
        if (write_block(b, g_work) != 0) return -1;

    /* inode bitmap: inodes 0,1,2 in use */
    hfs_bzero(g_work, HFS_BLOCK_SIZE);
    g_work[0] = 0x07;
    if (write_block(ibm_start, g_work) != 0) return -1;

    /* block bitmap: everything up to and including the root dir
     * block (data_start) is marked allocated */
    hfs_bzero(g_work, HFS_BLOCK_SIZE);
    for (u64 b = 0; b <= data_start; b++)
        g_work[b >> 3] |= (u8)(1u << (b & 7));
    if (write_block(bbm_start, g_work) != 0) return -1;

    /* inode table: zeroed except the root inode (slot 2) */
    hfs_bzero(g_work, HFS_BLOCK_SIZE);
    for (u64 b = itable_start; b < data_start; b++) {
        if (b == itable_start) {
            hfs_inode_t *root = (hfs_inode_t *)(g_work + 2 * HFS_INODE_SIZE);
            root->mode = (u16)(HFS_S_IFDIR | 0755);
            root->links_count = 2;
            root->size = HFS_BLOCK_SIZE;
            root->blocks_allocated = 1;
            root->extent_count = 1;
            root->extents[0].logical_block = 0;
            root->extents[0].physical_block = data_start;
            root->extents[0].length = 1;
        }
        if (write_block(b, g_work) != 0) return -1;
        hfs_bzero(g_work, HFS_BLOCK_SIZE);
    }

    /* root directory block: empty (first dirent inode==0 stops scans) */
    if (write_block(data_start, g_work) != 0) return -1;

    /* boot block last (preserved verbatim) */
    if (write_block(0, g_sb_blk) != 0) return -1;

    g_jseq = 0;
    return hfs_mount(HFS_BASE_LBA);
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
    return jwrite(blk, g_work);
}
static int bm_clear(u64 start, u64 bit) {
    u64 blk = start + bit / 32768;
    if (read_block(blk, g_work) != 0) return -1;
    g_work[(bit >> 3) & 4095] &= (u8)~(1u << (bit & 7));
    return jwrite(blk, g_work);
}

static int write_inode(u64 ino, const hfs_inode_t *in) {
    u64 off = ino * HFS_INODE_SIZE;
    u64 blk = g_sb.inode_table_start + off / HFS_BLOCK_SIZE;
    u32 intra = (u32)(off % HFS_BLOCK_SIZE);
    if (intra + HFS_INODE_SIZE <= HFS_BLOCK_SIZE) {
        if (read_block(blk, g_blk_a) != 0) return -1;
        hfs_copy(g_blk_a + intra, in, sizeof(*in));
        return jwrite(blk, g_blk_a);
    }
    u32 first = HFS_BLOCK_SIZE - intra;
    if (read_block(blk, g_blk_a) != 0) return -1;
    if (read_block(blk + 1, g_blk_b) != 0) return -1;
    hfs_copy(g_blk_a + intra, in, first);
    hfs_copy(g_blk_b, (const u8 *)in + first, HFS_INODE_SIZE - first);
    if (jwrite(blk, g_blk_a) != 0) return -1;
    return jwrite(blk + 1, g_blk_b);
}

/* ---- hierarchical directories --------------------------------------
 * A directory is an inode whose extents hold 32-byte dirents.  Entries
 * are contiguous and terminated by a zero inode slot, across all of
 * the directory's blocks.  New directories get "." and ".." entries;
 * path resolution walks component by component. */

#define DIR_SLOTS_PER_BLOCK (HFS_BLOCK_SIZE / HFS_DIRENT_SIZE)

static u64 dir_nblocks(const hfs_inode_t *d) {
    u64 sum = 0;
    for (u32 e = 0; e < d->extent_count && e < HFS_MAX_EXTENTS; e++)
        sum += d->extents[e].length;
    if (d->size > 0) {
        u64 bysize = (d->size + HFS_BLOCK_SIZE - 1) / HFS_BLOCK_SIZE;
        if (bysize > 0 && bysize < sum) sum = bysize;
    }
    return sum;
}

static int dir_phys(const hfs_inode_t *d, u64 logical, u64 *phys) {
    for (u32 e = 0; e < d->extent_count && e < HFS_MAX_EXTENTS; e++) {
        const hfs_extent_t *ex = &d->extents[e];
        if (logical >= ex->logical_block && logical < ex->logical_block + ex->length) {
            *phys = ex->physical_block + (logical - ex->logical_block);
            return 0;
        }
    }
    return -1;
}

typedef struct {
    int found;
    u64 ino;
    u32 type;
    u64 blk;
    u64 slot;
    int has_free;
    u64 free_blk;
    u64 free_slot;
} dir_scan_t;

static int name_eq(const hfs_dirent_t *de, const char *name, u32 nlen) {
    if (de->name_len != nlen) return 0;
    for (u32 i = 0; i < nlen; i++)
        if (de->name[i] != name[i]) return 0;
    return 1;
}

/* Scan a directory for name[0..nlen).  On return g_ls_blk holds the
 * block where the scan stopped (match or terminator). */
static int dir_scan(const hfs_inode_t *dir, const char *name, u32 nlen,
                    dir_scan_t *r) {
    for (u32 i = 0; i < sizeof(*r); i++) ((u8 *)r)[i] = 0;
    u64 nb = dir_nblocks(dir);
    if (nb == 0) return -1;
    for (u64 b = 0; b < nb; b++) {
        u64 phys;
        if (dir_phys(dir, b, &phys) != 0) return -1;
        if (read_block(phys, g_ls_blk) != 0) return -1;
        for (u64 s = 0; s < DIR_SLOTS_PER_BLOCK; s++) {
            hfs_dirent_t de;
            hfs_copy(&de, g_ls_blk + s * HFS_DIRENT_SIZE, sizeof(de));
            if (de.inode == 0) {
                r->has_free = 1;
                r->free_blk = b;
                r->free_slot = s;
                return 0;
            }
            if (name && name_eq(&de, name, nlen)) {
                r->found = 1;
                r->ino = de.inode;
                r->type = de.type;
                r->blk = b;
                r->slot = s;
                return 0;
            }
        }
    }
    return 0;
}

static int dir_insert_entry(const hfs_inode_t *dir, const char *name,
                            u32 nlen, u32 type, u64 ino) {
    dir_scan_t r;
    if (dir_scan(dir, name, nlen, &r) != 0) return -1;
    if (r.found) return -3;
    if (!r.has_free) return -4; /* directory full: caller may grow */
    u64 phys;
    if (dir_phys(dir, r.free_blk, &phys) != 0) return -1;
    if (read_block(phys, g_ls_blk) != 0) return -1;
    hfs_dirent_t de;
    for (u32 i = 0; i < sizeof(de); i++) ((u8 *)&de)[i] = 0;
    de.inode = ino;
    de.name_len = nlen;
    de.type = type;
    for (u32 i = 0; i < nlen; i++) de.name[i] = name[i];
    hfs_copy(g_ls_blk + r.free_slot * HFS_DIRENT_SIZE, &de, sizeof(de));
    return jwrite(phys, g_ls_blk);
}

static int sb_flush(void);
static int alloc_run(u64 nblocks, const u64 *skip, u32 nskip, u64 *phys_out);
static u32 collect_dir_blocks(const hfs_inode_t *dir, u64 *out, u32 max);

/* Append one fresh zeroed block to a directory: extend the last
 * extent when the next physical block is free, else add an extent
 * (up to HFS_MAX_EXTENTS).  Updates *dir and the block bitmap. */
static int dir_grow(u64 dir_ino, hfs_inode_t *dir) {
    u64 nb = dir_nblocks(dir);
    u64 phys = 0;
    u64 want = 0;
    int have_want = 0;
    if (dir->extent_count > 0 && dir->extent_count <= HFS_MAX_EXTENTS) {
        hfs_extent_t *ex = &dir->extents[dir->extent_count - 1];
        want = ex->physical_block + ex->length;
        have_want = 1;
        int used = bm_test(g_sb.block_bitmap_start, want);
        if (used == 0) phys = want;
    }
    if (!phys) {
        u64 skip[16];
        u32 nskip = collect_dir_blocks(dir, skip, 16);
        if (alloc_run(1, skip, nskip, &phys) != 0) return -6;
    }
    hfs_inode_t nd = *dir;
    if (have_want && phys == want && nd.extent_count > 0) {
        nd.extents[nd.extent_count - 1].length++;
    } else {
        if (nd.extent_count >= HFS_MAX_EXTENTS) return -4;
        nd.extents[nd.extent_count].logical_block = nb;
        nd.extents[nd.extent_count].physical_block = phys;
        nd.extents[nd.extent_count].length = 1;
        nd.extent_count++;
    }
    nd.size += HFS_BLOCK_SIZE;
    nd.blocks_allocated += 1;
    for (u32 i = 0; i < HFS_BLOCK_SIZE; i++) g_work[i] = 0;
    if (write_block(phys, g_work) != 0) return -1;
    if (write_inode(dir_ino, &nd) != 0) return -1;
    if (bm_set(g_sb.block_bitmap_start, phys) != 0) return -1;
    if (g_sb.free_blocks > 0) g_sb.free_blocks--;
    sb_flush();
    *dir = nd;
    return 0;
}

static int dir_insert_entry_grow(u64 dir_ino, hfs_inode_t *dir,
                                 const char *name, u32 nlen,
                                 u32 type, u64 ino) {
    int rc = dir_insert_entry(dir, name, nlen, type, ino);
    if (rc != -4) return rc;
    if (dir_grow(dir_ino, dir) != 0) return -4;
    return dir_insert_entry(dir, name, nlen, type, ino);
}

/* Remove one slot, shifting later entries down across block
 * boundaries and zeroing the final slot. */
static int dir_remove_slot(const hfs_inode_t *dir, u64 blk_idx, u64 slot_idx) {
    u64 nb = dir_nblocks(dir);
    if (blk_idx >= nb) return -1;
    for (u64 b = blk_idx; b < nb; b++) {
        u64 phys;
        if (dir_phys(dir, b, &phys) != 0) return -1;
        if (read_block(phys, g_ls_blk) != 0) return -1;
        u8 *nxt = 0;
        if (b + 1 < nb) {
            u64 p2;
            if (dir_phys(dir, b + 1, &p2) != 0) return -1;
            if (read_block(p2, g_dir2) != 0) return -1;
            nxt = g_dir2;
        }
        u64 start = (b == blk_idx) ? slot_idx : 0;
        for (u64 s = start; s + 1 < DIR_SLOTS_PER_BLOCK; s++)
            hfs_copy(g_ls_blk + s * HFS_DIRENT_SIZE,
                     g_ls_blk + (s + 1) * HFS_DIRENT_SIZE, HFS_DIRENT_SIZE);
        if (nxt) {
            hfs_copy(g_ls_blk + (DIR_SLOTS_PER_BLOCK - 1) * HFS_DIRENT_SIZE,
                     nxt, HFS_DIRENT_SIZE);
        } else {
            for (u32 i = 0; i < HFS_DIRENT_SIZE; i++)
                g_ls_blk[(DIR_SLOTS_PER_BLOCK - 1) * HFS_DIRENT_SIZE + i] = 0;
        }
        if (jwrite(phys, g_ls_blk) != 0) return -1;
    }
    return 0;
}

/* Resolve a path (with or without leading slash, "" = root) to an
 * inode, walking directory components.  "." and ".." resolve through
 * the entries stored in new directories. */
static int hfs_lookup(const char *path, hfs_inode_t *out, u64 *ino_out) {
    if (!g_mounted && hfs_mount(HFS_BASE_LBA) != 0) return -1;
    hfs_inode_t cur;
    if (read_inode(g_sb.root_inode, &cur) != 0) return -1;
    u64 cur_ino = g_sb.root_inode;
    const char *p = path ? path : "";
    for (;;) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *q = p;
        while (*q && *q != '/') q++;
        u32 clen = (u32)(q - p);
        if (clen == 0 || clen > HFS_NAME_MAX) return -1;
        if ((cur.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -1;
        dir_scan_t r;
        if (dir_scan(&cur, p, clen, &r) != 0 || !r.found) return -1;
        hfs_inode_t nxt;
        if (read_inode(r.ino, &nxt) != 0) return -1;
        cur = nxt;
        cur_ino = r.ino;
        p = q;
    }
    if (out) *out = cur;
    if (ino_out) *ino_out = cur_ino;
    return 0;
}

/* Split "a/b/c" into parent "a/b" (copied) and base "c" (pointer into
 * path).  Trailing slashes are ignored. */
static int split_path(const char *path, char *parent, u32 psz,
                      const char **base, u32 *blen) {
    if (!path) return -1;
    const char *s = path;
    while (*s == '/') s++;
    u32 len = 0;
    while (s[len]) len++;
    while (len > 0 && s[len - 1] == '/') len--;
    if (len == 0) return -1;
    const char *slash = 0;
    for (u32 i = 0; i < len; i++)
        if (s[i] == '/') slash = s + i;
    u32 plen = slash ? (u32)(slash - s) : 0;
    while (plen > 0 && s[plen - 1] == '/') plen--;
    if (plen + 1 > psz) return -1;
    for (u32 i = 0; i < plen; i++) parent[i] = s[i];
    parent[plen] = 0;
    *base = slash ? slash + 1 : s;
    *blen = len - (*base - s);
    if (*blen == 0 || *blen > HFS_NAME_MAX) return -2;
    if ((*blen == 1 && (*base)[0] == '.') ||
        (*blen == 2 && (*base)[0] == '.' && (*base)[1] == '.'))
        return -2;
    return 0;
}

/* First-fit contiguous block run, skipping the given physical blocks
 * (the parent directory's own blocks on old mkfs images). */
static int alloc_run(u64 nblocks, const u64 *skip, u32 nskip, u64 *phys_out) {
    u64 run = 0, run_start = 0;
    for (u64 b = g_sb.data_start; b < g_sb.total_blocks; b++) {
        int skipit = 0;
        for (u32 i = 0; i < nskip; i++)
            if (skip[i] == b) { skipit = 1; break; }
        if (skipit) { run = 0; continue; }
        int used = bm_test(g_sb.block_bitmap_start, b);
        if (used < 0) return -1;
        if (!used) {
            if (run == 0) run_start = b;
            if (++run >= nblocks) { *phys_out = run_start; return 0; }
        } else run = 0;
    }
    return -6;
}

static u32 collect_dir_blocks(const hfs_inode_t *dir, u64 *out, u32 max) {
    u32 n = 0;
    u64 nb = dir_nblocks(dir);
    for (u64 b = 0; b < nb && n < max; b++) {
        u64 phys;
        if (dir_phys(dir, b, &phys) == 0) out[n++] = phys;
    }
    return n;
}

int hfs_create_file(const char *path, const u8 *data, u32 len,
                    u32 mode, u32 uid, u32 gid) {
    if (!g_mounted && hfs_mount(HFS_BASE_LBA) != 0) return -1;
    char parent[128];
    const char *base;
    u32 nlen;
    if (split_path(path, parent, sizeof(parent), &base, &nlen) != 0) return -2;
    hfs_inode_t par;
    u64 par_ino;
    if (hfs_lookup(parent, &par, &par_ino) != 0) return -1;
    if ((par.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -3;
    dir_scan_t sr;
    if (dir_scan(&par, base, nlen, &sr) != 0) return -1;
    if (sr.found) return -3; /* exists */
    u64 skip[16];
    u32 nskip = collect_dir_blocks(&par, skip, 16);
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
    int crc_on = (g_sb.features & HFS_FEAT_CRC32C) != 0;
    u64 nblocks = crc_on ? ((len + 4087) / 4088) : ((len + HFS_BLOCK_SIZE - 1) / HFS_BLOCK_SIZE);
    u64 phys = 0;
    if (nblocks > 0 && alloc_run(nblocks, skip, nskip, &phys) != 0) return -6;
    /* write data blocks */
    for (u64 b = 0; b < nblocks; b++) {
        for (u32 i = 0; i < HFS_BLOCK_SIZE; i++) g_work[i] = 0;
        if (crc_on) {
            u64 done = b * 4088;
            u32 chunk = (len - done > 4088) ? 4088 : (u32)(len - done);
            for (u32 i = 0; i < chunk; i++) g_work[8 + i] = (u8)data[done + i];
            u32 crc = hfs_crc32c(g_work + 8, chunk);
            g_work[0] = (u8)crc; g_work[1] = (u8)(crc >> 8); g_work[2] = (u8)(crc >> 16); g_work[3] = (u8)(crc >> 24);
            g_work[4] = (u8)chunk; g_work[5] = (u8)(chunk >> 8); g_work[6] = (u8)(chunk >> 16); g_work[7] = (u8)(chunk >> 24);
        } else {
            u64 done = b * HFS_BLOCK_SIZE;
            u32 chunk = (len - done > HFS_BLOCK_SIZE) ? HFS_BLOCK_SIZE : (u32)(len - done);
            for (u32 i = 0; i < chunk; i++) g_work[i] = (u8)data[done + i];
        }
        if (write_block(phys + b, g_work) != 0) return -1;
    }
    /* inode */
    hfs_inode_t in;
    for (u32 i = 0; i < sizeof(in); i++) ((u8 *)&in)[i] = 0;
    in.mode = (u16)(HFS_S_IFREG | (mode & 0777u));
    in.uid = uid;
    in.gid = gid;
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
    /* dirent into the parent directory (grows the dir if full) */
    if (dir_insert_entry_grow(par_ino, &par, base, nlen, 1, ino) != 0) return -1;
    /* bitmaps + superblock free counts */
    if (bm_set(g_sb.inode_bitmap_start, ino) != 0) return -1;
    for (u64 b = 0; b < nblocks; b++)
        if (bm_set(g_sb.block_bitmap_start, phys + b) != 0) return -1;
    if (g_sb.free_inodes > 0) g_sb.free_inodes--;
    if (g_sb.free_blocks >= nblocks) g_sb.free_blocks -= nblocks;
    hfs_copy(g_sb_blk, &g_sb, sizeof(g_sb));
    if (jwrite(1, g_sb_blk) != 0) return -1;
    return 0;
}

int hfs_mkfile(const char *name, const char *data, u32 len) {
    return hfs_create_file(name, (const u8 *)data, len, 0644, 0, 0);
}

int hfs_create_empty(const char *path, u32 mode, u32 uid, u32 gid) {
    return hfs_create_file(path, 0, 0, mode, uid, gid);
}

int hfs_cat(const char *name) {
    hfs_inode_t in;
    if (hfs_lookup(name, &in, 0) != 0) return -2;
    if ((in.mode & HFS_MODE_MASK) == HFS_S_IFDIR) return -2;
    int crc_on = (g_sb.features & HFS_FEAT_CRC32C) != 0;
    u64 remaining = in.size;
    for (u32 e = 0; e < in.extent_count && remaining > 0; e++) {
        hfs_extent_t *ex = &in.extents[e];
        for (u64 b = 0; b < ex->length && remaining > 0; b++) {
            if (read_block(ex->physical_block + b, g_blk_a) != 0) return -1;
            if (crc_on) {
                u32 want = (u32)g_blk_a[0] | ((u32)g_blk_a[1] << 8) | ((u32)g_blk_a[2] << 16) | ((u32)g_blk_a[3] << 24);
                u32 dlen = (u32)g_blk_a[4] | ((u32)g_blk_a[5] << 8) | ((u32)g_blk_a[6] << 16) | ((u32)g_blk_a[7] << 24);
                if (dlen > 4088) dlen = 4088;
                if (hfs_crc32c(g_blk_a + 8, dlen) != want) {
                    ser_puts("[hfs] CRC MISMATCH\n");
                    return -10;
                }
                u32 chunk = remaining > dlen ? dlen : (u32)remaining;
                for (u32 i = 0; i < chunk; i++) ser_putc((char)g_blk_a[8 + i]);
                remaining -= chunk;
            } else {
                u32 chunk = remaining > HFS_BLOCK_SIZE ? HFS_BLOCK_SIZE : (u32)remaining;
                for (u32 i = 0; i < chunk; i++) ser_putc((char)g_blk_a[i]);
                remaining -= chunk;
            }
        }
    }
    ser_putc('\n');
    return 0;
}

/* ---- VFS-facing read helpers (flat root namespace) ---- */

static int hfs_find(const char *name, hfs_inode_t *out, u64 *ino_out) {
    if (!name) return -1;
    return hfs_lookup(name, out, ino_out);
}

static int hfs_find_inode(const char *name, hfs_inode_t *out) {
    return hfs_find(name, out, 0);
}

int hfs_stat(const char *name, u32 *mode, u32 *uid, u32 *gid) {
    hfs_inode_t in;
    if (hfs_find(name, &in, 0) != 0) return -1;
    if (mode) *mode = in.mode;
    if (uid) *uid = in.uid;
    if (gid) *gid = in.gid;
    return 0;
}

int hfs_chmod(const char *name, u32 mode) {
    hfs_inode_t in;
    u64 ino = 0;
    if (hfs_find(name, &in, &ino) != 0) return -1;
    in.mode = (u16)((in.mode & HFS_MODE_MASK) | (mode & 0777u));
    return write_inode(ino, &in);
}

int hfs_chown(const char *name, u32 uid, u32 gid) {
    hfs_inode_t in;
    u64 ino = 0;
    if (hfs_find(name, &in, &ino) != 0) return -1;
    in.uid = uid;
    in.gid = gid;
    return write_inode(ino, &in);
}

u32 hfs_file_size(const char *name) {
    hfs_inode_t in;
    if (hfs_find_inode(name, &in) != 0) return 0;
    if ((in.mode & HFS_MODE_MASK) == HFS_S_IFDIR) return 0;
    return (u32)in.size;
}

int hfs_read_file(const char *name, u8 *buf, u32 offset, u32 size) {
    hfs_inode_t in;
    if (hfs_find_inode(name, &in) != 0) return -1;
    if (offset >= in.size) return 0;
    int crc_on = (g_sb.features & HFS_FEAT_CRC32C) != 0;
    u32 want = size;
    u32 avail = (u32)(in.size - offset);
    if (want > avail) want = avail;
    u32 done = 0;
    for (u32 e = 0; e < in.extent_count && done < want; e++) {
        hfs_extent_t *ex = &in.extents[e];
        for (u64 b = 0; b < ex->length && done < want; b++) {
            u64 logical_byte = (ex->logical_block + b) * (crc_on ? 4088u : HFS_BLOCK_SIZE);
            if (logical_byte + (crc_on ? 4088u : HFS_BLOCK_SIZE) <= offset) continue;
            if (read_block(ex->physical_block + b, g_blk_a) != 0) return -1;
            const u8 *src = g_blk_a;
            u32 src_off = 0;
            u32 blk_data_len = HFS_BLOCK_SIZE;
            if (crc_on) {
                u32 want_crc = (u32)g_blk_a[0] | ((u32)g_blk_a[1] << 8) | ((u32)g_blk_a[2] << 16) | ((u32)g_blk_a[3] << 24);
                u32 dlen = (u32)g_blk_a[4] | ((u32)g_blk_a[5] << 8) | ((u32)g_blk_a[6] << 16) | ((u32)g_blk_a[7] << 24);
                if (dlen > 4088) dlen = 4088;
                if (hfs_crc32c(g_blk_a + 8, dlen) != want_crc) return -10;
                src = g_blk_a + 8;
                blk_data_len = dlen;
            }
            u64 byte_pos = logical_byte;
            if (byte_pos + blk_data_len <= offset) continue;
            if (byte_pos < offset) {
                src_off = (u32)(offset - byte_pos);
            }
            u32 chunk = blk_data_len - src_off;
            if (chunk > want - done) chunk = want - done;
            for (u32 i = 0; i < chunk; i++) buf[done + i] = src[src_off + i];
            done += chunk;
        }
    }
    return (int)done;
}

/* Remove a file from the flat root directory, free its data blocks and
 * its inode, then compact the dirent list (it must stay contiguous). */
/* Free an inode's data blocks and inode bit, adjust sb free counts. */
static int free_inode_blocks(const hfs_inode_t *in, u64 ino) {
    u32 ec = in->extent_count;
    if (ec > HFS_MAX_EXTENTS) ec = HFS_MAX_EXTENTS;
    for (u32 e = 0; e < ec; e++) {
        const hfs_extent_t *ex = &in->extents[e];
        for (u64 b = 0; b < ex->length; b++)
            if (bm_clear(g_sb.block_bitmap_start, ex->physical_block + b) != 0)
                return -1;
    }
    if (bm_clear(g_sb.inode_bitmap_start, ino) != 0) return -1;
    if (g_sb.free_inodes < g_sb.total_inodes) g_sb.free_inodes++;
    if (g_sb.free_blocks + in->blocks_allocated <= g_sb.total_blocks)
        g_sb.free_blocks += in->blocks_allocated;
    return 0;
}

static int sb_flush(void) {
    hfs_copy(g_sb_blk, &g_sb, sizeof(g_sb));
    return jwrite(1, g_sb_blk);
}

int hfs_unlink(const char *name) {
    if (!g_mounted && hfs_mount(HFS_BASE_LBA) != 0) return -1;
    char parent[128];
    const char *base;
    u32 blen;
    if (split_path(name, parent, sizeof(parent), &base, &blen) != 0) return -1;
    hfs_inode_t par;
    if (hfs_lookup(parent, &par, 0) != 0) return -1;
    if ((par.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -1;
    dir_scan_t r;
    if (dir_scan(&par, base, blen, &r) != 0 || !r.found) return -2;

    hfs_inode_t in;
    if (read_inode(r.ino, &in) != 0) return -1;
    if ((in.mode & HFS_MODE_MASK) == HFS_S_IFDIR) return -3;

    if (dir_remove_slot(&par, r.blk, r.slot) != 0) return -1;
    if (free_inode_blocks(&in, r.ino) != 0) return -1;
    return sb_flush();
}

int hfs_mkdir(const char *path, u32 mode, u32 uid, u32 gid) {
    if (!g_mounted && hfs_mount(HFS_BASE_LBA) != 0) return -1;
    char parent[128];
    const char *base;
    u32 blen;
    if (split_path(path, parent, sizeof(parent), &base, &blen) != 0) return -2;
    hfs_inode_t par;
    u64 par_ino;
    if (hfs_lookup(parent, &par, &par_ino) != 0) return -1;
    if ((par.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -3;
    dir_scan_t sr;
    if (dir_scan(&par, base, blen, &sr) != 0) return -1;
    if (sr.found) return -3;

    u64 ino = 0;
    int found = 0;
    for (u64 i = 0; i < g_sb.total_inodes; i++) {
        int b = bm_test(g_sb.inode_bitmap_start, i);
        if (b < 0) return -1;
        if (!b) { ino = i; found = 1; break; }
    }
    if (!found) return -5;

    u64 skip[16];
    u32 nskip = collect_dir_blocks(&par, skip, 16);
    u64 phys = 0;
    if (alloc_run(1, skip, nskip, &phys) != 0) return -6;

    hfs_inode_t in;
    for (u32 i = 0; i < sizeof(in); i++) ((u8 *)&in)[i] = 0;
    in.mode = (u16)(HFS_S_IFDIR | (mode & 0777u));
    in.uid = uid;
    in.gid = gid;
    in.links_count = 2;
    in.size = HFS_BLOCK_SIZE;
    in.blocks_allocated = 1;
    in.extent_count = 1;
    in.extents[0].logical_block = 0;
    in.extents[0].physical_block = phys;
    in.extents[0].length = 1;
    if (write_inode(ino, &in) != 0) return -1;

    /* dir block with "." and ".." */
    for (u32 i = 0; i < HFS_BLOCK_SIZE; i++) g_work[i] = 0;
    {
        hfs_dirent_t de;
        for (u32 i = 0; i < sizeof(de); i++) ((u8 *)&de)[i] = 0;
        de.inode = ino;
        de.name_len = 1;
        de.type = 2;
        de.name[0] = '.';
        hfs_copy(g_work, &de, sizeof(de));
        for (u32 i = 0; i < sizeof(de); i++) ((u8 *)&de)[i] = 0;
        de.inode = par_ino;
        de.name_len = 2;
        de.type = 2;
        de.name[0] = '.';
        de.name[1] = '.';
        hfs_copy(g_work + HFS_DIRENT_SIZE, &de, sizeof(de));
    }
    if (write_block(phys, g_work) != 0) return -1;

    if (dir_insert_entry_grow(par_ino, &par, base, blen, 2, ino) != 0) return -1;
    if (bm_set(g_sb.inode_bitmap_start, ino) != 0) return -1;
    if (bm_set(g_sb.block_bitmap_start, phys) != 0) return -1;
    if (g_sb.free_inodes > 0) g_sb.free_inodes--;
    if (g_sb.free_blocks > 0) g_sb.free_blocks--;
    return sb_flush();
}

int hfs_rmdir(const char *path) {
    if (!g_mounted && hfs_mount(HFS_BASE_LBA) != 0) return -1;
    char parent[128];
    const char *base;
    u32 blen;
    if (split_path(path, parent, sizeof(parent), &base, &blen) != 0) return -1;
    hfs_inode_t par;
    if (hfs_lookup(parent, &par, 0) != 0) return -1;
    if ((par.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -1;
    dir_scan_t r;
    if (dir_scan(&par, base, blen, &r) != 0 || !r.found) return -2;
    if (r.ino == g_sb.root_inode) return -3;

    hfs_inode_t in;
    if (read_inode(r.ino, &in) != 0) return -1;
    if ((in.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -3;

    /* must be empty apart from "." and ".." */
    u64 nb = dir_nblocks(&in);
    for (u64 b = 0; b < nb; b++) {
        u64 phys;
        if (dir_phys(&in, b, &phys) != 0) return -1;
        if (read_block(phys, g_ls_blk) != 0) return -1;
        for (u64 s = 0; s < DIR_SLOTS_PER_BLOCK; s++) {
            hfs_dirent_t de;
            hfs_copy(&de, g_ls_blk + s * HFS_DIRENT_SIZE, sizeof(de));
            if (de.inode == 0) break;
            if (de.name_len == 1 && de.name[0] == '.') continue;
            if (de.name_len == 2 && de.name[0] == '.' && de.name[1] == '.') continue;
            return -4; /* not empty */
        }
    }

    if (dir_remove_slot(&par, r.blk, r.slot) != 0) return -1;
    if (free_inode_blocks(&in, r.ino) != 0) return -1;
    return sb_flush();
}

static int path_inside(const char *dir, const char *p) {
    while (*dir == '/') dir++;
    while (*p == '/') p++;
    u32 i = 0;
    while (dir[i] && dir[i] == p[i]) i++;
    return dir[i] == 0 && p[i] == '/';
}

int hfs_rename(const char *oldpath, const char *newpath) {
    if (!g_mounted && hfs_mount(HFS_BASE_LBA) != 0) return -1;
    char opar[128], npar[128];
    const char *obase, *nbase;
    u32 olen, nlen;
    if (split_path(oldpath, opar, sizeof(opar), &obase, &olen) != 0) return -1;
    if (split_path(newpath, npar, sizeof(npar), &nbase, &nlen) != 0) return -1;

    hfs_inode_t opinode, npinode, oinode;
    u64 oino_par, nino_par;
    if (hfs_lookup(opar, &opinode, &oino_par) != 0) return -1;
    if ((opinode.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -1;
    dir_scan_t r;
    if (dir_scan(&opinode, obase, olen, &r) != 0 || !r.found) return -2;
    if (read_inode(r.ino, &oinode) != 0) return -1;
    if (hfs_lookup(npar, &npinode, &nino_par) != 0) return -1;
    if ((npinode.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -1;
    dir_scan_t nr;
    if (dir_scan(&npinode, nbase, nlen, &nr) != 0) return -1;
    if (nr.found) return -2;

    int isdir = ((oinode.mode & HFS_MODE_MASK) == HFS_S_IFDIR);
    if (isdir && path_inside(oldpath, newpath)) return -10;

    if (oino_par == nino_par) {
        /* rename in place: rewrite the name in its slot */
        u64 phys;
        if (dir_phys(&opinode, r.blk, &phys) != 0) return -1;
        if (read_block(phys, g_ls_blk) != 0) return -1;
        hfs_dirent_t de;
        hfs_copy(&de, g_ls_blk + r.slot * HFS_DIRENT_SIZE, sizeof(de));
        for (u32 i = 0; i < HFS_NAME_MAX; i++) de.name[i] = 0;
        de.name_len = nlen;
        for (u32 i = 0; i < nlen; i++) de.name[i] = nbase[i];
        hfs_copy(g_ls_blk + r.slot * HFS_DIRENT_SIZE, &de, sizeof(de));
        return jwrite(phys, g_ls_blk);
    }

    if (dir_insert_entry_grow(nino_par, &npinode, nbase, nlen, r.type, r.ino) != 0) return -1;
    if (dir_remove_slot(&opinode, r.blk, r.slot) != 0) return -1;
    if (isdir) {
        dir_scan_t dr;
        if (dir_scan(&oinode, "..", 2, &dr) == 0 && dr.found) {
            u64 phys;
            if (dir_phys(&oinode, dr.blk, &phys) == 0 &&
                read_block(phys, g_ls_blk) == 0) {
                hfs_dirent_t de;
                hfs_copy(&de, g_ls_blk + dr.slot * HFS_DIRENT_SIZE, sizeof(de));
                de.inode = nino_par;
                hfs_copy(g_ls_blk + dr.slot * HFS_DIRENT_SIZE, &de, sizeof(de));
                jwrite(phys, g_ls_blk);
            }
        }
    }
    return 0;
}

/* Create or overwrite a file.  HFS is currently the only writable
 * backend with real metadata, so callers use this for package payloads
 * and the package database. */
int hfs_write_file_mode(const char *path, const u8 *data, u32 len,
                        u32 mode, u32 uid, u32 gid) {
    hfs_inode_t in;
    if (hfs_find(path, &in, 0) == 0) {
        if ((in.mode & HFS_MODE_MASK) == HFS_S_IFDIR) return -3;
        if (hfs_unlink(path) != 0) return -1;
    }
    return hfs_create_file(path, data, len, mode, uid, gid);
}

int hfs_write_file(const char *name, const u8 *data, u32 len) {
    return hfs_write_file_mode(name, data, len, 0644, 0, 0);
}

/* Iterate the flat root directory.  The callback receives a NUL-terminated
 * name (at most HFS_NAME_MAX) and the inode metadata. */
int hfs_readdir(const char *path, hfs_dir_cb_t cb, void *ctx) {
    if (!cb) return -1;
    hfs_inode_t dir;
    if (hfs_lookup(path ? path : "", &dir, 0) != 0) return -1;
    if ((dir.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -1;
    int n = 0;
    u64 nb = dir_nblocks(&dir);
    for (u64 b = 0; b < nb; b++) {
        u64 phys;
        if (dir_phys(&dir, b, &phys) != 0) return -1;
        if (read_block(phys, g_ls_blk) != 0) return -1;
        for (u64 s = 0; s < DIR_SLOTS_PER_BLOCK; s++) {
            hfs_dirent_t de;
            hfs_copy(&de, g_ls_blk + s * HFS_DIRENT_SIZE, sizeof(de));
            if (de.inode == 0) return n;
            char name[HFS_NAME_MAX + 1];
            u32 nl = de.name_len;
            if (nl > HFS_NAME_MAX) nl = HFS_NAME_MAX;
            for (u32 i = 0; i < nl; i++) name[i] = de.name[i];
            name[nl] = 0;
            u64 size = 0;
            u32 mode = 0;
            hfs_inode_t fi;
            if (read_inode(de.inode, &fi) == 0) {
                size = fi.size;
                mode = fi.mode & HFS_MODE_MASK;
            }
            cb(name, de.type, size, mode, ctx);
            n++;
        }
    }
    return n;
}

