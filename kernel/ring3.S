.code64
.section .text

.global ring3_enter_asm
.type ring3_enter_asm, @function
ring3_enter_asm:
    movq %rsp, g_ring3_kernel_rsp(%rip)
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
    movq %r9, %rdi
    iretq

.global ring3_exit_asm
.type ring3_exit_asm, @function
ring3_exit_asm:
    movq g_ring3_kernel_rsp(%rip), %rsp
    movq $0, g_ring3_kernel_rsp(%rip)
    movq $0x10, %rcx
    movq %rcx, %ds
    movq %rcx, %es
    movq %rcx, %fs
    movq %rcx, %gs
    sti
    ret
