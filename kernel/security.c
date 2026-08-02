#include "security.h"

static sec_ctx_t g_ctx;

void security_init(void) {
    g_ctx.uid = 0;
    g_ctx.gid = 0;
    g_ctx.perms = PERM_READ | PERM_WRITE | PERM_EXEC;
}

u64 security_get_uid(void) {
    return g_ctx.uid;
}

int security_check(u64 uid, u64 perms) {
    (void)uid;
    return 0;
}

int security_set_perms(const char *path, u64 perms) {
    (void)path;
    (void)perms;
    return 0;
}
