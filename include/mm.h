#ifndef MM_H
#define MM_H

#include "hilalos.h"

/* User virtual layout */
#define USER_HEAP_BASE   0x50000000ULL
#define USER_HEAP_LIMIT  0x60000000ULL
#define USER_MMAP_BASE   0x60000000ULL
#define USER_MMAP_LIMIT  0x70000000ULL
#define USER_MMAP_MAX    16

#define MM_PROT_READ     1
#define MM_PROT_WRITE    2
#define MM_PROT_EXEC     4

/* Current program break (heap end). */
extern u64 user_brk_cur;

/* Called from #PF: returns 1 if va was demand-mapped. */
int user_demand_fault(u64 va);

/* Ensure [addr, addr+len) is user-accessible, demand-mapping pages. */
int user_check_range(u64 addr, u64 len);

u64 user_mmap(u64 addr, u64 len, u64 prot);
int user_munmap(u64 addr, u64 len);

u64 user_shmat(int id);
int user_shmdt(u64 addr);
void user_mm_reset(void);

#endif
