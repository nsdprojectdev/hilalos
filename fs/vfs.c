#include "vfs.h"
#include "romfs.h"
#include "fat32.h"
#include "hfs.h"
#include "devfs.h"
#include "security.h"

static int initialized;

static int is_dev_dir(const char *name) {
    if (!name) return 0;
    if (name[0] == '/') name++;
    if (name[0] != 'd' || name[1] != 'e' || name[2] != 'v') return 0;
    if (name[3] == 0) return 1;
    return name[3] == '/' && name[4] == 0;
}

static int is_under_dev(const char *name) {
    if (!name) return 0;
    if (name[0] == '/') name++;
    return name[0] == 'd' && name[1] == 'e' && name[2] == 'v' &&
           (name[3] == '/' || name[3] == 0);
}

static int s_strcmp(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static void s_strcpy(char *d, const char *s) {
    while (*s) *d++ = *s++;
    *d = 0;
}

void vfs_init(void) {
    initialized = 1;
}

typedef struct {
    vfs_entry_t *buf;
    u32 max;
    u32 n;
} list_ctx_t;

static void list_hfs_cb(const char *name, u32 type, u64 size, u32 mode, void *ctx) {
    (void)mode;
    list_ctx_t *c = (list_ctx_t *)ctx;
    if (c->n >= c->max) return;
    for (u32 i = 0; i < c->n; i++)
        if (s_strcmp(c->buf[i].name, name) == 0) return; /* shadowed */
    vfs_entry_t *e = &c->buf[c->n++];
    s_strcpy(e->name, name);
    e->size = (u32)size;
    e->type = (type == 2) ? VFS_DIR : VFS_FILE;
}

int vfs_list(vfs_entry_t *buf, u32 max) {
    if (!initialized) return -1;
    u32 n = 0;

    for (u32 i = 0; i < romfs_root.count && n < max; i++) {
        vfs_entry_t *e = &buf[n];
        s_strcpy(e->name, romfs_root.entries[i].name);
        e->size = romfs_root.entries[i].size;
        e->type = VFS_FILE;
        n++;
    }

    for (u32 i = 0; i < fat32_fs.count && n < max; i++) {
        vfs_entry_t *e = &buf[n];
        s_strcpy(e->name, fat32_fs.files[i].name);
        e->size = fat32_fs.files[i].size;
        e->type = fat32_fs.files[i].is_dir ? VFS_DIR : VFS_FILE;
        n++;
    }

    if (n < max) {
        vfs_entry_t *e = &buf[n++];
        s_strcpy(e->name, "dev");
        e->size = 0;
        e->type = VFS_DIR;
    }
    for (int d = 0; d < DEV_COUNT && n < max; d++) {
        vfs_entry_t *e = &buf[n++];
        e->name[0] = 'd'; e->name[1] = 'e'; e->name[2] = 'v'; e->name[3] = '/';
        const char *dn = devfs_name(d);
        u32 k = 0;
        while (dn[k] && k < 59) { e->name[4 + k] = dn[k]; k++; }
        e->name[4 + k] = 0;
        e->size = 0;
        e->type = VFS_FILE;
    }

    if (n < max) {
        list_ctx_t ctx;
        ctx.buf = buf; ctx.max = max; ctx.n = n;
        if (hfs_readdir(list_hfs_cb, &ctx) >= 0) n = ctx.n;
    }
    return n;
}

static const char *strip_slash(const char *name) {
    if (name && *name == '/') return name + 1;
    return name;
}

/* Resolve mode/owner for the flat namespace.  ROMFS and FAT32 have no
 * on-disk credentials, so they are root-owned with conventional modes;
 * HFS stores real uid/gid/mode. */
static int vfs_meta(const char *name, u32 *mode, u32 *uid, u32 *gid) {
    if (!name) return -1;
    const char *n = name;
    if (n[0] == '/' && n[1] == 0) n++;
    if (n[0] == 0) { /* flat root: new files go to FAT32 */
        *mode = 0755; *uid = 0; *gid = 0;
        return 0;
    }
    int d = devfs_match(n);
    if (d >= 0) {
        *mode = devfs_mode(d); *uid = 0; *gid = 0;
        return 0;
    }
    if (is_dev_dir(n)) {
        *mode = 0755; *uid = 0; *gid = 0;
        return 0;
    }
    if (s_strcmp(n, ".") == 0) {
        *mode = 0755; *uid = 0; *gid = 0;
        return 0;
    }
    for (u32 i = 0; i < romfs_root.count; i++) {
        if (s_strcmp(romfs_root.entries[i].name, n) == 0) {
            *mode = 0644; *uid = 0; *gid = 0;
            return 0;
        }
    }
    const char *stripped = strip_slash(n);
    for (u32 i = 0; i < fat32_fs.count; i++) {
        if (s_strcmp(fat32_fs.files[i].name, stripped) == 0) {
            *mode = fat32_fs.files[i].is_dir ? 0755 : 0644;
            *uid = 0; *gid = 0;
            return 0;
        }
    }
    u32 m, u, g;
    if (hfs_stat(stripped, &m, &u, &g) == 0) {
        *mode = m; *uid = u; *gid = g;
        return 0;
    }
    return -1;
}

int vfs_access(const char *name, int req) {
    u32 mode, uid, gid;
    if (vfs_meta(name, &mode, &uid, &gid) != 0) return 0; /* let open/read decide */
    return security_mode_check(uid, gid, mode, req);
}

int vfs_read(const char *name, u8 *buf, u32 offset, u32 size) {
    if (vfs_access(name, PERM_READ) != 0) return -1;
    int d = devfs_match(name);
    if (d >= 0) return devfs_read(d, buf, offset, size);

    for (u32 i = 0; i < romfs_root.count; i++) {
        if (s_strcmp(romfs_root.entries[i].name, name) == 0) {
            const romfs_entry *e = &romfs_root.entries[i];
            if (offset >= e->size) return 0;
            u32 avail = e->size - offset;
            if (size > avail) size = avail;
            for (u32 j = 0; j < size; j++) buf[j] = e->data[offset + j];
            return size;
        }
    }

    {
        int r = fat32_read_file(strip_slash(name), buf, offset, size);
        if (r >= 0) return r;
    }
    return hfs_read_file(strip_slash(name), buf, offset, size);
}

u32 vfs_size(const char *name) {
    int d = devfs_match(name);
    if (d >= 0) return devfs_size(d);

    for (u32 i = 0; i < romfs_root.count; i++) {
        if (s_strcmp(romfs_root.entries[i].name, name) == 0)
            return romfs_root.entries[i].size;
    }
    {
        u32 sz = fat32_file_size(strip_slash(name));
        if (sz) return sz;
    }
    return hfs_file_size(strip_slash(name));
}

int vfs_exists(const char *name) {
    if (devfs_match(name) >= 0) return 1;
    if (is_dev_dir(name)) return 1;
    for (u32 i = 0; i < romfs_root.count; i++) {
        if (s_strcmp(romfs_root.entries[i].name, name) == 0) return 1;
    }
    if (fat32_exists(strip_slash(name))) return 1;
    return hfs_file_size(strip_slash(name)) != 0;
}

int vfs_create(const char *name, u8 is_dir) {
    if (is_under_dev(name)) return -1;
    if (vfs_access("/", PERM_WRITE) != 0) return -1;
    return fat32_create(strip_slash(name), is_dir);
}

int vfs_delete(const char *name) {
    if (is_under_dev(name)) return -1;
    if (vfs_access("/", PERM_WRITE) != 0) return -1;
    for (u32 i = 0; i < romfs_root.count; i++) {
        if (s_strcmp(romfs_root.entries[i].name, name) == 0) return -1;
    }
    return fat32_delete(strip_slash(name));
}

int vfs_write(const char *name, const u8 *buf, u32 offset, u32 size) {
    if (vfs_access(name, PERM_WRITE) != 0) return -1;
    int d = devfs_match(name);
    if (d >= 0) return devfs_write(d, buf, offset, size);
    for (u32 i = 0; i < romfs_root.count; i++) {
        if (s_strcmp(romfs_root.entries[i].name, name) == 0) return -1;
    }
    return fat32_write_file_data(strip_slash(name), buf, offset, size);
}

int vfs_rename(const char *oldname, const char *newname) {
    if (is_under_dev(oldname) || is_under_dev(newname)) return -1;
    if (vfs_access("/", PERM_WRITE) != 0) return -1;
    for (u32 i = 0; i < romfs_root.count; i++) {
        if (s_strcmp(romfs_root.entries[i].name, oldname) == 0) return -1;
    }
    return fat32_rename(strip_slash(oldname), strip_slash(newname));
}

int vfs_chmod(const char *name, u32 mode) {
    if (!name || is_under_dev(name) || devfs_match(name) >= 0) return -1;
    u32 cmode, cuid, cgid;
    if (vfs_meta(name, &cmode, &cuid, &cgid) != 0) return -1;
    if (!security_is_root() && security_get_uid() != cuid) return -1;
    for (u32 i = 0; i < romfs_root.count; i++) {
        if (s_strcmp(romfs_root.entries[i].name, name) == 0) return -1;
    }
    if (fat32_exists(strip_slash(name))) return -1; /* no metadata on FAT */
    return hfs_chmod(strip_slash(name), mode);
}

int vfs_chown(const char *name, u32 uid, u32 gid) {
    if (!security_is_root()) return -1;
    if (!name || is_under_dev(name) || devfs_match(name) >= 0) return -1;
    for (u32 i = 0; i < romfs_root.count; i++) {
        if (s_strcmp(romfs_root.entries[i].name, name) == 0) return -1;
    }
    if (fat32_exists(strip_slash(name))) return -1;
    return hfs_chown(strip_slash(name), uid, gid);
}

int vfs_is_dir(const char *name) {
    if (is_dev_dir(name)) return 1;
    if (devfs_match(name) >= 0) return 0;
    u32 len = 0;
    while (name[len]) len++;
    if (len > 0 && name[len - 1] == '/') return 1;
    const char *stripped = strip_slash(name);
    for (u32 i = 0; i < fat32_fs.count; i++) {
        const char *a = stripped;
        const char *b = fat32_fs.files[i].name;
        int match = 1;
        while (*a && *b) { if (*a++ != *b++) { match = 0; break; } }
        if (match && !*a && !*b) return fat32_fs.files[i].is_dir;
    }
    return 0;
}