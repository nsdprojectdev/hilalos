#ifndef GDT_H
#define GDT_H

#include "hilalos.h"

#define GDT_NULL    0x00
#define GDT_CODE32  0x08
#define GDT_DATA    0x10
#define GDT_CODE64  0x08
#define GDT_USER32  0x23
#define GDT_USERDATA 0x2B
#define GDT_USER64  0x33
#define GDT_TSS     0x38

#define TSS_SIZE 104

typedef struct {
    u32 reserved0;
    u64 rsp0;
    u64 rsp1;
    u64 rsp2;
    u64 reserved1;
    u64 ist1;
    u64 ist2;
    u64 ist3;
    u64 ist4;
    u64 ist5;
    u64 ist6;
    u64 ist7;
    u64 reserved2;
    u16 reserved3;
    u16 iopb_offset;
} __attribute__((packed)) tss_t;

void gdt_init(u64 kernel_rsp0);
void enter_ring3(void (*entry)(void), u64 user_rsp, u64 arg, u64 pml4);

#endif