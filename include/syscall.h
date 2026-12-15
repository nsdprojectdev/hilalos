#ifndef SYSCALL_H
#define SYSCALL_H

#include "hilalos.h"
#include "syscall_nums.h"

typedef struct {
    u64 rax, rcx, rdx, rbx, rbp, rsi, rdi, r8, r9, r10, r11, r12, r13, r14, r15;
    u64 rip, cs, rflags, user_rsp, user_ss;
} syscall_frame_t;

extern u64 g_ring3_kernel_rsp;
void isr_syscall_c(syscall_frame_t *frame);
void ring3_enter_asm(void (*entry)(void), u64 user_rsp, u64 arg, u64 pml4);
void ring3_exit_asm(void) __attribute__((noreturn));
void fork_resume_asm(syscall_frame_t *frame) __attribute__((noreturn));

#endif
