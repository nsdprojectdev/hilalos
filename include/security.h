#ifndef SECURITY_H
#define SECURITY_H

#include "hilalos.h"

#define PERM_READ   1
#define PERM_WRITE  2
#define PERM_EXEC   4
#define PERM_RWX    (PERM_READ | PERM_WRITE | PERM_EXEC)

typedef struct {
    u64 uid;
    u64 gid;
    u64 perms;
} sec_ctx_t;

void security_init(void);

u64  security_get_uid(void);
u64  security_get_gid(void);
const char *security_get_name(void);
int  security_is_root(void);

/* Demo account database (credentials are compiled in; see README). */
int  security_login(const char *name, const char *pass);
void security_logout(void);

/* POSIX-style owner/group/other permission test. Root bypasses checks. */
int  security_mode_check(u64 fuid, u64 fgid, u32 mode, int req);

int  security_user_count(void);
const char *security_user_name_at(int i);
u64  security_user_uid_at(int i);
u64  security_user_gid_at(int i);

#endif
