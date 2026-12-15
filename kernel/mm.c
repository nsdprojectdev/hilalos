#include "mm.h"
#include "paging.h"
#include "pmm.h"
#include "ipc.h"
#include "syscall.h"

static mm_proc_t proc_pool[USER_PROC_MAX] = {
    { .mmap_next = USER_MMAP_BASE, .brk = USER_HEAP_BASE,
      .pml4_phys = 0x300000ULL, .own_pml4 = 0 }, /* slot 0: master tables */
};
static int proc_inuse[USER_PROC_MAX] = { 1 };
mm_proc_t *user_current = &proc_pool[0];

#define mmaps (user_current->regions)
#define mmap_next (user_current->mmap_next)

static u64 page_up(u64 x) { return (x + 0xFFFULL) & ~0xFFFULL; }
static u64 page_down(u64 x) { return x & ~0xFFFULL; }

static int find_region(u64 va) {
    for (int i = 0; i < USER_MMAP_MAX; i++)
        if (mmaps[i].used && va >= mmaps[i].start && va < mmaps[i].end)
            return i;
    return -1;
}

int user_demand_fault(u64 va) {
    va = page_down(va);
    int heap = (va >= USER_HEAP_BASE && va < user_brk_cur);
    int reg = heap ? -1 : find_region(va);
    if (!heap && reg < 0) return 0;

    if (paging_user_phys(va)) return 1; /* already mapped */

    u64 phys;
    int owned = 0;
    if (reg >= 0 && mmaps[reg].shm) {
        phys = ipc_shm_phys((int)mmaps[reg].shm - 1,
                            (u32)((va - mmaps[reg].start) >> 12));
        if (!phys) return 0;
    } else {
        phys = pmm_alloc();
        if (!phys) return 0;
        owned = 1;
    }

    if (paging_map_user_page(va, phys) != 0) {
        if (owned) pmm_free(phys);
        return 0;
    }
    if (owned) {
        u8 *pg = (u8*)(unsigned long long)va;
        for (u32 i = 0; i < 4096; i++) pg[i] = 0;
    }
    return 1;
}

int user_check_range(u64 addr, u64 len) {
    if (len == 0) return 1;
    if (addr < 0x1000) return 0;
    if (addr + len < addr) return 0;
    u64 end = addr + len - 1;
    u64 last = page_down(end);
    for (u64 p = page_down(addr); ; p += 0x1000) {
        if (!paging_user_phys(p)) {
            if (!user_demand_fault(p)) return 0;
        }
        if (p >= last) break;
    }
    return 1;
}

u64 user_mmap(u64 addr, u64 len, u64 prot) {
    (void)prot;
    if (len == 0) return (u64)-1;
    len = page_up(len);
    u64 start = addr ? page_down(addr) : mmap_next;
    u64 end = start + len;
    if (end < start || start < USER_MMAP_BASE || end > USER_MMAP_LIMIT)
        return (u64)-1;

    for (int i = 0; i < USER_MMAP_MAX; i++) {
        if (mmaps[i].used &&
            start < mmaps[i].end && end > mmaps[i].start)
            return (u64)-1;
    }
    for (int i = 0; i < USER_MMAP_MAX; i++) {
        if (!mmaps[i].used) {
            mmaps[i].start = start;
            mmaps[i].end = end;
            mmaps[i].used = 1;
            mmaps[i].shm = 0;
            if (!addr) mmap_next = end;
            return start;
        }
    }
    return (u64)-1;
}

/* Map a shared-memory segment into the user address space. */
u64 user_shmat(int id) {
    int sz = ipc_shm_size(id);
    if (sz <= 0) return (u64)-1;
    u64 len = page_up((u64)sz);
    u64 start = mmap_next;
    u64 end = start + len;
    if (end < start || start < USER_MMAP_BASE || end > USER_MMAP_LIMIT)
        return (u64)-1;
    for (int i = 0; i < USER_MMAP_MAX; i++) {
        if (mmaps[i].used &&
            start < mmaps[i].end && end > mmaps[i].start)
            return (u64)-1;
    }
    for (int i = 0; i < USER_MMAP_MAX; i++) {
        if (!mmaps[i].used) {
            mmaps[i].start = start;
            mmaps[i].end = end;
            mmaps[i].used = 1;
            mmaps[i].shm = (u8)(id + 1);
            mmap_next = end;
            return start;
        }
    }
    return (u64)-1;
}

int user_shmdt(u64 addr) {
    if (addr & 0xFFF) return -1;
    for (int i = 0; i < USER_MMAP_MAX; i++) {
        if (mmaps[i].used && mmaps[i].shm && mmaps[i].start == addr) {
            for (u64 p = mmaps[i].start; p < mmaps[i].end; p += 0x1000)
                (void)paging_unmap_page(p);
            u64 end = mmaps[i].end;
            mmaps[i].used = 0;
            mmaps[i].shm = 0;
            if (end == mmap_next) mmap_next = addr;
            return 0;
        }
    }
    return -1;
}

