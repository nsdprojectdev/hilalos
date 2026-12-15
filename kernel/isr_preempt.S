.section .text
.code64

.extern current
.extern task_current
.extern task_rsp_on_stack
.extern tick
.extern irq_eoi
.extern task_sched
.extern preempt_disabled
.extern gdt
.extern text_watch
.extern text_watch_latch
.extern text_watch_lastgood
.extern resume_trace
.extern restore_bad_trace


# task_yield_asm - cooperative yield using iretq format
# Stack on entry: [ret_addr]  (from CALL instruction)
# 64-bit IRETQ always pops 5 items: RIP, CS, RFLAGS, RSP, SS.
# Frame layout (21 qwords, low to high):
#   [0..14] RAX..R15  [15] flag  [16] RIP  [17] CS  [18] RFLAGS  [19] RSP  [20] SS
.global task_yield_asm
task_yield_asm:
    cli                    # make the save/sched/restore atomic vs the timer:
                           # a timer IRQ fired mid-yield would nest a second
                           # task_sched on top of this one and orphan both
                           # frames on this task's stack permanently
    popq %rax                # RAX = return addr, RSP = RSP_yield_internal

    pushq $0x10              # frame[20] SS (GDT_DATA ring 0)
    pushq $0                 # frame[19] placeholder (saved_RSP)
    pushq $0x202             # frame[18] RFLAGS
    pushq $0x08              # frame[17] CS
    pushq %rax               # frame[16] RIP = ret_addr
    pushq $1                 # frame[15] flag = 1

    pushq %r15               # frame[14..0] regs
    pushq %r14
    pushq %r13
    pushq %r12
    pushq %r11
    pushq %r10
    pushq %r9
    pushq %r8
    pushq %rdi
    pushq %rsi
    pushq %rbp
    pushq %rbx
    pushq %rdx
    pushq %rcx
    pushq %rax               # RAX = ret_addr

    # Fix placeholder: frame[19] must equal the rsp this routine had just
    # BEFORE 'call task_yield_asm' (i.e. RSP_yield_internal), so the iretq
    # resumes exactly like a normal RET from task_yield_asm.
    # RSP_yield_internal = RSP + 168 (21 qwords pushed below it).
    # NOTE: +184 resumes 16 bytes HIGH, so task_yield's 'ret' then pops a
    # qword above its real return address -> jumps to stack garbage.
    movq %rsp, %r10
    addq $168, %r10
    movq %r10, 152(%rsp)

    call task_current
    movq %rsp, (%rax)         # current->rsp = RSP

    movabs $0xFEE00020, %rdx            # this CPU's LAPIC id -> own slot
    movl (%rdx), %edx
    shrl $24, %edx
    leaq preempt_disabled(%rip), %rax
    movl $0, (%rax,%rdx,4)              # unlock so new task can yield
    call task_sched           # task switch (may change current)

    call task_current
    movq (%rax), %rsp         # RSP = new current->rsp
    jmp .restore

# AP LAPIC-timer preempt entry.  Same frame dance as
# isr_timer_preempt but: no global tick increment (BSP PIT owns
# time), LAPIC EOI instead of PIC irq_eoi, and no trace blocks.
# Falls into the shared .restore path.
.global isr_ap_timer_preempt
isr_ap_timer_preempt:
    subq $40, %rsp
    pushq $0

    pushq %r15
    pushq %r14
    pushq %r13
    pushq %r12
    pushq %r11
    pushq %r10
    pushq %r9
    pushq %r8
    pushq %rdi
    pushq %rsi
    pushq %rbp
    pushq %rbx
    pushq %rdx
    pushq %rcx
    pushq %rax

    movq 168(%rsp), %r10
    movq %r10, 128(%rsp)       # iretq frame: RIP
    movq 176(%rsp), %r10
    movq %r10, 136(%rsp)       # iretq frame: CS
    movq 184(%rsp), %r10
    movq %r10, 144(%rsp)       # iretq frame: RFLAGS
    movq 192(%rsp), %r10       # interrupted RSP
    movq %r10, 152(%rsp)       # iretq frame: RSP field
    movq 200(%rsp), %r10       # interrupted SS
    movq %r10, 160(%rsp)       # iretq frame: SS field

    movabs $0xFEE000B0, %rax   # LAPIC EOI
    movl $0, (%rax)

    movabs $0xFEE00020, %rdx   # gate on this CPU's preempt slot
    movl (%rdx), %edx
    shrl $24, %edx
    leaq preempt_disabled(%rip), %rax
    cmpl $0, (%rax,%rdx,4)
    jne .restore

    call task_current
    test %rax, %rax
    jz .restore
    movq %rax, %rdi
    movq 152(%rsp), %rsi       # interrupted RSP field
    call task_rsp_on_stack     # claimed-but-not-resumed guard
    test %rax, %rax
    jz .restore
    call task_current
    movq %rsp, (%rax)          # current->rsp = rsp
    call task_sched
    call task_current
    movq (%rax), %rsp
    testq %rsp, %rsp
    jz .restore_bad
    jmp .restore

