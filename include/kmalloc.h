#ifndef KMALLOC_H
#define KMALLOC_H

#include "hilalos.h"

void kmalloc_init(void);
void *kmalloc(u64 size);
void *kcalloc(u64 size);
void *krealloc(void *p, u64 size);
void kfree(void *p);
void kmalloc_reclaim(void);

#endif