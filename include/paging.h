#ifndef PAGING_H
#define PAGING_H

#include "hilalos.h"

#define PAGE_P  (1ULL << 0)
#define PAGE_RW (1ULL << 1)
#define PAGE_US (1ULL << 2)
#define PAGE_PS (1ULL << 7)

void paging_init(void);
u64 paging_pml4_phys(void);
void paging_set_user_pml4(u64 pml4);
u64 paging_user_pml4(void);
u64 paging_user_pml4_new(void);
void paging_user_pml4_free(u64 pml4);
u64 paging_user_pml4_clone(u64 src, int (*is_shared)(u64 va));
int paging_map_user_page(u64 virt, u64 phys);
u64 paging_user_phys(u64 virt);
u64 paging_unmap_page(u64 virt);
void paging_map_mmio_uc(u64 phys);

#endif
