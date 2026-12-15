#include "pmm.h"
#include "lowmem.h"
#include "panic.h"

#define PMM_BITMAP_ADDR 0x200000ULL /* legacy, unused: bitmap is placed dynamically in pmm_init */

static u64 pmm_total_pages;
static u64 pmm_free_count;
static u8 *pmm_bitmap;

static inline void bitmap_set(u64 page) {
    pmm_bitmap[page / 8] |= (1 << (page % 8));
}

static inline void bitmap_clear(u64 page) {
    pmm_bitmap[page / 8] &= ~(1 << (page % 8));
}

static inline int bitmap_test(u64 page) {
    return (pmm_bitmap[page / 8] >> (page % 8)) & 1;
}

static void mark_range(u64 start, u64 end, int used) {
    if (start >= end) return;
    u64 sp = start / 4096;
    u64 ep = (end + 4095) / 4096;
    if (ep > pmm_total_pages) ep = pmm_total_pages;
    for (u64 p = sp; p < ep; p++) {
        if (used) { if (!bitmap_test(p)) { bitmap_set(p); pmm_free_count--; } }
        else      { if (bitmap_test(p)) { bitmap_clear(p); pmm_free_count++; } }
    }
}

void pmm_init(bit_table *bit) {
    u64 max_addr = 0;
    u64 mmap_base = bit->mmap.addr;
    u64 entry_size = bit->mmap.entry_size;
    u64 count = bit->mmap.entry_count;

    for (u64 i = 0; i < count; i++) {
        u8 *e = (u8*)mmap_base + i * entry_size;
        u32 type = *(u32*)e;
        int ft = (type == 7 || type == 4 || type == 3 || type == 2);
        if (!ft) continue;
        u64 base = *(u64*)(e + 0x08);
        u64 pages = *(u64*)(e + 0x18);
        if (pages > 0x1000000) continue;
        u64 end = base + pages * 4096;
        if (end > max_addr) max_addr = end;
    }
    pmm_total_pages = max_addr / 4096;
    pmm_free_count = 0;
    u64 bitmap_size = (pmm_total_pages + 7) / 8;
    /* Place the bitmap clear of the kernel image+BSS and of the
     * fixed page tables at 0x300000.  (It used to sit at a fixed
     * 0x200000, which the growing kernel BSS eventually overran,
     * silently corrupting globals that landed there.) */
    extern u8 kernel_bin_end[];
    u64 kern_end_r = (((u64)kernel_bin_end) + 0xFFFFULL) & ~0xFFFFULL;
    u64 bitmap_addr = kern_end_r + 0x10000ULL;
    if (bitmap_addr + bitmap_size > 0x300000ULL)
        bitmap_addr = 0x306000ULL + 0x10000ULL; /* after fixed tables */
    pmm_bitmap = (u8*)bitmap_addr;

    for (u64 i = 0; i < bitmap_size; i++) pmm_bitmap[i] = 0xFF;

    u64 kernel_start = 0x100000;
    extern u8 kernel_bin_end[]; u64 kernel_end = (u64)kernel_bin_end;
    u64 bit_start = ((u64)bit) & ~0xFFFULL;
    u64 bit_end = (((u64)bit) + 0x1000) & ~0xFFFULL;
    u64 bitmap_start = bitmap_addr;
    u64 bitmap_end = bitmap_addr + bitmap_size;
    u64 mmap_start = bit->mmap.addr;
    u64 mmap_end = bit->mmap.addr + bit->mmap.size;
    u64 fb_start = bit->fb.addr;
    u64 fb_end = fb_start + (u64)bit->fb.pitch * bit->fb.height;

    for (u64 i = 0; i < count; i++) {
        u8 *e = (u8*)mmap_base + i * entry_size;
        u32 type = *(u32*)e;
        u64 base = *(u64*)(e + 0x08);
        u64 pages = *(u64*)(e + 0x18);
        u64 start = base;
        u64 end = start + pages * 4096;

        int free_type = 0;
        if (type == 7)                    free_type = 1;
        else if (type == 3)               free_type = 1;
        else if (type == 4)               free_type = 1;
        else if (type == 2)               free_type = 1;

        if (free_type && pages <= 0x1000000) {
            mark_range(start, end, 0);
        }
    }

    mark_range(0x000000, 0x080000, 1);
    mark_range(bit_start, bit_end, 1);
    mark_range(kernel_start, kernel_end, 1);
    mark_range(0x300000, 0x306000, 1);
    /* Reserve the fixed low-memory pages (see lowmem.h) so the
     * allocator can never hand them to a driver or stack. */
    mark_range(LOWMEM_SMP_TRAMPOLINE_ADDR, LOWMEM_SMP_TRAMPOLINE_ADDR + 0x1000, 1);
    mark_range(LOWMEM_STAGE2_MAGIC_ADDR, LOWMEM_STAGE2_MAGIC_ADDR + 0x1000, 1);
    mark_range(bitmap_start, bitmap_end, 1);
    mark_range(mmap_start, mmap_end, 1);
    mark_range(fb_start, fb_end, 1);

    /* Boot-time low-memory layout verification (lowmem.h): fixed
     * ranges must be disjoint, and the stage2 SK magic must be
     * where stage2.asm put it (guards asm/C constant drift). */
    {
        u64 ranges[6][2] = {
            { LOWMEM_KERNEL_STAGING_BASE, LOWMEM_KERNEL_STAGING_END },
            { LOWMEM_SMP_TRAMPOLINE_ADDR, LOWMEM_SMP_TRAMPOLINE_ADDR + 0x1000 },
            { LOWMEM_STAGE2_MAGIC_ADDR, LOWMEM_STAGE2_MAGIC_ADDR + 0x1000 },
            { LOWMEM_PAGE_TABLES_BASE, LOWMEM_PAGE_TABLES_END },
            { bitmap_addr, bitmap_addr + bitmap_size },
            { kernel_start, kernel_end },
        };
        for (int i = 0; i < 6; i++)
            for (int j = i + 1; j < 6; j++)
                if (ranges[i][0] < ranges[j][1] && ranges[j][0] < ranges[i][1])
                    panic("lowmem overlap");
        if (*(volatile u16 *)(unsigned long long)LOWMEM_STAGE2_MAGIC_ADDR !=
            (u16)LOWMEM_STAGE2_MAGIC_WORD)
            panic("stage2 magic missing");
    }
}