.global isr_timer_preempt
isr_timer_preempt:
    subq $40, %rsp            # reserve fresh iretq-frame zone BELOW CPU pushes
    pushq $0                  # flag = 0 (iretq frame below from CPU)

    pushq %r15
    pushq %r14
    pushq %r13
    pushq %r12
    pushq %r11
    pushq %r10
    pushq %r9
    pushq %r8
    pushq %rdi
    pushq %rsi
    pushq %rbp
    pushq %rbx
    pushq %rdx
    pushq %rcx
    pushq %rax

    # Complete the 5-item iretq frame. A 64-bit CPU interrupt always pushes
    # 5 items (SS, RSP, RFLAGS, CS, RIP = 40 bytes) at [RSP+168..208], so the
    # CPU-pushed RSP value at [RSP+192] IS the interrupted task's RSP.
    # Build the full frame in the reserved zone [RSP+128..160] (40 bytes
    # below the CPU pushes) so the interrupted task's live stack words at
    # and above its RSP are NEVER overwritten (a stack word there is often
    # the task's return address; clobbering it makes RET jump to stack data).
    movq 168(%rsp), %r10
    movq %r10, 128(%rsp)       # iretq frame: RIP
    movq 176(%rsp), %r10
    movq %r10, 136(%rsp)       # iretq frame: CS
    movq 184(%rsp), %r10
    movq %r10, 144(%rsp)       # iretq frame: RFLAGS
    movq 192(%rsp), %r10       # interrupted RSP = CPU-pushed RSP value (exact)
    movq %r10, 152(%rsp)       # iretq frame: RSP field
    movq 200(%rsp), %r10       # interrupted SS = CPU-pushed SS (0x2B in ring3)
    movq %r10, 160(%rsp)       # iretq frame: SS field

    addq $1, tick(%rip)
    xorl %edi, %edi
    call irq_eoi

    cmpq $12, tick(%rip)           # trace first 12 preemptions
    ja 2f
    movq tick(%rip), %rdi
    movq 168(%rsp), %rsi           # interrupted RIP (CPU push)
    call task_current
    movq %rax, %r10
    test %r10, %r10
    jz 2f
    movq (%r10), %rdx              # current->rsp (previous save)
    movq 152(%rsp), %rcx           # frame RSP field = interrupted RSP
    call timer_trace
    # serial-independent memory trace (survives socket loss)
    movq tick(%rip), %r8
    subq $1, %r8
    cmpq $11, %r8                  # index = tick-1, guard < 12
    ja 2f
    shlq $5, %r8
    leaq preempt_log(%rip), %r9
    movq tick(%rip), %rax
    movq %rax, (%r9,%r8)           # [0] tick
    movq 168(%rsp), %rax
    movq %rax, 8(%r9,%r8)          # [1] interrupted RIP (CPU push)
    call task_current
    movq %rax, %r10       # reload: r10 was clobbered by call timer_trace
    movq (%r10), %rax
    movq %rax, 16(%r9,%r8)         # [2] current->rsp before save
    movq 152(%rsp), %rax
    movq %rax, 24(%r9,%r8)         # [3] interrupted RSP
