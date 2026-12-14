/* AP bootstrap trampoline.
 *
 * The BSP copies this blob to 0x90000 and sends INIT-SIPI-SIPI with
 * vector 0x90.  The CPU starts in real mode at 0x90000, enters
 * protected mode with the kernel GDT, enables PAE/paging/LME, and
 * far-jumps into the kernel-resident 64-bit tail.  Only the 16-bit
 * entry has to live below 1 MB; the rest executes from the kernel
 * image (identity mapped). */

    .section .text.ap_tramp, "ax"
    .code16
    .global ap_tramp_start
    .global ap_tramp_end
    .global ap_entry64
ap_tramp_start:
    cli
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $0x7000, %sp
    .byte 0x67, 0xA1            /* addr32: movl smp_ap_stagep, %eax */
    .long smp_ap_stagep
    .byte 0xB0, 0x01            /* movb $1, %al */
    .byte 0x67, 0x88, 0x20      /* addr32: movb %al, (%eax) -- stage 1 */
    addr32 lgdtl ap_gdtr32
    movl %cr0, %eax
    orl $1, %eax
    movl %eax, %cr0
    .byte 0x66, 0xEA            /* ljmp $0x18, $ap_pm32 */
    .long ap_pm32
    .word 0x18

    .code32
ap_pm32:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movl $0x7000, %esp
    movl %cr4, %eax
    orl $0x20, %eax             /* CR4.PAE */
    movl %eax, %cr4
    movl smp_ap_cr3, %eax
    movl %eax, %cr3
    movl $0xC0000080, %ecx      /* IA32_EFER */
    rdmsr
    orl $0x100, %eax            /* LME */
    wrmsr
    movl %cr0, %eax
    orl $0x80000001, %eax       /* PG | PE */
    movl %eax, %cr0
    movl smp_ap_stagep, %eax
    movb $2, (%eax)             /* stage 2: protected mode reached */
    ljmp $0x08, $ap_pm64

    .code64
ap_pm64:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movq smp_ap_stack, %rsp
    movq smp_ap_cpu, %rdi
    movq smp_ap_stagep, %rax
    movb $3, (%rax)             /* stage 3: long mode reached */
    movq $ap_entry64, %rax
    call *%rax
1:  cli
    hlt
    jmp 1b

    .align 8
ap_gdtr32:
    .word 0x47                  /* sizeof(kernel gdt) - 1 (9 entries) */
    .long gdt
ap_tramp_end:
