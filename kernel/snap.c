#include "hilalos.h"
#include "ata.h"
#include "vfs.h"
#include "snap.h"
#include "io.h"

#define SNAP_HBO_LBA 64
#define SNAP_MAX_SECTORS 2048

static u32 snap_u32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static int snap_memcmp(const u8 *a, const u8 *b, u32 n) {
    for (u32 i = 0; i < n; i++)
        if (a[i] != b[i]) return 1;
    return 0;
}

/* Build "name.hbo" path (append suffix unless present). Returns 0 ok. */
static int snap_path(const char *name, char *out, u32 outsz) {
    u32 i = 0;
    int hasdot = 0;
    while (name[i] && i + 5 < outsz) {
        if (name[i] == '.') hasdot = 1;
        out[i] = name[i];
        i++;
    }
    if (!hasdot && i + 4 < outsz) {
        out[i++] = '.';
        out[i++] = 'h';
        out[i++] = 'b';
        out[i++] = 'o';
    }
    out[i] = 0;
    return (i == 0) ? -1 : 0;
}

int snap_save(const char *name) {
    char path[80];
    if (snap_path(name, path, sizeof(path)) != 0) return -1;
    u8 sec[512];
    if (ata_read_sectors(SNAP_HBO_LBA, 1, sec) != 0) return -1;
    if (sec[0] != 'H' || sec[1] != 'B' || sec[2] != 'O' || sec[3] != 1) return -1;
    u32 ksize = snap_u32(sec + 16);
    if (ksize == 0 || ksize > 8 * 1024 * 1024) return -1;
    u32 total = 36 + ksize;
    u32 nsec = (total + 511) / 512;
    if (nsec > SNAP_MAX_SECTORS) return -1;
    if (vfs_exists(path)) vfs_delete(path);
    if (vfs_create(path, 0) != 0) return -1;
    u32 off = 0;
    for (u32 s = 0; s < nsec; s++) {
        if (ata_read_sectors(SNAP_HBO_LBA + s, 1, sec) != 0) {
            vfs_delete(path);
            return -1;
        }
        u32 n = total - off;
        if (n > 512) n = 512;
        if (vfs_write(path, sec, off, n) < 0) {
            vfs_delete(path);
            return -1;
        }
        off += n;
    }
    return 0;
}

int snap_restore(const char *name) {
    char path[80];
    if (snap_path(name, path, sizeof(path)) != 0) return -1;
    u32 sz = vfs_size(path);
    if (sz < 36 || sz > SNAP_MAX_SECTORS * 512) return -1;
    u8 sec[512], chk[512];
    if (vfs_read(path, sec, 0, 512) <= 0) return -1;
    if (sec[0] != 'H' || sec[1] != 'B' || sec[2] != 'O' || sec[3] != 1) return -1;
    u32 nsec = (sz + 511) / 512;
    u32 off = 0;
    for (u32 s = 0; s < nsec; s++) {
        u32 n = sz - off;
        if (n > 512) n = 512;
        if (vfs_read(path, sec, off, n) <= 0) return -1;
        if (n < 512) {
            for (u32 i = n; i < 512; i++) sec[i] = 0;
        }
        if (ata_write_sectors(SNAP_HBO_LBA + s, 1, sec) != 0) return -1;
        off += n;
    }
    /* verify read-back */
    off = 0;
    for (u32 s = 0; s < nsec; s++) {
        u32 n = sz - off;
        if (n > 512) n = 512;
        if (ata_read_sectors(SNAP_HBO_LBA + s, 1, chk) != 0) return -1;
        if (vfs_read(path, sec, off, n) <= 0) return -1;
        if (snap_memcmp(chk, sec, n) != 0) return -1;
        off += n;
    }
    return 0;
}
