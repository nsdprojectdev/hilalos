#include "trace.h"
#include "io.h"
#include "panic.h"

trace_entry_t trace_buf[TRACE_COUNT];
volatile u64 trace_head;

void trace_init(void) {
    trace_head = 0;
}

void trace_put(u64 id, u64 data) {
    extern volatile u64 tick;
    u64 idx = trace_head++ & TRACE_MASK;
    trace_buf[idx].tick = tick;
    trace_buf[idx].id = id;
    trace_buf[idx].data = data;
}

const char *trace_name(u64 id) {
    switch (id) {
        case TID_BOOT_START:      return "BOOT_START";
        case TID_BOOT_END:        return "BOOT_END";
        case TID_PMM_INIT:        return "PMM_INIT";
        case TID_PAGING_INIT:     return "PAGING_INIT";
        case TID_HEAP_INIT:       return "HEAP_INIT";
        case TID_DRIVER_LOAD:     return "DRIVER_LOAD";
        case TID_TASK_INIT:       return "TASK_INIT";
        case TID_TASK_CREATE:     return "TASK_CREATE";
        case TID_TASK_GO:         return "TASK_GO";
        case TID_SCHED_ENTRY:     return "SCHED_ENTRY";
        case TID_SCHED_EXIT:      return "SCHED_EXIT";
        case TID_CONTEXT_SAVE:    return "CTX_SAVE";
        case TID_CONTEXT_RESTORE: return "CTX_RESTORE";
        case TID_BEFORE_IRETQ:    return "BEFORE_IRETQ";
        case TID_TIMER_IRQ:       return "TIMER_IRQ";
        case TID_TIMER_EOI:       return "TIMER_EOI";
        case TID_TIMER_LOCKED:    return "TIMER_LOCKED";
        case TID_TIMER_NULL:      return "TIMER_NULL";
        case TID_SYSCALL:         return "SYSCALL";
        case TID_GP_FAULT:        return "GP_FAULT";
        case TID_PF_FAULT:        return "PF_FAULT";
        case TID_KEYBOARD_IRQ:    return "KBD_IRQ";
        case TID_YIELD_ENTRY:     return "YIELD_ENTRY";
        case TID_YIELD_EXIT:      return "YIELD_EXIT";
        case TID_IDT_SETUP:       return "IDT_SETUP";
        case TID_GDT_LOAD:        return "GDT_LOAD";
        case TID_PIC_INIT:        return "PIC_INIT";
        case TID_ACPI_PARSE:      return "ACPI_PARSE";
        case TID_VFS_INIT:        return "VFS_INIT";
        case TID_DISK_PROBE:      return "DISK_PROBE";
        case TID_FB_INIT:         return "FB_INIT";
        case TID_CLI_START:       return "CLI_START";
        default:                  return "???";
    }
}

void trace_dump(void) {
    u64 n = trace_head;
    u64 start = n > TRACE_COUNT ? n - TRACE_COUNT : 0;
    p_puts("\n--- Trace Buffer (last ");
    p_dec(n - start);
    p_puts(" of ");
    p_dec(n);
    p_puts(") ---\n");
    for (u64 i = start; i < n; i++) {
        u64 idx = i & TRACE_MASK;
        trace_entry_t *e = &trace_buf[idx];
        p_puts("  [");
        p_dec(i);
        p_puts("] T+");
        p_dec(e->tick);
        p_puts("  ");
        p_puts(trace_name(e->id));
        if (e->data) { p_puts("  data=0x"); p_hex(e->data); }
        p_putc('\n');
    }
    p_puts("--- End of Trace ---\n");
}
