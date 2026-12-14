#include "hlp.h"
#include "hfs.h"
#include "vfs.h"
#include "security.h"
#include "io.h"

extern volatile u64 tick;

static u8  g_payload[HLP_MAX_PAYLOAD];
static u8  g_db[sizeof(pkg_db_hdr_t) + PKG_MAX_PACKAGES * sizeof(pkg_rec_t)];
static int g_db_count;

static u32 s_len(const char *s) {
    u32 n = 0;
    while (s[n]) n++;
    return n;
}

static int s_eq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == 0 && *b == 0;
}

static void s_cpy(char *d, const char *s, u32 max) {
    u32 i = 0;
    while (s[i] && i + 1 < max) { d[i] = s[i]; i++; }
    while (i < max) d[i++] = 0;
}

static int s_ends_with_hlp(const char *name) {
    u32 n = s_len(name);
    if (n < 5) return 0;
    const char *e = name + n - 4;
    return e[0] == '.' &&
           (e[1] == 'H' || e[1] == 'h') &&
           (e[2] == 'L' || e[2] == 'l') &&
           (e[3] == 'P' || e[3] == 'p');
}

static void print_oct(u32 v) {
    char buf[12];
    int n = 0;
    if (v == 0) { ser_putc('0'); return; }
    while (v && n < 12) { buf[n++] = (char)('0' + (v & 7u)); v >>= 3; }
    while (n > 0) ser_putc(buf[--n]);
}

