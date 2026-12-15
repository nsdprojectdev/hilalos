#include "fat32.h"
#include "ata.h"
#include "io.h"
#include "part.h"

fat32_fs_t fat32_fs;

#pragma pack(push, 1)
typedef struct {
    u8  jmp[3];
    u8  oem[8];
    u16 bytes_per_sector;
    u8  sectors_per_cluster;
    u16 reserved_sectors;
    u8  fat_count;
    u16 root_entries;
    u16 total_sectors_16;
    u8  media_descriptor;
    u16 fat_size_16;
    u16 sectors_per_track;
    u16 head_count;
    u32 hidden_sectors;
    u32 total_sectors_32;
    u32 fat_size_32;
    u16 ext_flags;
    u16 fs_version;
    u32 root_cluster;
    u16 fs_info;
    u16 backup_boot;
    u8  reserved[12];
    u8  drive_number;
    u8  reserved1;
    u8  boot_signature;
    u32 volume_id;
    u8  volume_label[11];
    u8  fs_type[8];
} BPB;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
    u8  name[11];
    u8  attr;
    u8  nt_reserved;
    u8  tenths;
    u16 create_time;
    u16 create_date;
    u16 access_date;
    u16 cluster_hi;
    u16 mod_time;
    u16 mod_date;
    u16 cluster_lo;
    u32 size;
} DirEntry;
#pragma pack(pop)

static BPB bpb;
static u32 first_data_sector;
static u32 part_lba;

static int s_tolower(int c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    return c;
}

static int s_strcmp(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static void fat_name_to_lfn(char *out, const u8 *shortname) {
    int oi = 0;
    for (int i = 0; i < 8; i++) {
        if (shortname[i] == ' ') break;
        out[oi++] = s_tolower(shortname[i]);
    }
    if (shortname[8] != ' ') {
        out[oi++] = '.';
        for (int i = 8; i < 11; i++) {
            if (shortname[i] == ' ') break;
            out[oi++] = s_tolower(shortname[i]);
        }
    }
    out[oi] = 0;
}

static u32 cluster_to_sector(u32 cluster) {
    return part_lba + first_data_sector + (cluster - 2) * bpb.sectors_per_cluster;
}

static u32 read_fat_entry(u32 cluster) {
    u32 fat_offset = cluster * 4;
    u32 fat_sector = bpb.reserved_sectors + (fat_offset / bpb.bytes_per_sector);
    u32 byte_offset = fat_offset % bpb.bytes_per_sector;
    u8 buf[512];
    if (ata_read_sectors(part_lba + fat_sector, 1, buf)) return 0;
    u32 val = *(u32*)(buf + byte_offset) & 0x0FFFFFFF;
    return val;
}

static int init_bpb(u8 *buf) {
    for (int i = 0; i < (int)sizeof(BPB); i++) ((u8*)&bpb)[i] = buf[i];
    if (bpb.bytes_per_sector != 512) return -1;
    if (bpb.sectors_per_cluster == 0) return -1;

    u32 root_dir_sectors_count = ((bpb.root_entries * 32) + bpb.bytes_per_sector - 1) / bpb.bytes_per_sector;
    first_data_sector = bpb.reserved_sectors + (bpb.fat_count * bpb.fat_size_32) + root_dir_sectors_count;

    u32 current_cluster = bpb.root_cluster;
    u32 file_idx = 0;

    while (current_cluster >= 2 && current_cluster < 0x0FFFFFF8 && file_idx < FAT32_MAX_FILES) {
        u32 sector = cluster_to_sector(current_cluster);
        for (u32 s = 0; s < bpb.sectors_per_cluster && file_idx < FAT32_MAX_FILES; s++) {
            if (ata_read_sectors(sector + s, 1, buf)) break;
            for (int off = 0; off < 512 && file_idx < FAT32_MAX_FILES; off += 32) {
                DirEntry *de = (DirEntry*)(buf + off);
                if (de->name[0] == 0x00) return 0;  /* empty root directory is a valid FAT32 volume */
                if (de->name[0] == 0xE5) continue;
                if (de->attr == 0x0F) continue;
                if (de->attr & 0x08) continue;
                u32 cluster = ((u32)de->cluster_hi << 16) | de->cluster_lo;
                fat32_file_t *f = &fat32_fs.files[fat32_fs.count];
                fat_name_to_lfn(f->name, de->name);
                f->size = de->size;
                f->first_cluster = cluster;
                f->is_dir = (de->attr & 0x10) ? 1 : 0;
                fat32_fs.count++;
            }
        }
        current_cluster = read_fat_entry(current_cluster);
    }
    return 0;  /* empty root directory is a valid FAT32 volume */
}

int fat32_init(void) {
    fat32_fs.count = 0;

    // Initialize partition table if not already done
    if (g_partitions.count == 0) {
        if (part_init() < 0) return -1;
    }

    // Find FAT32 partition (MBR types 0x0B, 0x0C, 0xEF ESP)
    int idx = part_find_by_type(0x0C);
    if (idx < 0) idx = part_find_by_type(0x0B);
    if (idx < 0) idx = part_find_by_type(0xEF);
    // Also check GPT ESP GUID for UEFI
    if (idx < 0) {
        const u8 esp_guid[16] = {0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,
                                 0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b};
        idx = part_find_by_guid(esp_guid);
    }
    if (idx < 0) return -1;

    part_lba = g_partitions.entries[idx].lba_start;
    u8 buf[512];
    if (ata_read_sectors(part_lba, 1, buf)) return -1;
    return init_bpb(buf);
}

static int name_match(const char *name, DirEntry *de);
static u32 path_parent(const char *name, const char **base);

/* Cache names are lowercased by fat_name_to_lfn; user-supplied
 * names keep their case ("TEST.TXT"), so root-cache lookup must
 * compare case-insensitively. */
static int name_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == *b;
}

