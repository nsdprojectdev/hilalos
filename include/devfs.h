#ifndef DEVFS_H
#define DEVFS_H

#include "hilalos.h"

#define DEV_NULL     0
#define DEV_ZERO     1
#define DEV_CONSOLE  2
#define DEV_TTY      3
#define DEV_RANDOM   4
#define DEV_KBD      5
#define DEV_COUNT    6

/* Returns device id for "/dev/<name>" (or "dev/<name>"), else -1. */
int devfs_match(const char *path);
const char *devfs_name(int id);
void entropy_add(u32 v);
int devfs_read(int id, u8 *buf, u32 offset, u32 size);
int devfs_write(int id, const u8 *buf, u32 offset, u32 size);
u32 devfs_size(int id);
u32 devfs_mode(int id);

#endif
