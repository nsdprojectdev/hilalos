#include "panic.h"
#include "io.h"
#include "trace.h"

#define COM1 0x3F8

void p_putc(char c) {
    while (!(inb(COM1 + 5) & 0x20));
    outb(COM1, c);
    if (c == '\n') p_putc('\r');
}

void p_puts(const char *s) {
    while (*s) p_putc(*s++);
}

void p_hex(u64 v) {
    const char *h = "0123456789ABCDEF";
    for (int i = 15; i >= 0; i--) p_putc(h[(v >> (i*4)) & 0xF]);
}

void p_dec(u64 v) {
    char buf[24];
    int i = 24;
    buf[--i] = 0;
    if (v == 0) { p_putc('0'); return; }
    while (v) { buf[--i] = '0' + (v % 10); v /= 10; }
    p_puts(buf + i);
}

void _panic(const char *file, int line, const char *msg) {
    u64 rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp;
    u64 r8, r9, r10, r11, r12, r13, r14, r15;
    u64 cr0, cr2, cr3, cr4;
    u64 *fp;

    __asm__("mov %%rax, %0" : "=r"(rax));
    __asm__("mov %%rbx, %0" : "=r"(rbx));
    __asm__("mov %%rcx, %0" : "=r"(rcx));
    __asm__("mov %%rdx, %0" : "=r"(rdx));
    __asm__("mov %%rsi, %0" : "=r"(rsi));
    __asm__("mov %%rdi, %0" : "=r"(rdi));
    __asm__("mov %%rbp, %0" : "=r"(rbp));
    __asm__("mov %%rsp, %0" : "=r"(rsp));
    __asm__("mov %%r8,  %0" : "=r"(r8));
    __asm__("mov %%r9,  %0" : "=r"(r9));
    __asm__("mov %%r10, %0" : "=r"(r10));
    __asm__("mov %%r11, %0" : "=r"(r11));
    __asm__("mov %%r12, %0" : "=r"(r12));
    __asm__("mov %%r13, %0" : "=r"(r13));
    __asm__("mov %%r14, %0" : "=r"(r14));
    __asm__("mov %%r15, %0" : "=r"(r15));
    __asm__("mov %%cr0, %0" : "=r"(cr0));
    __asm__("mov %%cr2, %0" : "=r"(cr2));
    __asm__("mov %%cr3, %0" : "=r"(cr3));
    __asm__("mov %%cr4, %0" : "=r"(cr4));

    p_puts("\n\n=== KERNEL PANIC ===\n");
    p_puts("File: "); p_puts(file); p_putc('\n');
    p_puts("Line: "); p_dec(line); p_putc('\n');
    p_puts("Msg:  "); p_puts(msg); p_putc('\n');
    p_putc('\n');

    p_puts("  RAX="); p_hex(rax); p_puts("  RBX="); p_hex(rbx); p_puts("  RCX="); p_hex(rcx); p_puts("  RDX="); p_hex(rdx); p_putc('\n');
    p_puts("  RSI="); p_hex(rsi); p_puts("  RDI="); p_hex(rdi); p_puts("  RBP="); p_hex(rbp); p_puts("  RSP="); p_hex(rsp); p_putc('\n');
    p_puts("   R8="); p_hex(r8);  p_puts("   R9="); p_hex(r9);  p_puts("  R10="); p_hex(r10); p_puts("  R11="); p_hex(r11); p_putc('\n');
    p_puts("  R12="); p_hex(r12); p_puts("  R13="); p_hex(r13); p_puts("  R14="); p_hex(r14); p_puts("  R15="); p_hex(r15); p_putc('\n');
    p_putc('\n');

    p_puts("  CR0="); p_hex(cr0); p_puts("  CR2="); p_hex(cr2); p_puts("  CR3="); p_hex(cr3); p_puts("  CR4="); p_hex(cr4); p_putc('\n');
    p_putc('\n');

    p_puts("Backtrace:\n");
    fp = (u64*)rbp;
    for (int i = 0; i < 20; i++) {
        if (!fp || (u64)fp < 0x1000 || (u64)fp >= 0x1000000) break;
        u64 ret = fp[1];
        if (!ret || ret < 0x100000 || ret > 0x200000) break;
        p_puts("  #"); p_dec(i); p_puts(" 0x"); p_hex(ret); p_putc('\n');
        fp = (u64*)fp[0];
    }

    p_puts("\nStack dump (40 entries from RSP):\n");
    u64 *sp = (u64*)rsp;
    for (int i = 0; i < 40; i++) {
        p_puts("  [RSP+"); p_dec(i*8); p_puts("] 0x"); p_hex(sp[i]); p_putc('\n');
    }

    trace_dump();

    p_puts("\nSystem halted.\n");
    __asm__("cli; hlt");
    while (1) __asm__("cli; hlt");
}

void _panic_err(const char *file, int line, const char *msg, u64 err) {
    p_puts("Err: 0x");
    p_hex(err);
    p_putc('\n');
    _panic(file, line, msg);
}

void _assert(const char *file, int line, const char *expr) {
    _panic(file, line, expr);
}
