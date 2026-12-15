/* HilalOS userland C runtime entry point. */
.code64
.section .text.start
.global _start
.type _start, @function
.extern main
.extern exit
_start:
    movq (%rsp), %rdi        /* argc (loader-laid stack frame) */
    leaq 8(%rsp), %rsi       /* argv */
    xorq %rbp, %rbp
    andq $-16, %rsp
    call main
    movl %eax, %edi
    call exit
1:  hlt
    jmp 1b
.size _start, . - _start