static fat32_file_t *find_file(const char *name) {
    const char *base = name;
    u32 parent = path_parent(name, &base);
    if (!parent || !*base) return 0;
    if (parent == bpb.root_cluster) {
        for (u32 i = 0; i < fat32_fs.count; i++) {
            if (name_eq_ci(fat32_fs.files[i].name, name))
                return &fat32_fs.files[i];
        }
        return 0;
    }
    static fat32_file_t tmp;
    u32 c = parent;
    u8 buf[512];
    while (c >= 2 && c < 0x0FFFFFF8) {
        u32 base_sector = cluster_to_sector(c);
        for (u32 s = 0; s < bpb.sectors_per_cluster; s++) {
            if (ata_read_sectors(base_sector + s, 1, buf)) return 0;
            for (int off = 0; off < 512; off += 32) {
                DirEntry *de = (DirEntry*)(buf + off);
                if (de->name[0] == 0x00) return 0;
                if (de->name[0] == 0xE5) continue;
                if (de->attr == 0x0F) continue;
                if (de->attr & 0x08) continue;
                if (!name_match(base, de)) continue;
                fat_name_to_lfn(tmp.name, de->name);
                tmp.size = de->size;
                tmp.first_cluster = ((u32)de->cluster_hi << 16) | de->cluster_lo;
                tmp.is_dir = (de->attr & 0x10) ? 1 : 0;
                return &tmp;
            }
        }
        c = read_fat_entry(c);
    }
    return 0;
}

int fat32_read_file(const char *name, u8 *buf, u32 offset, u32 size) {
    fat32_file_t *f = find_file(name);
    if (!f) return -1;
    if (f->is_dir) return -1;
    if (offset >= f->size) return 0;
    if (size > f->size - offset) size = f->size - offset;

    u32 cluster = f->first_cluster;
    u32 skip = offset;
    u32 written = 0;

    while (cluster >= 2 && cluster < 0x0FFFFFF8 && written < size) {
        u32 sector = cluster_to_sector(cluster);
        u8 tmp[512];
        for (u32 s = 0; s < bpb.sectors_per_cluster && written < size; s++) {
            if (ata_read_sectors(sector + s, 1, tmp)) break;
            u32 chunk_start = 0;
            if (skip > 0) {
                if (skip >= 512) { skip -= 512; continue; }
                chunk_start = skip;
                skip = 0;
            }
            u32 chunk = 512 - chunk_start;
            if (chunk > size - written) chunk = size - written;
            for (u32 i = 0; i < chunk; i++) buf[written++] = tmp[chunk_start + i];
        }
        cluster = read_fat_entry(cluster);
    }
    return written;
}

