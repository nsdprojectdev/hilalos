#include "mm.h"
#include "paging.h"
#include "pmm.h"
#include "ipc.h"
#include "syscall.h"

u64 user_brk_cur = USER_HEAP_BASE;

typedef struct {
    u64 start;
    u64 end;
    unsigned int used;
    u8 shm;             /* 0 = anonymous, else shm id + 1 */
} mmap_region_t;

static mmap_region_t mmaps[USER_MMAP_MAX];
static u64 mmap_next = USER_MMAP_BASE;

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

/* Release the previous ring3 program's heap and mmap/shm mappings
 * before loading a new ELF. */
void user_mm_reset(void) {
    for (u64 p = USER_HEAP_BASE; p < user_brk_cur; p += 0x1000) {
        u64 phys = paging_unmap_page(p);
        if (phys) pmm_free(phys);
    }
    user_brk_cur = USER_HEAP_BASE;

    for (int i = 0; i < USER_MMAP_MAX; i++) {
        if (!mmaps[i].used) continue;
        int is_shm = mmaps[i].shm != 0;
        for (u64 p = mmaps[i].start; p < mmaps[i].end; p += 0x1000) {
            u64 phys = paging_unmap_page(p);
            if (phys && !is_shm) pmm_free(phys);
        }
        mmaps[i].used = 0;
        mmaps[i].shm = 0;
    }
    mmap_next = USER_MMAP_BASE;
}
