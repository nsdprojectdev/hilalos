#include "vfs.h"
#include "romfs.h"
#include "fat32.h"
#include "hfs.h"
#include "devfs.h"
#include "security.h"

extern u64 pmm_alloc_n(u64 n);
extern void pmm_free_n(u64 phys, u64 n);

static int initialized;
static char g_cwd[128] = "/";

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

static u32 s_len(const char *s) {
    u32 n = 0;
    while (s[n]) n++;
    return n;
}

/* ---- path canonicalization ------------------------------------------
 * Relative paths resolve against the kernel-global cwd; "." and ".."
 * are folded textually.  Output always starts with '/' and never has
 * a trailing slash (except the root itself). */
int vfs_canonical(const char *path, char *out, u32 outsz) {
    if (!path || !out || outsz < 2) return -1;
    char comb[192];
    u32 cn = 0;
    if (path[0] != '/') {
        for (u32 i = 0; g_cwd[i]; i++) {
            if (cn + 1 >= sizeof(comb)) return -1;
            comb[cn++] = g_cwd[i];
        }
        if (cn > 1 && comb[cn - 1] != '/') comb[cn++] = '/';
        else if (cn == 1 && comb[0] != '/') comb[cn++] = '/';
    }
    for (u32 i = 0; path[i]; i++) {
        if (cn + 1 >= sizeof(comb)) return -1;
        comb[cn++] = path[i];
    }
    comb[cn] = 0;

    out[0] = '/';
    out[1] = 0;
    u32 on = 1;
    u32 i = 0;
    while (comb[i]) {
        while (comb[i] == '/') i++;
        if (!comb[i]) break;
        u32 s = i;
        while (comb[i] && comb[i] != '/') i++;
        u32 clen = i - s;
        if (clen == 1 && comb[s] == '.') continue;
        if (clen == 2 && comb[s] == '.' && comb[s + 1] == '.') {
            if (on > 1) {
                u32 j = on - 1;
                while (j > 0 && out[j] != '/') j--;
                on = (j == 0) ? 1 : j;
                out[on] = 0;
            }
            continue;
        }
        if (on > 1) {
            if (on + 1 >= outsz) return -1;
            out[on++] = '/';
        }
        if (on + clen >= outsz) return -1;
        for (u32 k = 0; k < clen; k++) out[on++] = comb[s + k];
        out[on] = 0;
    }
    return 0;
}

void vfs_set_cwd(const char *abs_path) {
    if (!abs_path) return;
    u32 i = 0;
    while (abs_path[i] && i < sizeof(g_cwd) - 1) { g_cwd[i] = abs_path[i]; i++; }
    g_cwd[i] = 0;
    if (g_cwd[0] == 0) { g_cwd[0] = '/'; g_cwd[1] = 0; }
}

const char *vfs_get_cwd(void) { return g_cwd; }

static int is_single(const char *n) {
    for (u32 i = 0; n[i]; i++)
        if (n[i] == '/') return 0;
    return 1;
}

/* Parent of a canonical path: "/a/b" -> "/a", "/a" -> "/". */
static int parent_path(const char *canon, char *out, u32 outsz) {
    u32 len = s_len(canon);
    if (len <= 1) return -1;
    u32 i = len - 1;
    while (i > 0 && canon[i] != '/') i--;
    if (i == 0) {
        if (outsz < 2) return -1;
        out[0] = '/';
        out[1] = 0;
        return 0;
    }
    if (i + 1 > outsz) return -1;
    for (u32 k = 0; k < i; k++) out[k] = canon[k];
    out[i] = 0;
    return 0;
}

/* ---- metadata ---------------------------------------------------------
 * Resolve mode/owner for a canonical path.  ROMFS and FAT32 have no
 * on-disk credentials, so they are root-owned with conventional modes;
 * HFS stores real uid/gid/mode (directories included). */
static int meta_of(const char *canon, u32 *mode, u32 *uid, u32 *gid) {
    const char *n = canon + 1; /* skip leading '/' */
    if (n[0] == 0) { /* filesystem root */
        u32 m, u, g;
        if (hfs_stat("", &m, &u, &g) == 0) {
            *mode = m & 0777u; *uid = u; *gid = g;
            return 0;
        }
        *mode = 0755; *uid = 0; *gid = 0;
        return 0;
    }
    if (is_dev_dir(n)) {
        *mode = 0755; *uid = 0; *gid = 0;
        return 0;
    }
    int d = devfs_match(canon);
    if (d >= 0) {
        *mode = devfs_mode(d); *uid = 0; *gid = 0;
        return 0;
    }
    if (is_single(n)) {
        for (u32 i = 0; i < romfs_root.count; i++) {
            if (s_strcmp(romfs_root.entries[i].name, n) == 0) {
                *mode = 0644; *uid = 0; *gid = 0;
                return 0;
            }
        }
        for (u32 i = 0; i < fat32_fs.count; i++) {
            if (s_strcmp(fat32_fs.files[i].name, n) == 0) {
                *mode = fat32_fs.files[i].is_dir ? 0755 : 0644;
                *uid = 0; *gid = 0;
                return 0;
            }
        }
    }
    u32 m, u, g;
    if (hfs_stat(n, &m, &u, &g) == 0) {
        *mode = m; *uid = u; *gid = g;
        return 0;
    }
    return -1;
}