u32 fat32_file_size(const char *name) {
    fat32_file_t *f = find_file(name);
    return f ? f->size : 0;
}

int fat32_exists(const char *name) {
    return find_file(name) != 0;
}

static int write_fat_entry(u32 cluster, u32 value) {
    value &= 0x0FFFFFFF;
    u32 fat_offset = cluster * 4;
    u32 fat_sector_off = fat_offset / bpb.bytes_per_sector;
    u32 byte_offset = fat_offset % bpb.bytes_per_sector;
    u8 buf[512];
    for (u32 copy = 0; copy < bpb.fat_count; copy++) {
        u32 sector = part_lba + bpb.reserved_sectors + copy * bpb.fat_size_32 + fat_sector_off;
        if (ata_read_sectors(sector, 1, buf)) return -1;
        *(u32*)(buf + byte_offset) = (*(u32*)(buf + byte_offset) & 0xF0000000) | value;
        if (ata_write_sectors(sector, 1, buf)) return -1;
    }
    return 0;
}

static u32 alloc_cluster(void) {
    u32 total_clusters = (bpb.fat_size_32 * bpb.bytes_per_sector) / 4;
    for (u32 c = 2; c < total_clusters; c++) {
        u32 val = read_fat_entry(c);
        if (val == 0) {
            if (write_fat_entry(c, 0x0FFFFFFF)) return 0;
            return c;
        }
    }
    return 0;
}

static int free_chain(u32 first_cluster) {
    u32 cluster = first_cluster;
    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        u32 next = read_fat_entry(cluster);
        if (write_fat_entry(cluster, 0)) return -1;
        cluster = next;
    }
    return 0;
}

static void gen_shortname(const char *name, u8 *shortname) {
    for (int i = 0; i < 11; i++) shortname[i] = ' ';
    int len = 0;
    while (name[len]) len++;
    int dot_pos = -1;
    for (int i = len - 1; i >= 0; i--) {
        if (name[i] == '.') { dot_pos = i; break; }
    }
    int name_end = (dot_pos >= 0) ? dot_pos : len;
    int ext_start = (dot_pos >= 0) ? dot_pos + 1 : len;
    int si = 0;
    for (int ni = 0; ni < name_end && si < 8; ni++) {
        char c = name[ni];
        if (c >= 'a' && c <= 'z') c -= 32;
        shortname[si++] = c;
    }
    si = 8;
    for (int ni = ext_start; ni < len && si < 11; ni++) {
        char c = name[ni];
        if (c >= 'a' && c <= 'z') c -= 32;
        shortname[si++] = c;
    }
}

static int name_match(const char *name, DirEntry *de) {
    u8 sn[11];
    gen_shortname(name, sn);
    int match = 1;
    for (int i = 0; i < 11; i++) {
        if (de->name[i] != sn[i]) { match = 0; break; }
    }
    if (!match) {
        char lfn[64];
        fat_name_to_lfn(lfn, de->name);
        const char *a = name;
        const char *b = lfn;
        match = 1;
        while (*a && *b) { if (*a++ != *b++) { match = 0; break; } }
        if (match && (*a || *b)) match = 0;
    }
    return match;
}

static u32 scan_dir_for_dir(u32 dir_cluster, const char *name) {
    u32 c = dir_cluster;
    u8 buf[512];
    while (c >= 2 && c < 0x0FFFFFF8) {
        u32 base_sector = cluster_to_sector(c);
        for (u32 s = 0; s < bpb.sectors_per_cluster; s++) {
            if (ata_read_sectors(base_sector + s, 1, buf)) return 0;
            for (int off = 0; off < 512; off += 32) {
                DirEntry *de = (DirEntry*)(buf + off);
                if (de->name[0] == 0x00) return 0;
                if (de->name[0] == 0xE5) continue;
                if (de->attr == 0x0F) continue;
                if (de->attr & 0x08) continue;
                if (!(de->attr & 0x10)) continue;
                if (name_match(name, de))
                    return ((u32)de->cluster_hi << 16) | de->cluster_lo;
            }
        }
        c = read_fat_entry(c);
    }
    return 0;
}

