#include "idt.h"

#define IDT_ENTRIES 256
#define CS_SEL 0x08

typedef struct {
    u16 offset_lo;
    u16 selector;
    u8  ist;
    u8  flags;
    u16 offset_mid;
    u32 offset_hi;
    u32 reserved;
} __attribute__((packed)) idt_entry_t;

typedef struct {
    u16 limit;
    u64 base;
} __attribute__((packed)) idtr_t;

static idt_entry_t idt[IDT_ENTRIES] __attribute__((aligned(16)));

void idt_set(int n, u64 handler, u8 type, u8 dpl) {
    idt[n].offset_lo  = handler & 0xFFFF;
    idt[n].selector   = CS_SEL;
    idt[n].ist        = 0;
    idt[n].flags      = (u8)((u16)type | (dpl << 5) | 0x80);
    idt[n].offset_mid = (handler >> 16) & 0xFFFF;
    idt[n].offset_hi  = (handler >> 32) & 0xFFFFFFFF;
    idt[n].reserved   = 0;
}

void idt_init(void) {
    idtr_t idtr = {
        .limit = sizeof(idt) - 1,
        .base  = (u64)&idt
    };
    __asm__ volatile("lidt %0" : : "m"(idtr));
}