int vfs_access(const char *name, int req) {
    char canon[160];
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return 0;
    u32 m, u, g;
    /* traversal: need search (exec) permission on "/" and every
     * ancestor directory of the final component */
    if (s_strcmp(canon, "/") != 0) {
        if (meta_of("/", &m, &u, &g) == 0 &&
            security_mode_check(u, g, m, PERM_EXEC) != 0)
            return -1;
        char pre[160];
        u32 len = s_len(canon);
        for (u32 i = 1; i < len; i++) {
            if (canon[i] != '/') continue;
            for (u32 k = 0; k < i; k++) pre[k] = canon[k];
            pre[i] = 0;
            if (meta_of(pre, &m, &u, &g) == 0 &&
                security_mode_check(u, g, m, PERM_EXEC) != 0)
                return -1;
        }
    }
    if (meta_of(canon, &m, &u, &g) != 0) return 0; /* let open/read decide */
    return security_mode_check(u, g, m, req);
}

void vfs_init(void) {
    initialized = 1;
}

typedef struct {
    vfs_entry_t *buf;
    u32 max;
    u32 n;
} list_ctx_t;

static int is_dot_name(const char *name) {
    return (name[0] == '.' && name[1] == 0) ||
           (name[0] == '.' && name[1] == '.' && name[2] == 0);
}

static void list_hfs_cb(const char *name, u32 type, u64 size, u32 mode, void *ctx) {
    (void)mode;
    list_ctx_t *c = (list_ctx_t *)ctx;
    if (c->n >= c->max) return;
    if (is_dot_name(name)) return;
    for (u32 i = 0; i < c->n; i++)
        if (s_strcmp(c->buf[i].name, name) == 0) return; /* shadowed */
    vfs_entry_t *e = &c->buf[c->n++];
    s_strcpy(e->name, name);
    e->size = (u32)size;
    e->type = (type == 2) ? VFS_DIR : VFS_FILE;
}

int vfs_list_dir(const char *path, vfs_entry_t *buf, u32 max) {
    if (!initialized) return -1;
    char canon[160];
    if (vfs_canonical(path ? path : "/", canon, sizeof(canon)) != 0) return -1;
    if (s_strcmp(canon, "/") != 0) {
        if (vfs_access(canon, PERM_EXEC) != 0) return -1;
        list_ctx_t ctx;
        ctx.buf = buf; ctx.max = max; ctx.n = 0;
        if (hfs_readdir(canon + 1, list_hfs_cb, &ctx) < 0) return -1;
        return (int)ctx.n;
    }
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
        if (hfs_readdir("", list_hfs_cb, &ctx) >= 0) n = ctx.n;
    }
    return (int)n;
}

int vfs_list(vfs_entry_t *buf, u32 max) {
    return vfs_list_dir("/", buf, max);
}

int vfs_read(const char *name, u8 *buf, u32 offset, u32 size) {
    char canon[160];
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return -1;
    if (vfs_access(canon, PERM_READ) != 0) return -1;
    int d = devfs_match(canon);
    if (d >= 0) return devfs_read(d, buf, offset, size);

    const char *n = canon + 1;
    if (is_single(n)) {
        for (u32 i = 0; i < romfs_root.count; i++) {
            if (s_strcmp(romfs_root.entries[i].name, n) == 0) {
                const romfs_entry *e = &romfs_root.entries[i];
                if (offset >= e->size) return 0;
                u32 avail = e->size - offset;
                if (size > avail) size = avail;
                for (u32 j = 0; j < size; j++) buf[j] = e->data[offset + j];
                return size;
            }
        }
        int r = fat32_read_file(n, buf, offset, size);
        if (r >= 0) return r;
    }
    return hfs_read_file(n, buf, offset, size);
}

