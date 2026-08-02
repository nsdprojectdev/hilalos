#ifndef SECURITY_H
#define SECURITY_H

#include "hilalos.h"

#define PERM_READ   1
#define PERM_WRITE  2
#define PERM_EXEC   4

typedef struct {
    u64 uid;
    u64 gid;
    u64 perms;
} sec_ctx_t;

void security_init(void);
u64 security_get_uid(void);
int security_check(u64 uid, u64 perms);
int security_set_perms(const char *path, u64 perms);

#endif
