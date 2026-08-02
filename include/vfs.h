#ifndef VFS_H
#define VFS_H

#include "hilalos.h"

#define VFS_FILE 0
#define VFS_DIR  1

typedef struct {
    char name[64];
    u32  size;
    u8   type;
} vfs_entry_t;

void vfs_init(void);
int  vfs_list(vfs_entry_t *buf, u32 max);
int  vfs_read(const char *name, u8 *buf, u32 offset, u32 size);
u32  vfs_size(const char *name);
int  vfs_exists(const char *name);
int  vfs_create(const char *name, u8 is_dir);
int  vfs_delete(const char *name);
int  vfs_write(const char *name, const u8 *buf, u32 offset, u32 size);
int  vfs_rename(const char *oldname, const char *newname);
int  vfs_is_dir(const char *name);

#endif