u32 vfs_size(const char *name) {
    char canon[160];
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return 0;
    int d = devfs_match(canon);
    if (d >= 0) return devfs_size(d);

    const char *n = canon + 1;
    if (is_single(n)) {
        for (u32 i = 0; i < romfs_root.count; i++) {
            if (s_strcmp(romfs_root.entries[i].name, n) == 0)
                return romfs_root.entries[i].size;
        }
        u32 sz = fat32_file_size(n);
        if (sz) return sz;
    }
    return hfs_file_size(n);
}

int vfs_exists(const char *name) {
    char canon[160];
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return 0;
    if (s_strcmp(canon, "/") == 0) return 1;
    if (devfs_match(canon) >= 0) return 1;
    if (is_dev_dir(canon + 1)) return 1;
    const char *n = canon + 1;
    if (is_single(n)) {
        for (u32 i = 0; i < romfs_root.count; i++) {
            if (s_strcmp(romfs_root.entries[i].name, n) == 0) return 1;
        }
        if (fat32_exists(n)) return 1;
    }
    u32 m, u, g;
    return hfs_stat(n, &m, &u, &g) == 0;
}

int vfs_create(const char *name, u8 is_dir) {
    char canon[160];
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return -1;
    if (is_under_dev(canon)) return -1;
    char parent[160];
    if (parent_path(canon, parent, sizeof(parent)) != 0) return -1;
    if (vfs_access(parent, PERM_WRITE) != 0) return -1;
    u32 uid = (u32)security_get_uid();
    u32 gid = (u32)security_get_gid();
    if (is_dir) return hfs_mkdir(canon + 1, 0755, uid, gid);
    if (s_strcmp(parent, "/") == 0)
        return fat32_create(canon + 1, 0);
    return hfs_create_empty(canon + 1, 0644, uid, gid);
}

int vfs_delete(const char *name) {
    char canon[160];
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return -1;
    if (is_under_dev(canon)) return -1;
    char parent[160];
    if (parent_path(canon, parent, sizeof(parent)) != 0) return -1;
    if (vfs_access(parent, PERM_WRITE) != 0) return -1;
    const char *n = canon + 1;
    if (is_single(n)) {
        for (u32 i = 0; i < romfs_root.count; i++) {
            if (s_strcmp(romfs_root.entries[i].name, n) == 0) return -1;
        }
        if (fat32_exists(n)) return fat32_delete(n);
    }
    u32 m, u, g;
    if (hfs_stat(n, &m, &u, &g) == 0) {
        if ((m & HFS_MODE_MASK) == HFS_S_IFDIR) return hfs_rmdir(n);
        return hfs_unlink(n);
    }
    return -1;
}

int vfs_write(const char *name, const u8 *buf, u32 offset, u32 size) {
    char canon[160];
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return -1;
    if (vfs_access(canon, PERM_WRITE) != 0) return -1;
    int d = devfs_match(canon);
    if (d >= 0) return devfs_write(d, buf, offset, size);
    const char *n = canon + 1;
    if (is_single(n)) {
        for (u32 i = 0; i < romfs_root.count; i++) {
            if (s_strcmp(romfs_root.entries[i].name, n) == 0) return -1;
        }
        if (fat32_exists(n))
            return fat32_write_file_data(n, buf, offset, size);
    }
    u32 m, u, g;
    if (hfs_stat(n, &m, &u, &g) != 0) return -1;
    if ((m & HFS_MODE_MASK) == HFS_S_IFDIR) return -1;
    /* HFS has no partial write: read-modify-rewrite whole file (cap). */
    u32 oldsz = hfs_file_size(n);
    u64 want = (u64)offset + size;
    if (want > 256u * 1024u) return -1;
    u32 newsz = (u32)want;
    if (newsz < oldsz) newsz = oldsz;
    u32 npg = (newsz + 4095) / 4096;
    if (npg == 0) npg = 1;
    u64 phys = pmm_alloc_n(npg);
    if (!phys) return -1;
    u8 *tmp = (u8 *)(unsigned long long)phys;
    for (u32 i = 0; i < newsz; i++) tmp[i] = 0;
    if (oldsz > 0) hfs_read_file(n, tmp, 0, oldsz);
    for (u32 i = 0; i < size; i++) tmp[offset + i] = buf[i];
    int rc = hfs_write_file_mode(n, tmp, newsz, m & 0777u, u, g);
    pmm_free_n(phys, npg);
    return rc == 0 ? (int)size : -1;
}

/* Resize a file to exactly len bytes (shrink drops the tail, grow
 * zero-fills).  HFS only for now; preserves mode/owner like
 * vfs_write.  Cap matches vfs_write's whole-file rewrite limit. */