/* Global PMM spinlock: bitmap test+set must be atomic across
 * CPUs or two tasks can be handed the same page (observed as
 * vanishing tasks once APs started allocating).  Lock order:
 * sched_lock > slab_lock > pmm_lock (never inverted). */
static volatile int pmm_spin;
static inline void pmm_lock(void) {
    while (__atomic_exchange_n((int*)&pmm_spin, 1, __ATOMIC_ACQUIRE)) {
        __asm__ volatile("pause" ::: "memory");
    }
}
static inline void pmm_unlock(void) {
    __atomic_store_n((int*)&pmm_spin, 0, __ATOMIC_RELEASE);
}

static u64 pmm_alloc_locked(void) {
    for (u64 p = 0; p < pmm_total_pages; p++) {
        if (!bitmap_test(p)) {
            bitmap_set(p);
            pmm_free_count--;
            return p * 4096;
        }
    }
    return 0;
}

static u64 pmm_alloc_n_locked(u64 n) {
    if (n == 0) return 0;
    u64 run = 0;
    for (u64 p = 0; p < pmm_total_pages; p++) {
        if (!bitmap_test(p)) {
            run++;
            if (run == n) {
                u64 start = (p - n + 1) * 4096;
                for (u64 i = 0; i < n; i++)
                    bitmap_set((start / 4096) + i);
                pmm_free_count -= n;
                return start;
            }
        } else {
            run = 0;
        }
    }
    return 0;
}

static void pmm_free_locked(u64 addr) {
    u64 page = addr / 4096;
    if (page >= pmm_total_pages) return;
    if (bitmap_test(page)) {
        bitmap_clear(page);
        pmm_free_count++;
    }
}

static void pmm_free_n_locked(u64 addr, u64 n) {
    for (u64 i = 0; i < n; i++)
        pmm_free_locked(addr + i * 4096);
}

u64 pmm_alloc(void) {
    pmm_lock();
    u64 r = pmm_alloc_locked();
    pmm_unlock();
    return r;
}

u64 pmm_alloc_n(u64 n) {
    pmm_lock();
    u64 r = pmm_alloc_n_locked(n);
    pmm_unlock();
    return r;
}

void pmm_free(u64 addr) {
    pmm_lock();
    pmm_free_locked(addr);
    pmm_unlock();
}

void pmm_free_n(u64 addr, u64 n) {
    pmm_lock();
    pmm_free_n_locked(addr, n);
    pmm_unlock();
}

u64 pmm_free_total(void) {
    return pmm_free_count * 4096;
}

void pmm_mark_used(u64 addr, u64 size) {
    pmm_lock();
    mark_range(addr, addr + size, 1);
    pmm_unlock();
}
