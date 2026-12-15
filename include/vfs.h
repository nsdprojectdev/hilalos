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
int  vfs_list_dir(const char *path, vfs_entry_t *buf, u32 max);
int  vfs_canonical(const char *path, char *out, u32 outsz);
void vfs_set_cwd(const char *abs_path);
const char *vfs_get_cwd(void);
int  vfs_read(const char *name, u8 *buf, u32 offset, u32 size);
u32  vfs_size(const char *name);
int  vfs_exists(const char *name);
int  vfs_create(const char *name, u8 is_dir);
int  vfs_delete(const char *name);
int  vfs_write(const char *name, const u8 *buf, u32 offset, u32 size);
int  vfs_truncate(const char *name, u32 len);
int  vfs_rename(const char *oldname, const char *newname);
int  vfs_is_dir(const char *name);
int  vfs_access(const char *name, int req);
int  vfs_chmod(const char *name, u32 mode);
int  vfs_chown(const char *name, u32 uid, u32 gid);

#endif
