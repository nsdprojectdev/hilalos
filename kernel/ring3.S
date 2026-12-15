.code64
.section .text

.global ring3_enter_asm
.type ring3_enter_asm, @function
ring3_enter_asm:
    movq %rsp, g_ring3_kernel_rsp(%rip)
    movq %rcx, %rbx        /* arg4: user PML4 (rcx is clobbered below) */
    movq %rdi, %rax
    movq %rsi, %r8
    movq %rdx, %r9
    movq $0x2B, %rcx
    movq %rcx, %ds
    movq %rcx, %es
    movq %rcx, %fs
    movq %rcx, %gs
    pushq %rcx
    pushq %r8
    pushq $0x3202 /* IF + IOPL3: user test programs may do port IO */
    movq $0x33, %rcx
    pushq %rcx
    pushq %rax
    movq %rbx, %rax        /* user PML4 physical */
    movq %rax, %cr3
    movq %r9, %rdi
    iretq

.global ring3_exit_asm
.type ring3_exit_asm, @function
ring3_exit_asm:
    movq $0x300000, %rax   /* master PML4 (paging.c PML4_ADDR) */
    movq %rax, %cr3
    movq g_ring3_kernel_rsp(%rip), %rsp
    movq $0, g_ring3_kernel_rsp(%rip)
    movq $0x10, %rcx
    movq %rcx, %ds
    movq %rcx, %es
    movq %rcx, %fs
    movq %rcx, %gs
    sti
    ret

/* Resume the suspended fork parent from a fault handler.
 * rdi points at a fabricated syscall_frame_t (static buffer filled
 * from the saved parent frame); pops mirror the syscall exit path
 * in isr_preempt.S, then iretq enters the parent in ring3.
 * CR3 must already hold the parent PML4. */
.global fork_resume_asm
.type fork_resume_asm, @function
fork_resume_asm:
    movq %rdi, %rsp
    popq %rax
    popq %rcx
    popq %rdx
    popq %rbx
    popq %rbp
    popq %rsi
    popq %rdi
    popq %r8
    popq %r9
    popq %r10
    popq %r11
    popq %r12
    popq %r13
    popq %r14
    popq %r15
    iretq
