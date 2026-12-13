.section .text
.code64

/* HilalOS HBO chain-load stub.
 * Copied to a pmm page by hbo_boot(), params patched in place.
 * Runs with interrupts OFF, identity-mapped. Never returns.
 * Layout: code, then 7 param quads (src,dst,len,bss,stack,bit,entry).
 */
.globl hbo_stub
.globl hbo_stub_end
.globl hbo_p_src
.globl hbo_p_dst
.globl hbo_p_len
.globl hbo_p_bss
.globl hbo_p_stack
.globl hbo_p_bit
.globl hbo_p_entry

hbo_stub:
    cld
    movq hbo_p_src(%rip), %rsi
    movq hbo_p_dst(%rip), %rdi
    movq hbo_p_len(%rip), %rcx
    rep movsb
    movq hbo_p_bss(%rip), %rcx
    xorl %eax, %eax
    rep stosb
    movq hbo_p_stack(%rip), %rsp
    movq hbo_p_bit(%rip), %rdi
    movq hbo_p_entry(%rip), %rax
    jmp *%rax

hbo_p_src:   .quad 0
hbo_p_dst:   .quad 0
hbo_p_len:   .quad 0
hbo_p_bss:   .quad 0
hbo_p_stack: .quad 0
hbo_p_bit:   .quad 0
hbo_p_entry: .quad 0
hbo_stub_end:
