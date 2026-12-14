#include "mm.h"
#include "paging.h"
#include "pmm.h"
#include "syscall.h"

u64 user_brk_cur = USER_HEAP_BASE;

typedef struct {
    u64 start;
    u64 end;
    unsigned int used;
} mmap_region_t;

static mmap_region_t mmaps[USER_MMAP_MAX];
static u64 mmap_next = USER_MMAP_BASE;

static u64 page_up(u64 x) { return (x + 0xFFFULL) & ~0xFFFULL; }
static u64 page_down(u64 x) { return x & ~0xFFFULL; }

static int in_mmap(u64 va) {
    for (int i = 0; i < USER_MMAP_MAX; i++)
        if (mmaps[i].used && va >= mmaps[i].start && va < mmaps[i].end)
            return 1;
    return 0;
}

int user_demand_fault(u64 va) {
    va = page_down(va);
    int heap = (va >= USER_HEAP_BASE && va < user_brk_cur);
    if (!heap && !in_mmap(va)) return 0;

    if (paging_user_phys(va)) return 1; /* already mapped */

    u64 phys = pmm_alloc();
    if (!phys) return 0;
    if (paging_map_user_page(va, phys) != 0) {
        pmm_free(phys);
        return 0;
    }
    u8 *pg = (u8*)(unsigned long long)va;
    for (u32 i = 0; i < 4096; i++) pg[i] = 0;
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
            if (!addr) mmap_next = end;
            return start;
        }
    }
    return (u64)-1;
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

    for (u64 p = addr; p < end; p += 0x1000) {
        u64 phys = paging_unmap_page(p);
        if (phys) pmm_free(phys);
    }

    if (addr == mmaps[found].start && end == mmaps[found].end) {
        mmaps[found].used = 0;
        if (end == mmap_next) mmap_next = addr;
    }
    return 0;
}
