#ifndef SYSCALL_H
#define SYSCALL_H

#include "hilalos.h"

#define SYS_EXIT     0
#define SYS_WRITE    1
#define SYS_GET_TICK 2

typedef struct {
    u64 rax, rcx, rdx, rbx, rbp, rsi, rdi, r8, r9, r10, r11, r12, r13, r14, r15;
    u64 rip, cs, rflags, user_rsp, user_ss;
} syscall_frame_t;

void isr_syscall_c(syscall_frame_t *frame);

#endif