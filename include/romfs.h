#ifndef ROMFS_H
#define ROMFS_H

#include "hilalos.h"

typedef struct {
    const char *name;
    const u8   *data;
    u32         size;
} romfs_entry;

typedef struct {
    u32          count;
    const romfs_entry *entries;
} romfs_t;

extern const romfs_t romfs_root;

#endif
