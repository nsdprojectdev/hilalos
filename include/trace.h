#ifndef TRACE_H
#define TRACE_H

#include "hilalos.h"

#define TRACE_COUNT 1024
#define TRACE_MASK (TRACE_COUNT - 1)

typedef enum {
    TID_BOOT_START        = 1,
    TID_BOOT_END          = 2,
    TID_PMM_INIT          = 3,
    TID_PAGING_INIT       = 4,
    TID_HEAP_INIT         = 5,
    TID_DRIVER_LOAD       = 6,
    TID_TASK_INIT         = 7,
    TID_TASK_CREATE       = 8,
    TID_TASK_GO           = 9,
    TID_SCHED_ENTRY       = 10,
    TID_SCHED_EXIT        = 11,
    TID_CONTEXT_SAVE      = 12,
    TID_CONTEXT_RESTORE   = 13,
    TID_BEFORE_IRETQ      = 14,
    TID_TIMER_IRQ         = 15,
    TID_TIMER_EOI         = 16,
    TID_TIMER_LOCKED      = 17,
    TID_TIMER_NULL        = 18,
    TID_SYSCALL           = 19,
    TID_GP_FAULT          = 20,
    TID_PF_FAULT          = 21,
    TID_KEYBOARD_IRQ      = 22,
    TID_YIELD_ENTRY       = 23,
    TID_YIELD_EXIT        = 24,
    TID_IDT_SETUP         = 25,
    TID_GDT_LOAD          = 26,
    TID_PIC_INIT          = 27,
    TID_ACPI_PARSE        = 28,
    TID_VFS_INIT          = 29,
    TID_DISK_PROBE        = 30,
    TID_FB_INIT           = 31,
    TID_CLI_START         = 32,
} trace_id_t;

typedef struct {
    u64 tick;
    u64 id;
    u64 data;
} trace_entry_t;

#ifdef DEBUG

#define TRACE(id)       trace_put((id), 0)
#define TRACE_DATA(id, d) trace_put((id), (u64)(d))

#else

#define TRACE(id)       ((void)0)
#define TRACE_DATA(id, d) ((void)0)

#endif

void trace_init(void);
void trace_put(u64 id, u64 data);
void trace_dump(void);
const char *trace_name(u64 id);

#endif
