#include "security.h"

/* v0.1 user database.  These are demo credentials for a single-system
 * console: the OS has no password hashing or /etc/passwd yet.  They keep
 * user separation honest while the account database is on the roadmap. */
typedef struct {
    const char *name;
    const char *pass;
    u32 uid;
    u32 gid;
} sec_user_t;

static const sec_user_t users[] = {
    { "root",  "hilal", 0,    0    },
    { "nsd",   "nsd",   1000, 1000 },
    { "guest", "guest", 1001, 1001 },
};
#define SEC_USERS ((int)(sizeof(users) / sizeof(users[0])))

static sec_ctx_t g_ctx;

static int s_eq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == *b;
}

void security_init(void) {
    /* The system console starts as root. */
    g_ctx.uid = 0;
    g_ctx.gid = 0;
    g_ctx.perms = PERM_RWX;
}

u64 security_get_uid(void) { return g_ctx.uid; }
u64 security_get_gid(void) { return g_ctx.gid; }
int security_is_root(void) { return g_ctx.uid == 0; }

const char *security_get_name(void) {
    for (int i = 0; i < SEC_USERS; i++)
        if (users[i].uid == g_ctx.uid) return users[i].name;
    return "unknown";
}

int security_login(const char *name, const char *pass) {
    if (!name || !pass) return -1;
    for (int i = 0; i < SEC_USERS; i++) {
        if (!s_eq(name, users[i].name)) continue;
        if (!s_eq(pass, users[i].pass)) return -2;
        g_ctx.uid = users[i].uid;
        g_ctx.gid = users[i].gid;
        return 0;
    }
    return -1;
}

void security_logout(void) {
    /* Drop the console session to the least-privileged account. */
    g_ctx.uid = 1001;
    g_ctx.gid = 1001;
}

int security_mode_check(u64 fuid, u64 fgid, u32 mode, int req) {
    if (g_ctx.uid == 0) return 0; /* root bypass */
    u32 need = 0;
    if (req & PERM_READ)  need |= 4; /* POSIX r */
    if (req & PERM_WRITE) need |= 2; /* POSIX w */
    if (req & PERM_EXEC)  need |= 1; /* POSIX x */
    u32 bits;
    if (g_ctx.uid == fuid) bits = (mode >> 6) & 7;
    else if (g_ctx.gid == fgid) bits = (mode >> 3) & 7;
    else bits = mode & 7;
    return ((bits & need) == need) ? 0 : -1;
}

int security_user_count(void) { return SEC_USERS; }

const char *security_user_name_at(int i) {
    if (i < 0 || i >= SEC_USERS) return "";
    return users[i].name;
}

u64 security_user_uid_at(int i) {
    if (i < 0 || i >= SEC_USERS) return 0;
    return users[i].uid;
}

u64 security_user_gid_at(int i) {
    if (i < 0 || i >= SEC_USERS) return 0;
    return users[i].gid;
}