static u32 crc32c(const u8 *d, u32 n) {
    u32 crc = 0xFFFFFFFFu;
    for (u32 i = 0; i < n; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0x82F63B78u & (0u - (crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

static pkg_rec_t *db_rec(int i) {
    return (pkg_rec_t *)(g_db + sizeof(pkg_db_hdr_t) + (u32)i * sizeof(pkg_rec_t));
}

static int db_load(void) {
    g_db_count = 0;
    for (u32 i = 0; i < sizeof(g_db); i++) g_db[i] = 0;
    u32 sz = vfs_size(PKG_DB_FILE);
    if (sz < sizeof(pkg_db_hdr_t) || sz > sizeof(g_db)) return 0;
    int r = vfs_read(PKG_DB_FILE, g_db, 0, sizeof(g_db));
    if (r < (int)sizeof(pkg_db_hdr_t)) return 0;
    pkg_db_hdr_t h;
    for (u32 i = 0; i < sizeof(h); i++) ((u8 *)&h)[i] = g_db[i];
    if (h.magic != PKG_DB_MAGIC) return 0;
    if (h.count > PKG_MAX_PACKAGES) h.count = PKG_MAX_PACKAGES;
    g_db_count = (int)h.count;
    return g_db_count;
}

static int db_save(void) {
    pkg_db_hdr_t h;
    h.magic = PKG_DB_MAGIC;
    h.count = (u32)g_db_count;
    for (u32 i = 0; i < sizeof(h); i++) g_db[i] = ((u8 *)&h)[i];
    u32 sz = (u32)sizeof(pkg_db_hdr_t) + (u32)g_db_count * (u32)sizeof(pkg_rec_t);
    return hfs_write_file(PKG_DB_FILE, g_db, sz);
}

static int db_find(const char *name) {
    for (int i = 0; i < g_db_count; i++) {
        char n[HLP_NAME_MAX + 1];
        for (u32 j = 0; j < HLP_NAME_MAX; j++) n[j] = db_rec(i)->name[j];
        n[HLP_NAME_MAX] = 0;
        if (s_eq(n, name)) return i;
    }
    return -1;
}

static void rec_set_str(char *dst, const char *src, u32 max) {
    u32 i = 0;
    while (src[i] && i + 1 < max) { dst[i] = src[i]; i++; }
    while (i < max) dst[i++] = 0;
}

static int valid_name(const char *name) {
    u32 n = s_len(name);
    if (n == 0 || n > HLP_NAME_MAX) return 0;
    for (u32 i = 0; i < n; i++)
        if (name[i] == '/' || name[i] == '\\') return 0;
    return 1;
}

static void print_rec(int i) {
    pkg_rec_t *r = db_rec(i);
    char name[HLP_NAME_MAX + 1], ver[HLP_VER_MAX + 1], desc[HLP_DESC_MAX + 1];
    for (u32 j = 0; j < HLP_NAME_MAX; j++) name[j] = r->name[j];
    name[HLP_NAME_MAX] = 0;
    for (u32 j = 0; j < HLP_VER_MAX; j++) ver[j] = r->ver[j];
    ver[HLP_VER_MAX] = 0;
    for (u32 j = 0; j < HLP_DESC_MAX; j++) desc[j] = r->desc[j];
    desc[HLP_DESC_MAX] = 0;
    ser_puts("  ");
    ser_puts(name);
    ser_puts("  ");
    ser_puts(ver);
    ser_puts("  files=");
    ser_dec(r->file_count);
    if (desc[0]) {
        ser_puts("  ");
        ser_puts(desc);
    }
    ser_putc('\n');
}

static int hfs_exists(const char *name) {
    u32 m, u, g;
    return hfs_stat(name, &m, &u, &g) == 0;
}

/* Ensure the target is HFS (or absent).  A ROMFS/FAT32 file with the same
 * name would shadow the installed file. */
static int target_ok(const char *name) {
    if (hfs_exists(name)) return 1;
    if (vfs_exists(name)) {
        ser_puts("pkg: name shadowed by ROMFS/FAT32/dev: ");
        ser_puts(name);
        ser_putc('\n');
        return 0;
    }
    return 1;
}

int pkg_install(const char *path) {
    if (!security_is_root()) {
        ser_puts("pkg: permission denied (root only)\n");
        return -1;
    }
    if (!path || !path[0]) {
        ser_puts("usage: pkg install <file.hlp>\n");
        return -1;
    }
    u32 total = vfs_size(path);
    if (total < sizeof(hlp_header_t)) {
        ser_puts("pkg: file not found or too small\n");
        return -1;
    }
    if (total > sizeof(hlp_header_t) + HLP_MAX_PAYLOAD) {
        ser_puts("pkg: package too large\n");
        return -1;
    }
    hlp_header_t h;
    if (vfs_read(path, (u8 *)&h, 0, sizeof(h)) != (int)sizeof(h)) {
        ser_puts("pkg: header read failed\n");
        return -1;
    }
    if (h.magic != HLP_MAGIC || h.version != HLP_VERSION ||
        h.header_size != sizeof(hlp_header_t)) {
        ser_puts("pkg: bad header (not an HLP1 package)\n");
        return -1;
    }
    if (h.file_count == 0 || h.file_count > HLP_MAX_FILES) {
        ser_puts("pkg: bad file count\n");
        return -1;
    }
    if (h.payload_size > HLP_MAX_PAYLOAD ||
        h.payload_size > total - sizeof(hlp_header_t)) {
        ser_puts("pkg: truncated payload\n");
        return -1;
    }
    if (vfs_read(path, g_payload, sizeof(hlp_header_t), h.payload_size)
            != (int)h.payload_size) {
        ser_puts("pkg: payload read failed\n");
        return -1;
    }
    if (crc32c(g_payload, h.payload_size) != h.payload_crc) {
        ser_puts("pkg: payload CRC mismatch\n");
        return -1;
    }
    u32 table = h.file_count * (u32)sizeof(hlp_entry_t);
    if (table > h.payload_size) {
        ser_puts("pkg: bad entry table\n");
        return -1;
    }
    hlp_entry_t *ents = (hlp_entry_t *)g_payload;
    for (u32 i = 0; i < h.file_count; i++) {
        char name[HLP_NAME_MAX + 1];
        for (u32 j = 0; j < HLP_NAME_MAX; j++) name[j] = ents[i].name[j];
        name[HLP_NAME_MAX] = 0;
        if (!valid_name(name)) {
            ser_puts("pkg: invalid file name in package\n");
            return -1;
        }
        if (ents[i].offset < table ||
            ents[i].offset > h.payload_size ||
            ents[i].size > h.payload_size - ents[i].offset) {
            ser_puts("pkg: bad file offset\n");
            return -1;
        }
        if (!target_ok(name)) return -1;
    }

    char pkgname[HLP_NAME_MAX + 1], pkgver[HLP_VER_MAX + 1], pkgdesc[HLP_DESC_MAX + 1];
    for (u32 j = 0; j < HLP_NAME_MAX; j++) pkgname[j] = h.name[j];
    pkgname[HLP_NAME_MAX] = 0;
    for (u32 j = 0; j < HLP_VER_MAX; j++) pkgver[j] = h.ver[j];
    pkgver[HLP_VER_MAX] = 0;
    for (u32 j = 0; j < HLP_DESC_MAX; j++) pkgdesc[j] = h.desc[j];
    pkgdesc[HLP_DESC_MAX] = 0;
    if (!valid_name(pkgname)) s_cpy(pkgname, "package", sizeof(pkgname));

    ser_puts("pkg: installing ");
    ser_puts(pkgname);
    if (pkgver[0]) { ser_puts(" "); ser_puts(pkgver); }
    ser_puts(" (");
    ser_dec(h.file_count);
    ser_puts(" files)\n");

    db_load();
    int old = db_find(pkgname);
    if (old >= 0) {
        /* On upgrade, drop old files that are not part of the new payload. */
        pkg_rec_t *r = db_rec(old);
        for (u32 f = 0; f < r->file_count && f < HLP_MAX_FILES; f++) {
            char oldname[HLP_NAME_MAX + 1];
            for (u32 j = 0; j < HLP_NAME_MAX; j++) oldname[j] = r->files[f][j];
            oldname[HLP_NAME_MAX] = 0;
            if (!oldname[0]) continue;
            int keep = 0;
            for (u32 i = 0; i < h.file_count; i++) {
                char nname[HLP_NAME_MAX + 1];
                for (u32 j = 0; j < HLP_NAME_MAX; j++) nname[j] = ents[i].name[j];
                nname[HLP_NAME_MAX] = 0;
                if (s_eq(oldname, nname)) { keep = 1; break; }
            }
            if (!keep) hfs_unlink(oldname);
        }
    }

    int installed = 0;
    for (u32 i = 0; i < h.file_count; i++) {
        char name[HLP_NAME_MAX + 1];
        for (u32 j = 0; j < HLP_NAME_MAX; j++) name[j] = ents[i].name[j];
        name[HLP_NAME_MAX] = 0;
        u32 mode = ents[i].mode & 0777u;
        if (mode == 0) mode = 0644;
        int rc = hfs_write_file(name, g_payload + ents[i].offset, ents[i].size);
        if (rc == 0) rc = hfs_chmod(name, mode);
        if (rc != 0) {
            ser_puts("pkg: failed to install ");
            ser_puts(name);
            ser_puts(" (rollback)\n");
            for (int k = 0; k < installed; k++) {
                char rn[HLP_NAME_MAX + 1];
                for (u32 j = 0; j < HLP_NAME_MAX; j++) rn[j] = ents[k].name[j];
                rn[HLP_NAME_MAX] = 0;
                hfs_unlink(rn);
            }
            return -1;
        }
        ser_puts("  + ");
        ser_puts(name);
        ser_puts("  ");
        ser_dec(ents[i].size);
        ser_puts(" bytes  mode=");
        print_oct(mode);
        ser_putc('\n');
        installed++;
    }

    int slot = old;
    if (slot < 0) {
        if (g_db_count >= PKG_MAX_PACKAGES) {
            ser_puts("pkg: package database full\n");
            return -1;
        }
        slot = g_db_count++;
    }
    pkg_rec_t *r = db_rec(slot);
    for (u32 i = 0; i < sizeof(*r); i++) ((u8 *)r)[i] = 0;
    rec_set_str(r->name, pkgname, HLP_NAME_MAX);
    rec_set_str(r->ver, pkgver, HLP_VER_MAX);
    rec_set_str(r->desc, pkgdesc, HLP_DESC_MAX);
    r->file_count = h.file_count;
    r->installed = (u32)tick;
    for (u32 i = 0; i < h.file_count; i++)
        rec_set_str(r->files[i], ents[i].name, HLP_NAME_MAX);
    if (db_save() != 0) {
        ser_puts("pkg: warning: package database write failed\n");
        return -1;
    }
    ser_puts("pkg: installed ");
    ser_puts(pkgname);
    ser_putc('\n');
    return 0;
}

int pkg_remove(const char *name) {
    if (!security_is_root()) {
        ser_puts("pkg: permission denied (root only)\n");
        return -1;
    }
    if (!name || !name[0]) {
        ser_puts("usage: pkg remove <name>\n");
        return -1;
    }
    db_load();
    int i = db_find(name);
    if (i < 0) {
        ser_puts("pkg: not installed\n");
        return -1;
    }
    pkg_rec_t *r = db_rec(i);
    for (u32 f = 0; f < r->file_count && f < HLP_MAX_FILES; f++) {
        char fn[HLP_NAME_MAX + 1];
        for (u32 j = 0; j < HLP_NAME_MAX; j++) fn[j] = r->files[f][j];
        fn[HLP_NAME_MAX] = 0;
        if (!fn[0]) continue;
        int rc = hfs_unlink(fn);
        ser_puts("  - ");
        ser_puts(fn);
        ser_puts(rc == 0 ? "\n" : " (missing)\n");
    }
    for (int k = i; k < g_db_count - 1; k++) {
        u8 *dst = (u8 *)db_rec(k);
        u8 *src = (u8 *)db_rec(k + 1);
        for (u32 b = 0; b < sizeof(pkg_rec_t); b++) dst[b] = src[b];
    }
    g_db_count--;
    if (db_save() != 0) {
        ser_puts("pkg: warning: package database write failed\n");
        return -1;
    }
    ser_puts("pkg: removed ");
    ser_puts(name);
    ser_putc('\n');
    return 0;
}

int pkg_list(void) {
    if (db_load() <= 0) {
        ser_puts("pkg: no packages installed\n");
        return 0;
    }
    ser_puts("pkg: ");
    ser_dec((u64)g_db_count);
    ser_puts(" package(s) installed\n");
    for (int i = 0; i < g_db_count; i++) print_rec(i);
    return 0;
}

typedef struct {
    char names[16][HLP_NAME_MAX + 1];
    int n;
} store_ctx_t;

static void store_cb(const char *name, u32 type, u64 size, u32 mode, void *ctx) {
    (void)size; (void)mode;
    store_ctx_t *c = (store_ctx_t *)ctx;
    if (type != 1 || c->n >= 16) return;
    if (!s_ends_with_hlp(name)) return;
    s_cpy(c->names[c->n], name, HLP_NAME_MAX + 1);
    c->n++;
}

int pkg_store(void) {
    store_ctx_t c;
    c.n = 0;
    for (u32 i = 0; i < sizeof(c); i++) ((u8 *)&c)[i] = 0;
    if (hfs_readdir("", store_cb, &c) < 0) {
        ser_puts("pkg: cannot read HFS\n");
        return -1;
    }
    if (c.n == 0) {
        ser_puts("pkg: no .hlp packages found in HFS root\n");
        return 0;
    }
    ser_puts("pkg store: ");
    ser_dec((u64)c.n);
    ser_puts(" package file(s)\n");
    for (int i = 0; i < c.n; i++) {
        hlp_header_t h;
        int ok = vfs_read(c.names[i], (u8 *)&h, 0, sizeof(h)) == (int)sizeof(h) &&
                 h.magic == HLP_MAGIC && h.version == HLP_VERSION;
        ser_puts("  ");
        ser_puts(c.names[i]);
        ser_puts("  ");
        if (!ok) {
            ser_puts("(invalid header)\n");
            continue;
        }
        char name[HLP_NAME_MAX + 1], ver[HLP_VER_MAX + 1], desc[HLP_DESC_MAX + 1];
        for (u32 j = 0; j < HLP_NAME_MAX; j++) name[j] = h.name[j];
        name[HLP_NAME_MAX] = 0;
        for (u32 j = 0; j < HLP_VER_MAX; j++) ver[j] = h.ver[j];
        ver[HLP_VER_MAX] = 0;
        for (u32 j = 0; j < HLP_DESC_MAX; j++) desc[j] = h.desc[j];
        desc[HLP_DESC_MAX] = 0;
        ser_puts(name);
        if (ver[0]) { ser_puts(" "); ser_puts(ver); }
        if (desc[0]) { ser_puts("  "); ser_puts(desc); }
        ser_putc('\n');
    }
    ser_puts("pkg: install with 'pkg install <file.hlp>'\n");
    return 0;
}
