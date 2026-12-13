.section .text
.code64

# Ring-3 ABI test payload (position independent, copied to a user page).
# rdi on entry: 0 = ABI test, 1 = isolation test.
# Syscalls: rax = number, rdi/rsi/rdx = args, result in rax.

.global user_prog_start
.global user_prog_end
user_prog_start:
    mov %rdi, %r15
    cmp $2, %r15
    je 10f
    test %r15, %r15
    jnz 9f
    # write(1, "U3OK\n", 5)
    mov $1, %rax
    mov $1, %rdi
    lea m_ok(%rip), %rsi
    mov $5, %rdx
    int $0x80

    # t0 = get_tick()
    mov $2, %rax
    int $0x80
    mov %rax, %r14

    # sleep(100)
    mov $7, %rax
    mov $100, %rdi
    int $0x80

    # dt = get_tick() - t0; 'S' if dt >= 8 else 's'
    mov $2, %rax
    int $0x80
    sub %r14, %rax
    mov $'s', %rdi
    cmp $8, %rax
    jb 1f
    mov $'S', %rdi
1:
    push %rdi
    mov $1, %rax
    mov $1, %rdi
    mov %rsp, %rsi
    mov $1, %rdx
    int $0x80
    pop %rdi

    # fd = open("utest.txt", O_CREAT)
    mov $4, %rax
    lea m_file(%rip), %rdi
    mov $1, %rsi
    int $0x80
    mov %rax, %r13
    test %r13, %r13
    js 2f

    # write(fd, "hi-ring3", 8)
    mov $1, %rax
    mov %r13, %rdi
    lea m_data(%rip), %rsi
    mov $8, %rdx
    int $0x80

    # seek(fd, 0, SET)
    mov $6, %rax
    mov %r13, %rdi
    xor %rsi, %rsi
    xor %rdx, %rdx
    int $0x80

    # n = read(fd, ubuf, 32)
    mov $3, %rax
    mov %r13, %rdi
    lea ubuf(%rip), %rsi
    mov $32, %rdx
    int $0x80
    mov %rax, %r12

    # close(fd)
    mov $5, %rax
    mov %r13, %rdi
    int $0x80

    # write(1, ubuf, n)
    mov $1, %rax
    mov $1, %rdi
    lea ubuf(%rip), %rsi
    mov %r12, %rdx
    int $0x80

    # 'O' if n == 8 else 'o'
    mov $'o', %rdi
    cmp $8, %r12
    jne 3f
    mov $'O', %rdi
3:
    push %rdi
    mov $1, %rax
    mov $1, %rdi
    mov %rsp, %rsi
    mov $1, %rdx
    int $0x80
    pop %rdi
    jmp 4f
2:
    mov $'E', %rdi
    push %rdi
    mov $1, %rax
    mov $1, %rdi
    mov %rsp, %rsi
    mov $1, %rdx
    int $0x80
    pop %rdi
4:
    # getkey() -> -1 expected when idle: 'K' if -1 else 'k'
    mov $8, %rax
    int $0x80
    cmp $-1, %rax
    mov $'k', %rdi
    jne 5f
    mov $'K', %rdi
5:
    push %rdi
    mov $1, %rax
    mov $1, %rdi
    mov %rsp, %rsi
    mov $1, %rdx
    int $0x80
    pop %rdi

    # write(1, "\nU3END\n", 7)
    mov $1, %rax
    mov $1, %rdi
    lea m_end(%rip), %rsi
    mov $7, %rdx
    int $0x80

    # exit(0) -> back to kernel caller
    xor %rax, %rax
    xor %rdi, %rdi
    int $0x80
    jmp 8f

9:
    # isolation test: kernel-pointer write must be rejected by user_ok (-1)
    mov $1, %rax
    mov $1, %rdi
    lea m_pf(%rip), %rsi
    mov $4, %rdx
    int $0x80
    mov $1, %rax
    mov $1, %rdi
    mov $0x100000, %rsi
    mov $4, %rdx
    int $0x80
    mov $'x', %rdi
    cmp $-1, %rax
    jne 7f
    mov $'X', %rdi
7:
    push %rdi
    mov $1, %rax
    mov $1, %rdi
    mov %rsp, %rsi
    mov $1, %rdx
    int $0x80
    pop %rdi
    xor %rax, %rax
    xor %rdi, %rdi
    int $0x80
10:
    # mode 2: real user-mode #PF (direct write to kernel-only 0x100000)
    mov $1, %rax
    mov $1, %rdi
    lea m_upf(%rip), %rsi
    mov $4, %rdx
    int $0x80
    movq $0x100000, %rax
    movq $0x41, (%rax)
    jmp .
8:
    jmp 8b

m_ok:   .ascii "U3OK\n"
m_file: .asciz "utest.txt"
m_data: .ascii "hi-ring3"
m_end:  .ascii "\nU3END\n"
m_pf:   .ascii "U3PF"
m_upf:  .ascii "UPF\n"
ubuf:   .space 64
user_prog_end:
