#ifndef SYSCALL_H
#define SYSCALL_H

#include "hilalos.h"

#define SYS_EXIT     0
#define SYS_WRITE    1
#define SYS_GET_TICK 2
#define SYS_READ     3
#define SYS_OPEN     4
#define SYS_CLOSE    5
#define SYS_SEEK     6
#define SYS_SLEEP    7
#define SYS_GETKEY   8
#define SYS_GETPID   9

#define SYS_OPEN_CREAT 1

typedef struct {
    u64 rax, rcx, rdx, rbx, rbp, rsi, rdi, r8, r9, r10, r11, r12, r13, r14, r15;
    u64 rip, cs, rflags, user_rsp, user_ss;
} syscall_frame_t;

extern u64 g_ring3_kernel_rsp;
void isr_syscall_c(syscall_frame_t *frame);
void ring3_enter_asm(void (*entry)(void), u64 user_rsp, u64 arg);
void ring3_exit_asm(void) __attribute__((noreturn));

#endif
