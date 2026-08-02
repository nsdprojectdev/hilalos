#include "resource.h"
#include "pmm.h"

static u64 g_mem_total;
static u64 g_start_tick;
static u64 g_last_tick;

extern u64 isr_get_tick(void);

void resource_init(void) {
    g_mem_total = pmm_free_total();
    g_start_tick = isr_get_tick();
    g_last_tick = g_start_tick;
}

u64 resource_mem_total(void) {
    return g_mem_total;
}

u64 resource_mem_free(void) {
    return pmm_free_total();
}

u64 resource_mem_used(void) {
    return g_mem_total - pmm_free_total();
}

u64 resource_cpu_ticks(void) {
    return isr_get_tick() - g_start_tick;
}

int resource_disk_count(void) {
    return 1;
}

void resource_tick(void) {
    u64 t = isr_get_tick();
    g_last_tick = t;
}