2:
    # soak telemetry: sample every 0x40 ticks after the first 12
    movq tick(%rip), %rax
    testq $0x3F, %rax
    jnz 3f
    movq tick(%rip), %rdi
    movq 168(%rsp), %rsi           # interrupted RIP (CPU push)
    call task_current
    movq %rax, %r10
    test %r10, %r10
    jz 3f
    movq (%r10), %rdx              # current->rsp (previous save)
    movq 152(%rsp), %rcx           # frame RSP field = interrupted RSP
    call timer_trace
3:
    call watch_tick

    movabs $0xFEE00020, %rdx
    movl (%rdx), %edx
    shrl $24, %edx
    leaq preempt_disabled(%rip), %rax
    cmpl $0, (%rax,%rdx,4)
    jne .restore

    call task_current
    test %rax, %rax
    jz .restore
    movq %rsp, (%rax)         # current->rsp = rsp
    call task_sched
    call task_current
    movq (%rax), %rsp
    testq %rsp, %rsp
    jz .restore_bad

.text

.restore:
    # resume trace: log what iretq is about to pop. MUST run BEFORE the pops:
    # a C call here would clobber the task's caller-saved registers (rax,
    # rcx, rdx, rsi, rdi, r8..r11) that iretq must deliver untouched.
    # With rsp at frame[0] (15 regs pushed): frame[15] flag @120,
    # frame[16] RIP @128, frame[19] RSP @152.
    movq 128(%rsp), %rsi       # frame[16] resume RIP
    movq 152(%rsp), %rdx       # frame[19] resume RSP field
    movq 120(%rsp), %rcx       # frame[15] flag: 1=yield frame, 0=preempt frame
    leaq 128(%rsp), %r8        # frame address (points at frame[16])
    movq tick(%rip), %rdi
    call resume_trace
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
    addq $8, %rsp              # skip flag; rsp now points at frame[16] RIP
    iretq

.restore_bad:
    cli
    call restore_bad_trace
    hlt

.global isr_syscall_entry
isr_syscall_entry:
    subq $40, %rsp            # reserve fresh iretq-frame zone BELOW CPU pushes
    pushq %r15
    pushq %r14
    pushq %r13
    pushq %r12
    pushq %r11
    pushq %r10
    pushq %r9
    pushq %r8
    pushq %rdi
    pushq %rsi
    pushq %rbp
    pushq %rbx
    pushq %rdx
    pushq %rcx
    pushq %rax

    # Complete the 5-item syscall frame (syscall_frame_t: regs, rip, cs,
    # rflags, user_rsp, user_ss). A 64-bit int 0x80 always pushes 5 items
    # (SS, RSP, RFLAGS, CS, RIP = 40 bytes), so the CPU-pushed RSP value at
    # [RSP+184] IS the interrupted task's RSP.
    # Build the full frame in the reserved zone [RSP+120..152] so the
    # interrupted task's live stack words are never overwritten.
    movq 160(%rsp), %r10
    movq %r10, 120(%rsp)       # frame: rip
    movq 168(%rsp), %r10
    movq %r10, 128(%rsp)       # frame: cs
    movq 176(%rsp), %r10
    movq %r10, 136(%rsp)       # frame: rflags
    movq 184(%rsp), %r10       # interrupted RSP = CPU-pushed RSP value (exact)
    movq %r10, 144(%rsp)       # frame: user_rsp field
    movq 192(%rsp), %r10       # interrupted SS = CPU-pushed SS (0x2B in ring3)
    movq %r10, 152(%rsp)       # frame: user_ss field

    movq %rsp, %rdi
    call isr_syscall_c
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

# ---- AP task switching (stage 2) -------------------------------------
# task_ap_resume_asm(t, &saved_rsp_cell):
#   save AP idle-loop rsp, switch to t's saved frame, iretq into t.
#   Returns only via task_ap_return_asm after t exits with no
#   successor on this CPU.
.global task_ap_resume_asm
task_ap_resume_asm:
    movq %rsp, (%rsi)         # save idle-loop rsp (retaddr cell on top)
    movq (%rdi), %rsp         # t->rsp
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
    addq $8, %rsp             # skip flag
    iretq

# task_ap_return_asm(saved_rsp): back to the AP idle loop.
.global task_ap_return_asm
task_ap_return_asm:
    movq %rdi, %rsp
    ret
