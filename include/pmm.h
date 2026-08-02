#ifndef PMM_H
#define PMM_H

#include "hilalos.h"

void pmm_init(bit_table *bit);
u64   pmm_alloc(void);
u64   pmm_alloc_n(u64 n);
void  pmm_free(u64 addr);
void  pmm_free_n(u64 addr, u64 n);
u64   pmm_free_total(void);
void  pmm_mark_used(u64 addr, u64 size);

#endif
