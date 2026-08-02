#include "gdt.h"
#include "pmm.h"

u64 gdt[] __attribute__((aligned(16))) = {
    [0] = 0x0000000000000000,              // NULL
    [1] = 0x00209A0000000000,              // 0x08 64-bit code, ring 0
    [2] = 0x00CF92000000FFFF,              // 0x10 data, ring 0
    [3] = 0x00CF9A000000FFFF,              // 0x18 32-bit code, ring 0
    [4] = 0x00CFFA000000FFFF,              // 0x20 32-bit code, ring 3
    [5] = 0x00CFF2000000FFFF,              // 0x28 data, ring 3
    [6] = 0x0020FA0000000000,              // 0x30 64-bit code, ring 3
    [7] = 0x0000000000000000,              // 0x38 TSS low (filled later)
    [8] = 0x0000000000000000,              // 0x40 TSS high
};

static tss_t tss __attribute__((aligned(16)));

typedef struct {
    u16 limit;
    u64 base;
} __attribute__((packed)) gdtr_t;

void gdt_init(u64 kernel_rsp0) {
    tss.rsp0 = kernel_rsp0;
    tss.iopb_offset = sizeof(tss_t);

    u64 tss_addr = (u64)&tss;
    u16 tss_limit = sizeof(tss_t) - 1;

    gdt[7] = (tss_limit & 0xFFFF)
           | ((tss_addr & 0xFFFFFF) << 16)
           | ((u64)0x89 << 40)
           | (((u64)(tss_limit >> 16) & 0xF) << 48)
           | ((u64)((tss_addr >> 24) & 0xFF) << 56);

    gdt[8] = (tss_addr >> 32) & 0xFFFFFFFF;

    gdtr_t gdtr = {
        .limit = sizeof(gdt) - 1,
        .base = (u64)&gdt
    };

    __asm__ volatile("lgdt %0" : : "m"(gdtr));

    // Reload CS with kernel 64-bit code selector.
    // UEFI firmware may leave CS = 0x38 (its own code segment).
    // After our lgdt, index 7 becomes a TSS descriptor, not code.
    // A far return forces the CPU to reload CS from the new GDT.
    __asm__ volatile(
        "pushq %0\n"
        "leaq 1f(%%rip), %%rax\n"
        "pushq %%rax\n"
        "lretq\n"
        "1:\n"
        : : "i"(GDT_CODE64) : "rax", "memory"
    );

    __asm__ volatile("ltr %%ax" : : "a"(GDT_TSS));
}

void enter_ring3(void (*entry)(void), u64 user_rsp) {
    __asm__ volatile(
        "cli\n"
        "pushq %4\n"
        "popq %%rax\n"
        "mov %%ax, %%ds\n"
        "mov %%ax, %%es\n"
        "mov %%ax, %%fs\n"
        "mov %%ax, %%gs\n"
        "mov %%ax, %%ss\n"
        "pushq %0\n"
        "pushq %1\n"
        "pushq $0x202\n"
        "pushq %2\n"
        "pushq %3\n"
        "iretq\n"
        :
        : "r"((u64)GDT_USERDATA),
          "r"(user_rsp),
          "r"((u64)GDT_USER64),
          "r"((u64)entry),
          "r"((u64)GDT_DATA)
        : "rax", "memory"
    );
}
