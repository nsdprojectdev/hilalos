#ifndef MM_H
#define MM_H

#include "hilalos.h"
#include "syscall.h"

/* User virtual layout */
#define USER_HEAP_BASE   0x50000000ULL
#define USER_HEAP_LIMIT  0x60000000ULL
#define USER_MMAP_BASE   0x60000000ULL
#define USER_MMAP_LIMIT  0x70000000ULL
#define USER_MMAP_MAX    16

#define MM_PROT_READ     1
#define MM_PROT_WRITE    2
#define MM_PROT_EXEC     4

/* Per-process user-memory state.  The kernel half of each process
 * PML4 mirrors the master tables; the user half is private. */
typedef struct {
    u64 start;
    u64 end;
    unsigned int used;
    u8 shm;             /* 0 = anonymous, else shm id + 1 */
} mmap_region_t;

typedef struct mm_proc {
    mmap_region_t regions[USER_MMAP_MAX];
    u64 mmap_next;
    u64 brk;
    u64 pml4_phys;
    int own_pml4;
    /* Fork tree (nested coroutine model).  A process with an
     * active_child is suspended inside its saved_frame while the
     * child subtree runs; exited children remain as zombie
     * skeletons in first_child list until wait() reaps them. */
    struct mm_proc *parent;
    struct mm_proc *first_child;
    struct mm_proc *next_sibling;
    struct mm_proc *active_child;
    syscall_frame_t saved_frame;
    int is_zombie;
    int exit_status;
} mm_proc_t;

extern mm_proc_t *user_current;

#define USER_PROC_MAX 16
int user_proc_slot(mm_proc_t *p);
mm_proc_t *user_proc_clone(mm_proc_t *parent);
void user_proc_dispose(mm_proc_t *p);
void user_proc_dispose_addr(mm_proc_t *p);
void user_proc_free_slot(mm_proc_t *p);

/* Current program break (heap end) of the active user process. */
#define user_brk_cur (user_current->brk)

u64 user_pml4_phys(void);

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
