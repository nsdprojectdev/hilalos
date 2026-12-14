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
    int crc_on = (g_sb.features & HFS_FEAT_CRC32C) != 0;
    u64 nblocks = crc_on ? ((len + 4087) / 4088) : ((len + HFS_BLOCK_SIZE - 1) / HFS_BLOCK_SIZE);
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
        if (jwrite(dir_phys, g_ls_blk) != 0) return -1;
    }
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
    if (!g_mounted && hfs_mount(HFS_BASE_LBA) != 0) return -1;
    if (!name) return -1;
    if (name[0] == 0) { /* root directory */
        if (read_inode(g_sb.root_inode, out) != 0) return -1;
        if (ino_out) *ino_out = g_sb.root_inode;
        return 0;
    }
    u32 nlen = 0;
    while (name[nlen]) nlen++;
    if (nlen > HFS_NAME_MAX) return -1;
    hfs_inode_t root;
    u64 dir_phys;
    if (root_dir_block(&root, &dir_phys) != 0) return -1;
    for (u32 off = 0; off + HFS_DIRENT_SIZE <= HFS_BLOCK_SIZE; off += HFS_DIRENT_SIZE) {
        hfs_dirent_t de;
        hfs_copy(&de, g_ls_blk + off, sizeof(de));
        if (de.inode == 0) return -1;
        if (de.name_len != nlen) continue;
        int eq = 1;
        for (u32 i = 0; i < nlen; i++) if (de.name[i] != name[i]) eq = 0;
        if (eq) {
            if (ino_out) *ino_out = de.inode;
            return read_inode(de.inode, out);
        }
    }
    return -1;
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
int hfs_unlink(const char *name) {
    if (!g_mounted && hfs_mount(HFS_BASE_LBA) != 0) return -1;
    if (!name || name[0] == 0) return -1;
    u32 nlen = 0;
    while (name[nlen]) nlen++;
    if (nlen > HFS_NAME_MAX) return -1;

    hfs_inode_t root;
    u64 dir_phys;
    if (root_dir_block(&root, &dir_phys) != 0) return -1;

    int slot = -1;
    u64 ino = 0;
    int maxslot = (int)(HFS_BLOCK_SIZE / HFS_DIRENT_SIZE);
    for (u32 off = 0; off + HFS_DIRENT_SIZE <= HFS_BLOCK_SIZE; off += HFS_DIRENT_SIZE) {
        hfs_dirent_t de;
        hfs_copy(&de, g_ls_blk + off, sizeof(de));
        if (de.inode == 0) break;
        if (de.name_len != nlen) continue;
        int eq = 1;
        for (u32 i = 0; i < nlen; i++) if (de.name[i] != name[i]) eq = 0;
        if (eq) { slot = (int)(off / HFS_DIRENT_SIZE); ino = de.inode; break; }
    }
    if (slot < 0) return -2;

    hfs_inode_t in;
    if (read_inode(ino, &in) != 0) return -1;
    if ((in.mode & HFS_MODE_MASK) == HFS_S_IFDIR) return -3;

    for (u32 e = 0; e < in.extent_count; e++) {
        hfs_extent_t *ex = &in.extents[e];
        for (u64 b = 0; b < ex->length; b++) {
            if (bm_clear(g_sb.block_bitmap_start, ex->physical_block + b) != 0)
                return -1;
        }
    }
    if (bm_clear(g_sb.inode_bitmap_start, ino) != 0) return -1;

    /* Shift later dirents down, then zero the final slot.  g_ls_blk still
     * holds the root directory block from root_dir_block(). */
    for (int s = slot; s < maxslot - 1; s++) {
        hfs_dirent_t nxt;
        hfs_copy(&nxt, g_ls_blk + (u32)(s + 1) * HFS_DIRENT_SIZE, sizeof(nxt));
        hfs_copy(g_ls_blk + (u32)s * HFS_DIRENT_SIZE, &nxt, sizeof(nxt));
        if (nxt.inode == 0) break;
    }
    {
        hfs_dirent_t zero;
        for (u32 i = 0; i < sizeof(zero); i++) ((u8 *)&zero)[i] = 0;
        hfs_copy(g_ls_blk + (u32)(maxslot - 1) * HFS_DIRENT_SIZE, &zero, sizeof(zero));
    }
    if (jwrite(dir_phys, g_ls_blk) != 0) return -1;

    if (g_sb.free_inodes < g_sb.total_inodes) g_sb.free_inodes++;
    if (g_sb.free_blocks + in.blocks_allocated <= g_sb.total_blocks)
        g_sb.free_blocks += in.blocks_allocated;
    hfs_copy(g_sb_blk, &g_sb, sizeof(g_sb));
    if (jwrite(1, g_sb_blk) != 0) return -1;
    return 0;
}

/* Create or overwrite a file.  HFS is currently the only writable
 * backend with real metadata, so callers use this for package payloads
 * and the package database. */
int hfs_write_file(const char *name, const u8 *data, u32 len) {
    hfs_inode_t in;
    if (hfs_find(name, &in, 0) == 0) {
        if ((in.mode & HFS_MODE_MASK) == HFS_S_IFDIR) return -3;
        if (hfs_unlink(name) != 0) return -1;
    }
    return hfs_mkfile(name, (const char *)data, len);
}

/* Iterate the flat root directory.  The callback receives a NUL-terminated
 * name (at most HFS_NAME_MAX) and the inode metadata. */
int hfs_readdir(hfs_dir_cb_t cb, void *ctx) {
    if (!cb) return -1;
    if (!g_mounted && hfs_mount(HFS_BASE_LBA) != 0) return -1;
    hfs_inode_t root;
    if (read_inode(g_sb.root_inode, &root) != 0) return -1;
    if ((root.mode & HFS_MODE_MASK) != HFS_S_IFDIR) return -1;
    int n = 0;
    u64 total = root.size;
    for (u32 e = 0; e < root.extent_count; e++) {
        hfs_extent_t *ex = &root.extents[e];
        for (u64 b = 0; b < ex->length; b++) {
            u64 logical_off = (ex->logical_block + b) * HFS_BLOCK_SIZE;
            if (logical_off >= total) break;
            if (read_block(ex->physical_block + b, g_ls_blk) != 0) return -1;
            u64 block_bytes = total - logical_off;
            if (block_bytes > HFS_BLOCK_SIZE) block_bytes = HFS_BLOCK_SIZE;
            for (u64 off = 0; off + HFS_DIRENT_SIZE <= block_bytes; off += HFS_DIRENT_SIZE) {
                hfs_dirent_t de;
                hfs_copy(&de, g_ls_blk + off, sizeof(de));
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
                    mode = fi.mode;
                }
                cb(name, de.type, size, mode, ctx);
                n++;
            }
        }
    }
    return n;
}

