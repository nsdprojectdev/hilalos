#ifndef RESOURCE_H
#define RESOURCE_H

#include "hilalos.h"

void resource_init(void);
u64 resource_mem_total(void);
u64 resource_mem_free(void);
u64 resource_mem_used(void);
u64 resource_cpu_ticks(void);
int resource_disk_count(void);
void resource_tick(void);

#endif