static u32 resolve_parent(const char *name, const char **base_out) {
    u32 cur = bpb.root_cluster;
    const char *p = name;
    char comp[64];
    for (;;) {
        const char *slash = 0;
        for (const char *q = p; *q; q++) { if (*q == '/') { slash = q; break; } }
        if (!slash) { *base_out = p; return cur; }
        int n = (int)(slash - p);
        if (n <= 0 || n >= (int)sizeof(comp)) return 0;
        for (int i = 0; i < n; i++) comp[i] = p[i];
        comp[n] = 0;
        u32 next = scan_dir_for_dir(cur, comp);
        if (!next) return 0;
        cur = next;
        p = slash + 1;
    }
}

static u32 path_parent(const char *name, const char **base) {
    *base = name;
    for (const char *p = name; *p; p++) {
        if (*p == '/') return resolve_parent(name, base);
    }
    return bpb.root_cluster;
}

static void rescan(void) {
    fat32_fs.count = 0;
    u32 current_cluster = bpb.root_cluster;
    while (current_cluster >= 2 && current_cluster < 0x0FFFFFF8 && fat32_fs.count < FAT32_MAX_FILES) {
        u32 sector = cluster_to_sector(current_cluster);
        u8 buf[512];
        for (u32 s = 0; s < bpb.sectors_per_cluster && fat32_fs.count < FAT32_MAX_FILES; s++) {
            if (ata_read_sectors(sector + s, 1, buf)) break;
            for (int off = 0; off < 512 && fat32_fs.count < FAT32_MAX_FILES; off += 32) {
                DirEntry *de = (DirEntry*)(buf + off);
                if (de->name[0] == 0x00) return;
                if (de->name[0] == 0xE5) continue;
                if (de->attr == 0x0F) continue;
                if (de->attr & 0x08) continue;
                u32 cluster = ((u32)de->cluster_hi << 16) | de->cluster_lo;
                fat32_file_t *f = &fat32_fs.files[fat32_fs.count];
                fat_name_to_lfn(f->name, de->name);
                f->size = de->size;
                f->first_cluster = cluster;
                f->is_dir = (de->attr & 0x10) ? 1 : 0;
                fat32_fs.count++;
            }
        }
        current_cluster = read_fat_entry(current_cluster);
    }
}

