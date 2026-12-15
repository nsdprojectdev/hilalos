#include "kmalloc.h"
#include "pmm.h"

#define KMAGIC 0x4B4D414C

typedef struct kmem_hdr {
    u32 magic;
    u32 size;
} hdr_t;

#define MIN_SHIFT 3
#define MAX_SHIFT 11
#define NUM_CLASSES (MAX_SHIFT - MIN_SHIFT + 1)

static void *free_lists[NUM_CLASSES];

/* Slab spinlock (freelist push/pop must be atomic across CPUs).
 * Lock order: sched_lock > slab_lock > pmm_lock. */
static volatile int slab_spin;
static inline void slab_lock(void) {
    while (__atomic_exchange_n((int*)&slab_spin, 1, __ATOMIC_ACQUIRE)) {
        __asm__ volatile("pause" ::: "memory");
    }
}
static inline void slab_unlock(void) {
    __atomic_store_n((int*)&slab_spin, 0, __ATOMIC_RELEASE);
}

static int shift_for(u64 size) {
    int s = MIN_SHIFT - 1;
    size--;
    do { s++; size >>= 1; } while (size);
    if (s < MIN_SHIFT) s = MIN_SHIFT;
    if (s > MAX_SHIFT) s = MAX_SHIFT;
    return s;
}

static int idx_for_shift(int s) { return s - MIN_SHIFT; }

void kmalloc_init(void) {
    for (int i = 0; i < NUM_CLASSES; i++)
        free_lists[i] = NULL;
}

static void *kmalloc_locked(u64 size) {
    if (size == 0) size = 1;
    u64 total = size + sizeof(hdr_t);
    if (total < 16) total = 16;
    int shift = shift_for(total);
    int idx = idx_for_shift(shift);
    u64 block_size = 1ULL << shift;

    if (!free_lists[idx]) {
        u64 page = pmm_alloc();
        if (!page) return NULL;
        int blocks_per_page = 4096 / block_size;
        u8 *p = (u8*)page;
        for (int i = 0; i < blocks_per_page; i++) {
            void **next = (void**)(p + i * block_size);
            *next = free_lists[idx];
            free_lists[idx] = next;
        }
    }

    hdr_t *h = (hdr_t*)free_lists[idx];
    free_lists[idx] = *(void**)h;
    h->magic = KMAGIC;
    h->size = (u32)size;
    return (void*)(h + 1);
}

void *kcalloc(u64 size) {
    u8 *p = (u8*)kmalloc(size);
    if (p) for (u64 i = 0; i < size; i++) p[i] = 0;
    return p;
}

void *krealloc(void *p, u64 size) {
    if (!p) return kmalloc(size);
    if (size == 0) { kfree(p); return NULL; }
    hdr_t *h = (hdr_t*)p - 1;
    if (h->magic != KMAGIC) return NULL;
    u64 old = h->size;
    u8 *new = (u8*)kmalloc(size);
    if (!new) return NULL;
    u64 copy = old < size ? old : size;
    for (u64 i = 0; i < copy; i++) new[i] = ((u8*)p)[i];
    kfree(p);
    return new;
}

static void kfree_locked(void *p) {
    if (!p) return;
    hdr_t *h = (hdr_t*)p - 1;
    if (h->magic != KMAGIC) return;
    h->magic = 0;
    u64 total = h->size + sizeof(hdr_t);
    if (total < 16) total = 16;
    int shift = shift_for(total);
    int idx = idx_for_shift(shift);
    void **next = (void**)h;
    *next = free_lists[idx];
    free_lists[idx] = next;
}
void *kmalloc(u64 size) {
    slab_lock();
    void *r = kmalloc_locked(size);
    slab_unlock();
    return r;
}

void kfree(void *p) {
    slab_lock();
    kfree_locked(p);
    slab_unlock();
}