int user_munmap(u64 addr, u64 len) {
    if (len == 0) return -1;
    addr = page_down(addr);
    len = page_up(len);
    u64 end = addr + len;
    if (end < addr) return -1;

    int found = -1;
    for (int i = 0; i < USER_MMAP_MAX; i++) {
        if (mmaps[i].used && addr >= mmaps[i].start && end <= mmaps[i].end) {
            found = i;
            break;
        }
    }
    if (found < 0) return -1;

    int is_shm = mmaps[found].shm != 0;
    if (is_shm && (addr != mmaps[found].start || end != mmaps[found].end))
        return -1; /* shared mappings must be released as a whole */

    for (u64 p = addr; p < end; p += 0x1000) {
        u64 phys = paging_unmap_page(p);
        if (phys && !is_shm) pmm_free(phys);
    }

    if (addr == mmaps[found].start && end == mmaps[found].end) {
        mmaps[found].used = 0;
        mmaps[found].shm = 0;
        if (end == mmap_next) mmap_next = addr;
    }
    return 0;
}

u64 user_pml4_phys(void) { return user_current->pml4_phys; }

/* Start a fresh user process: unmap shm regions of the old space
 * (so the table walk does not free ipc-owned pages), dispose of
 * the old per-process page tables, and switch to a brand-new PML4
 * whose kernel half mirrors the master.  Frees the old user data
 * pages through the table walk (ELF image, heap, anon mmap). */
void user_mm_reset(void) {
    for (int i = 0; i < USER_MMAP_MAX; i++) {
        if (!user_current->regions[i].used || !user_current->regions[i].shm)
            continue;
        for (u64 p = user_current->regions[i].start;
             p < user_current->regions[i].end; p += 0x1000)
            (void)paging_unmap_page(p);
    }
    u64 np = paging_user_pml4_new();
    if (!np) return; /* out of memory: keep old space (should not happen) */
    if (user_current->own_pml4)
        paging_user_pml4_free(user_current->pml4_phys);
    user_current->pml4_phys = np;
    user_current->own_pml4 = 1;
    paging_set_user_pml4(np);

    for (int i = 0; i < USER_MMAP_MAX; i++) {
        user_current->regions[i].used = 0;
        user_current->regions[i].shm = 0;
        user_current->regions[i].start = 0;
        user_current->regions[i].end = 0;
    }
    mmap_next = USER_MMAP_BASE;
    user_current->brk = USER_HEAP_BASE;
}

static mm_proc_t *clone_parent_ctx;

static int clone_is_shm(u64 va) {
    mm_proc_t *p = clone_parent_ctx;
    for (int i = 0; i < USER_MMAP_MAX; i++)
        if (p->regions[i].used && p->regions[i].shm &&
            va >= p->regions[i].start && va < p->regions[i].end)
            return 1;
    return 0;
}

int user_proc_slot(mm_proc_t *p) {
    for (int i = 0; i < USER_PROC_MAX; i++)
        if (&proc_pool[i] == p) return i;
    return -1;
}

/* Deep-copy a process: address space (shm pages shared), regions,
 * brk and mmap cursor.  The clone is not activated. */
mm_proc_t *user_proc_clone(mm_proc_t *parent) {
    int slot = -1;
    for (int i = 0; i < USER_PROC_MAX; i++)
        if (!proc_inuse[i]) { slot = i; break; }
    if (slot < 0) return 0;
    clone_parent_ctx = parent;
    u64 npml4 = paging_user_pml4_clone(parent->pml4_phys, clone_is_shm);
    clone_parent_ctx = 0;
    if (!npml4) return 0;
    mm_proc_t *c = &proc_pool[slot];
    *c = *parent;
    c->pml4_phys = npml4;
    c->own_pml4 = 1;
    /* fork-tree fields start clean (*c inherited the parent's) */
    c->parent = 0;
    c->first_child = 0;
    c->next_sibling = 0;
    c->active_child = 0;
    c->is_zombie = 0;
    c->exit_status = 0;
    proc_inuse[slot] = 1;
    return c;
}

/* Unmap p's shm regions (in its own tables), free its tables and
 * private data pages, and release the pool slot.  Activation
 * (user_current/CR3) is the caller's job. */
void user_proc_dispose_addr(mm_proc_t *p) {
    if (!p) return;
    u64 saved = paging_user_pml4();
    if (p->own_pml4) paging_set_user_pml4(p->pml4_phys);
    for (int i = 0; i < USER_MMAP_MAX; i++) {
        if (!p->regions[i].used || !p->regions[i].shm) continue;
        for (u64 va = p->regions[i].start; va < p->regions[i].end; va += 0x1000)
            (void)paging_unmap_page(va);
    }
    if (p->own_pml4) paging_user_pml4_free(p->pml4_phys);
    paging_set_user_pml4(saved);
    p->own_pml4 = 0;
    p->pml4_phys = 0;
    p->brk = USER_HEAP_BASE;
    {
        mm_proc_t *save = user_current;
        user_current = p;
        mmap_next = USER_MMAP_BASE;
        user_current = save;
    }
    for (int i = 0; i < USER_MMAP_MAX; i++) {
        p->regions[i].used = 0;
        p->regions[i].shm = 0;
    }
}

/* Release the pool slot for reaping (slot 0, the initial
 * process, is never recycled). */
void user_proc_free_slot(mm_proc_t *p) {
    int s = user_proc_slot(p);
    if (s > 0) proc_inuse[s] = 0;
}

void user_proc_dispose(mm_proc_t *p) {
    if (!p) return;
    user_proc_dispose_addr(p);
    user_proc_free_slot(p);
}