int fat32_create(const char *name, u8 is_dir) {
    const char *base = name;
    u32 parent = path_parent(name, &base);
    if (!parent || !*base) return -1;
    u8 shortname[11];
    gen_shortname(base, shortname);
    u32 cluster = parent;
    u32 prev_cluster = 0;
    u8 buf[512];
    int found = 0;
    while (cluster >= 2 && cluster < 0x0FFFFFF8 && !found) {
        u32 base_sector = cluster_to_sector(cluster);
        for (u32 s = 0; s < bpb.sectors_per_cluster && !found; s++) {
            if (ata_read_sectors(base_sector + s, 1, buf)) return -1;
            for (int off = 0; off < 512 && !found; off += 32) {
                DirEntry *de = (DirEntry*)(buf + off);
                if (de->name[0] != 0x00 && de->name[0] != 0xE5) continue;
                for (int i = 0; i < 11; i++) de->name[i] = shortname[i];
                de->attr = is_dir ? 0x10 : 0x20;
                de->nt_reserved = 0;
                de->tenths = 0;
                *(u16*)((u8*)de + 14) = 0;
                *(u16*)((u8*)de + 16) = 0;
                *(u16*)((u8*)de + 18) = 0;
                de->cluster_hi = 0;
                *(u16*)((u8*)de + 22) = 0;
                *(u16*)((u8*)de + 24) = 0;
                de->cluster_lo = 0;
                de->size = 0;
                if (de->name[0] == 0x00) {
                    de->name[0] = shortname[0];
                }
                if (ata_write_sectors(base_sector + s, 1, buf)) return -1;
                found = 1;
                if (is_dir) {
                    u32 dcluster = alloc_cluster();
                    if (dcluster) {
                        u8 dbuf[512] = {0};
                        DirEntry *dd = (DirEntry*)dbuf;
                        dd->name[0] = '.';
                        dd->attr = 0x10;
                        dd->cluster_lo = dcluster & 0xFFFF;
                        dd->cluster_hi = (dcluster >> 16) & 0xFFFF;
                        dd = (DirEntry*)(dbuf + 32);
                        dd->name[0] = '.';
                        dd->name[1] = '.';
                        dd->attr = 0x10;
                        u32 dsector = cluster_to_sector(dcluster);
                        ata_write_sectors(dsector, 1, dbuf);
                        ata_read_sectors(base_sector + s, 1, buf);
                        de = (DirEntry*)(buf + off);
                        de->cluster_lo = dcluster & 0xFFFF;
                        de->cluster_hi = (dcluster >> 16) & 0xFFFF;
                        ata_write_sectors(base_sector + s, 1, buf);
                    }
                }
            }
        }
        if (!found) { prev_cluster = cluster; cluster = read_fat_entry(cluster); }
    }
    if (!found) {
        /* directory full: extend chain with a fresh zeroed cluster */
        u32 nc = 0;
        if (prev_cluster >= 2)
            nc = alloc_cluster();
        if (nc < 2) return -1;
        if (write_fat_entry(prev_cluster, nc)) return -1;
        {
            u8 z[512];
            for (int zi = 0; zi < 512; zi++) z[zi] = 0;
            u32 nb = cluster_to_sector(nc);
            for (u32 s = 0; s < bpb.sectors_per_cluster; s++)
                if (ata_write_sectors(nb + s, 1, z)) return -1;
        }
        /* place entry in first slot of new cluster */
        u32 nbase = cluster_to_sector(nc);
        if (ata_read_sectors(nbase, 1, buf)) return -1;
        {
            DirEntry *de = (DirEntry*)buf;
            for (int i = 0; i < 11; i++) de->name[i] = shortname[i];
            de->attr = is_dir ? 0x10 : 0x20;
            de->nt_reserved = 0;
            de->tenths = 0;
            *(u16*)((u8*)de + 14) = 0;
            *(u16*)((u8*)de + 16) = 0;
            *(u16*)((u8*)de + 18) = 0;
            de->cluster_hi = 0;
            *(u16*)((u8*)de + 22) = 0;
            *(u16*)((u8*)de + 24) = 0;
            de->cluster_lo = 0;
            de->size = 0;
            if (ata_write_sectors(nbase, 1, buf)) return -1;
            if (is_dir) {
                u32 dcluster = alloc_cluster();
                if (dcluster) {
                    u8 dbuf[512] = {0};
                    DirEntry *dd = (DirEntry*)dbuf;
                    dd->name[0] = '.';
                    dd->attr = 0x10;
                    dd->cluster_lo = dcluster & 0xFFFF;
                    dd->cluster_hi = (dcluster >> 16) & 0xFFFF;
                    dd = (DirEntry*)(dbuf + 32);
                    dd->name[0] = '.';
                    dd->name[1] = '.';
                    dd->attr = 0x10;
                    u32 dsector = cluster_to_sector(dcluster);
                    ata_write_sectors(dsector, 1, dbuf);
                    ata_read_sectors(nbase, 1, buf);
                    de = (DirEntry*)buf;
                    de->cluster_lo = dcluster & 0xFFFF;
                    de->cluster_hi = (dcluster >> 16) & 0xFFFF;
                    ata_write_sectors(nbase, 1, buf);
                }
            }
        }
        found = 1;
    }
    rescan();
    return 0;
}