int vfs_truncate(const char *name, u32 len) {
    char canon[160];
    if (len > 256u * 1024u) return -1;
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return -1;
    if (vfs_access(canon, PERM_WRITE) != 0) return -1;
    if (devfs_match(canon) >= 0) return -1;
    const char *n = canon + 1;
    if (is_single(n)) {
        for (u32 i = 0; i < romfs_root.count; i++) {
            if (s_strcmp(romfs_root.entries[i].name, n) == 0) return -1;
        }
        if (fat32_exists(n)) return fat32_truncate(n, len);
        /* not on FAT32: fall through to the HFS root-file path */
    }
    u32 m, u, g;
    if (hfs_stat(n, &m, &u, &g) != 0) return -1;
    if ((m & HFS_MODE_MASK) == HFS_S_IFDIR) return -1;
    u32 oldsz = hfs_file_size(n);
    if (len == oldsz) return 0;
    if (len > 256u * 1024u) return -1;
    u32 npg = (len + 4095) / 4096;
    if (npg == 0) npg = 1;
    u64 phys = pmm_alloc_n(npg);
    if (!phys) return -1;
    u8 *tmp = (u8 *)(unsigned long long)phys;
    for (u32 i = 0; i < len; i++) tmp[i] = 0;
    u32 rd = oldsz < len ? oldsz : len;
    if (rd > 0) hfs_read_file(n, tmp, 0, rd);
    int rc = hfs_write_file_mode(n, tmp, len, m & 0777u, u, g);
    pmm_free_n(phys, npg);
    return rc == 0 ? 0 : -1;
}

int vfs_rename(const char *oldname, const char *newname) {
    char cold[160], cnew[160];
    if (vfs_canonical(oldname, cold, sizeof(cold)) != 0) return -1;
    if (vfs_canonical(newname, cnew, sizeof(cnew)) != 0) return -1;
    if (is_under_dev(cold) || is_under_dev(cnew)) return -1;
    char parent[160];
    if (parent_path(cold, parent, sizeof(parent)) != 0) return -1;
    if (vfs_access(parent, PERM_WRITE) != 0) return -1;
    if (parent_path(cnew, parent, sizeof(parent)) != 0) return -1;
    if (vfs_access(parent, PERM_WRITE) != 0) return -1;
    const char *on = cold + 1;
    const char *nn = cnew + 1;
    if (is_single(on)) {
        for (u32 i = 0; i < romfs_root.count; i++) {
            if (s_strcmp(romfs_root.entries[i].name, on) == 0) return -1;
        }
    }
    u32 m, u, g;
    if (hfs_stat(on, &m, &u, &g) == 0) return hfs_rename(on, nn);
    if (is_single(on) && is_single(nn)) return fat32_rename(on, nn);
    return -1;
}

int vfs_chmod(const char *name, u32 mode) {
    char canon[160];
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return -1;
    if (is_under_dev(canon) || devfs_match(canon) >= 0) return -1;
    u32 cmode, cuid, cgid;
    if (meta_of(canon, &cmode, &cuid, &cgid) != 0) return -1;
    if (!security_is_root() && security_get_uid() != cuid) return -1;
    const char *n = canon + 1;
    if (is_single(n)) {
        for (u32 i = 0; i < romfs_root.count; i++) {
            if (s_strcmp(romfs_root.entries[i].name, n) == 0) return -1;
        }
        if (fat32_exists(n)) return -1; /* no metadata on FAT */
    }
    return hfs_chmod(n, mode);
}

int vfs_chown(const char *name, u32 uid, u32 gid) {
    if (!security_is_root()) return -1;
    char canon[160];
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return -1;
    if (is_under_dev(canon) || devfs_match(canon) >= 0) return -1;
    const char *n = canon + 1;
    if (is_single(n)) {
        for (u32 i = 0; i < romfs_root.count; i++) {
            if (s_strcmp(romfs_root.entries[i].name, n) == 0) return -1;
        }
        if (fat32_exists(n)) return -1;
    }
    return hfs_chown(n, uid, gid);
}

int vfs_is_dir(const char *name) {
    char canon[160];
    if (vfs_canonical(name, canon, sizeof(canon)) != 0) return 0;
    if (s_strcmp(canon, "/") == 0) return 1;
    if (is_dev_dir(canon + 1)) return 1;
    if (devfs_match(canon) >= 0) return 0;
    const char *n = canon + 1;
    u32 m, u, g;
    if (hfs_stat(n, &m, &u, &g) == 0)
        return ((m & HFS_MODE_MASK) == HFS_S_IFDIR) ? 1 : 0;
    if (is_single(n)) {
        for (u32 i = 0; i < fat32_fs.count; i++) {
            if (s_strcmp(fat32_fs.files[i].name, n) == 0)
                return fat32_fs.files[i].is_dir;
        }
    }
    return 0;
}