int fat32_delete(const char *name) {
    const char *base = name;
    u32 parent = path_parent(name, &base);
    if (!parent || !*base) return -1;
    u32 cluster = parent;
    u8 buf[512];
    int found = 0;
    u32 del_sector = 0;
    u32 first_cluster = 0;
    while (cluster >= 2 && cluster < 0x0FFFFFF8 && !found) {
        u32 base_sector = cluster_to_sector(cluster);
        for (u32 s = 0; s < bpb.sectors_per_cluster && !found; s++) {
            if (ata_read_sectors(base_sector + s, 1, buf)) return -1;
            for (int off = 0; off < 512 && !found; off += 32) {
                DirEntry *de = (DirEntry*)(buf + off);
                if (de->name[0] == 0x00) goto del_scan_done;
                if (de->name[0] == 0xE5) continue;
                if (de->attr == 0x0F) continue;
                if (de->attr & 0x08) continue;
                if (name_match(base, de)) {
                    first_cluster = ((u32)de->cluster_hi << 16) | de->cluster_lo;
                    de->name[0] = 0xE5;
                    del_sector = base_sector + s;
                    found = 1;
                }
            }
        }
        if (!found) cluster = read_fat_entry(cluster);
    }
del_scan_done:
    if (!found) return -1;
    if (ata_write_sectors(del_sector, 1, buf)) return -1;
    if (first_cluster >= 2 && first_cluster < 0x0FFFFFF8) {
        free_chain(first_cluster);
    }
    rescan();
    return 0;
}

int fat32_write_file_data(const char *name, const u8 *buf_data, u32 offset, u32 size) {
    const char *base = name;
    u32 parent = path_parent(name, &base);
    if (!parent || !*base) return -1;
    fat32_file_t *f = find_file(name);
    if (!f) return -1;
    if (f->is_dir) return -1;
    u32 cluster = f->first_cluster;
    if (cluster == 0) {
        cluster = alloc_cluster();
        if (!cluster) return -1;
        f->first_cluster = cluster;
    }
    u32 spc = bpb.sectors_per_cluster;
    u32 total_sectors = (offset + size + 511) / 512;
    u32 clusters_needed = (total_sectors + spc - 1) / spc;
    if (clusters_needed == 0) clusters_needed = 1;
    u32 c = cluster;
    u32 cluster_count = 0;
    u32 last_cluster = 0;
    while (c >= 2 && c < 0x0FFFFFF8) {
        cluster_count++;
        last_cluster = c;
        c = read_fat_entry(c);
    }
    if (cluster_count == 0) {
        cluster = alloc_cluster();
        if (!cluster) return -1;
        f->first_cluster = cluster;
        cluster_count = 1;
        last_cluster = cluster;
    }
    while (cluster_count < clusters_needed) {
        u32 new_cluster = alloc_cluster();
        if (!new_cluster) return -1;
        write_fat_entry(last_cluster, new_cluster);
        last_cluster = new_cluster;
        cluster_count++;
    }
    u32 written = 0;
    c = f->first_cluster;
    u32 skip = offset;
    while (c >= 2 && c < 0x0FFFFFF8 && written < size) {
        u32 sector = cluster_to_sector(c);
        for (u32 s = 0; s < spc && written < size; s++) {
            u8 tmp[512];
            if (skip >= 512) { skip -= 512; continue; }
            if (skip > 0 || written + 512 > size) {
                if (ata_read_sectors(sector + s, 1, tmp)) return -1;
            }
            u32 chunk_size = 512 - skip;
            if (chunk_size > size - written) chunk_size = size - written;
            for (u32 i = 0; i < chunk_size; i++) tmp[skip + i] = buf_data[written + i];
            if (ata_write_sectors(sector + s, 1, tmp)) return -1;
            written += chunk_size;
            skip = 0;
        }
        c = read_fat_entry(c);
    }
    u32 rc = parent;
    int updated = 0;
    while (rc >= 2 && rc < 0x0FFFFFF8 && !updated) {
        u32 bs = cluster_to_sector(rc);
        for (u32 s = 0; s < spc && !updated; s++) {
            u8 rb[512];
            if (ata_read_sectors(bs + s, 1, rb)) return -1;
            for (int off = 0; off < 512 && !updated; off += 32) {
                DirEntry *de = (DirEntry*)(rb + off);
                if (de->name[0] == 0x00) break;
                if (de->name[0] == 0xE5) continue;
                if (de->attr == 0x0F) continue;
                if (!name_match(base, de)) continue;
                u32 new_size = offset + size;
                if (new_size > de->size || offset == 0) de->size = new_size;
                de->cluster_lo = f->first_cluster & 0xFFFF;
                de->cluster_hi = (f->first_cluster >> 16) & 0xFFFF;
                if (ata_write_sectors(bs + s, 1, rb)) return -1;
                updated = 1;
            }
        }
        if (!updated) rc = read_fat_entry(rc);
    }
    rescan();
    return (int)written;
}

/* Resize a file: shrink frees tail clusters, grow zero-fills.
 * Updates the on-disk directory entry and refreshes the cache. */
int fat32_truncate(const char *name, u32 len) {
    const char *base = name;
    u32 parent = path_parent(name, &base);
    if (!parent || !*base) return -1;
    fat32_file_t *f = find_file(name);
    if (!f || f->is_dir) return -1;
    if (len == f->size) return 0;
    u32 cluster_bytes = bpb.sectors_per_cluster * bpb.bytes_per_sector;
    if (!cluster_bytes) return -1;

    if (len > f->size) {
        /* grow: zero-fill through the normal write path */
        u8 z[512];
        for (int i = 0; i < 512; i++) z[i] = 0;
        u32 off = f->size;
        while (off < len) {
            u32 ch = 512;
            if (ch > len - off) ch = len - off;
            if (fat32_write_file_data(name, z, off, ch) < 0) return -1;
            off += ch;
        }
        return 0;
    }

    /* shrink (len < size): adjust chain, then directory entry */
    u32 first = f->first_cluster;
    u32 new_first = first;
    if (len == 0) {
        free_chain(first);
        new_first = 0;
    } else {
        u32 keep = (len + cluster_bytes - 1) / cluster_bytes;
        u32 c = first, prev = 0;
        for (u32 i = 1; i < keep && c >= 2 && c < 0x0FFFFFF8; i++) {
            prev = c;
            c = read_fat_entry(c);
        }
        if (prev) {
            if (write_fat_entry(prev, 0x0FFFFFFF)) return -1;
            if (c >= 2 && c < 0x0FFFFFF8) free_chain(c);
        }
    }

    u32 rc = parent;
    int updated = 0;
    while (rc >= 2 && rc < 0x0FFFFFF8 && !updated) {
        u32 bs = cluster_to_sector(rc);
        for (u32 s = 0; s < bpb.sectors_per_cluster && !updated; s++) {
            u8 rb[512];
            if (ata_read_sectors(bs + s, 1, rb)) return -1;
            for (int off = 0; off < 512 && !updated; off += 32) {
                DirEntry *de = (DirEntry*)(rb + off);
                if (de->name[0] == 0x00) break;
                if (de->name[0] == 0xE5) continue;
                if (de->attr == 0x0F) continue;
                if (!name_match(base, de)) continue;
                de->size = len;
                de->cluster_lo = new_first & 0xFFFF;
                de->cluster_hi = (new_first >> 16) & 0xFFFF;
                if (ata_write_sectors(bs + s, 1, rb)) return -1;
                updated = 1;
            }
        }
        if (!updated) rc = read_fat_entry(rc);
    }
    if (!updated) return -1;
    rescan();
    return 0;
}

int fat32_rename(const char *oldname, const char *newname) {
    const char *obase = oldname;
    const char *nbase = newname;
    u32 parent = path_parent(oldname, &obase);
    if (!parent || !*obase) return -1;
    (void)path_parent(newname, &nbase);
    if (!*nbase) return -1;
    u8 new_sn[11];
    gen_shortname(nbase, new_sn);
    u32 cluster = parent;
    u8 buf[512];
    int found = 0;
    while (cluster >= 2 && cluster < 0x0FFFFFF8 && !found) {
        u32 base_sector = cluster_to_sector(cluster);
        for (u32 s = 0; s < bpb.sectors_per_cluster && !found; s++) {
            if (ata_read_sectors(base_sector + s, 1, buf)) return -1;
            for (int off = 0; off < 512 && !found; off += 32) {
                DirEntry *de = (DirEntry*)(buf + off);
                if (de->name[0] == 0x00) goto rename_done;
                if (de->name[0] == 0xE5) continue;
                if (de->attr == 0x0F) continue;
                if (!name_match(obase, de)) continue;
                for (int i = 0; i < 11; i++) de->name[i] = new_sn[i];
                if (ata_write_sectors(base_sector + s, 1, buf)) return -1;
                found = 1;
            }
        }
        if (!found) cluster = read_fat_entry(cluster);
    }
rename_done:
    if (!found) return -1;
    rescan();
    return 0;
}
