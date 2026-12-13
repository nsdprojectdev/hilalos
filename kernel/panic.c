#include "panic.h"
#include "io.h"
#include "trace.h"
#include "qr.h"

#define COM1 0x3F8

static u64 g_panic_err;

static void ps_cell(int r, int c, int ch, u8 at) {
    ((volatile u16 *)0xB8000)[r * 80 + c] = (u16)(((u16)at << 8) | (ch & 0xFF));
}

static void ps_puts(int r, int c, const char *s, u8 at) {
    while (*s && c < 80) { ps_cell(r, c, (u8)*s, at); c++; s++; }
}

static void ps_hex(int r, int c, u64 v, u8 at) {
    const char *h = "0123456789ABCDEF";
    for (int i = 15; i >= 0; i--) ps_cell(r, c++, h[(v >> (i * 4)) & 0xF], at);
}

static int fmt_hex(char *out, u64 v) {
    const char *h = "0123456789ABCDEF";
    char tmp[16];
    int n = 0;
    if (!v) { out[0] = '0'; return 1; }
    while (v) { tmp[n++] = h[v & 0xF]; v >>= 4; }
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    return n;
}

/* Terminal Modern panic screen: double-frame box, aligned columns,
   white + single cyan accent, red DUR tag, QR payload at left. */
void panic_screen_vga(const char *msg, u64 rip, u64 cr2, u64 err, u64 tk) {
    volatile u16 *vga = (volatile u16 *)0xB8000;
    for (int i = 0; i < 80 * 25; i++) vga[i] = 0x0700;

    for (int c = 1; c < 79; c++) {
        ps_cell(0, c, 0xCD, 0x0F);
        ps_cell(24, c, 0xCD, 0x0F);
    }
    for (int r = 1; r < 24; r++) {
        ps_cell(r, 0, 0xBA, 0x0F);
        ps_cell(r, 79, 0xBA, 0x0F);
    }
    ps_cell(0, 0, 0xC9, 0x0F); ps_cell(0, 79, 0xBB, 0x0F);
    ps_cell(24, 0, 0xC8, 0x0F); ps_cell(24, 79, 0xCA, 0x0F);
    for (int c = 1; c < 79; c++) {
        ps_cell(2, c, 0xCD, 0x0F);
        ps_cell(6, c, 0xCD, 0x0F);
    }
    ps_cell(2, 0, 0xC1, 0x0F); ps_cell(2, 79, 0xC2, 0x0F);
    ps_cell(6, 0, 0xC1, 0x0F); ps_cell(6, 79, 0xC2, 0x0F);

    ps_puts(1, 2, "HILALOS", 0x0B);
    ps_cell(1, 10, 0xFA, 0x0F);
    ps_puts(1, 12, "KERNEL PANIC", 0x0F);
    ps_puts(1, 66, "[", 0x0C);
    ps_puts(1, 67, "DUR", 0x0C);
    ps_puts(1, 71, "]", 0x0C);

    ps_puts(3, 3, "RIP ", 0x0B); ps_hex(3, 7, rip, 0x0F);
    ps_puts(3, 26, "CR2 ", 0x0B); ps_hex(3, 31, cr2, 0x0F);
    ps_puts(4, 3, "ERR ", 0x0B); ps_hex(4, 7, err, 0x0F);
    ps_puts(4, 26, "TICK", 0x0B); ps_hex(4, 31, tk, 0x0F);
    ps_puts(5, 3, "MSG ", 0x0B); ps_puts(5, 7, msg, 0x0F);

    char qp[64];
    int qn = 0;
    const char *tag = "HILALOS ";
    while (*tag) qp[qn++] = *tag++;
    qp[qn++] = 'E'; qp[qn++] = '='; qn += fmt_hex(qp + qn, err);
    qp[qn++] = ' '; qp[qn++] = 'R'; qp[qn++] = '='; qn += fmt_hex(qp + qn, rip);
    qp[qn++] = ' '; qp[qn++] = 'C'; qp[qn++] = '='; qn += fmt_hex(qp + qn, cr2);
    qr_render_vga(2, 7, (const u8 *)qp, qn);

    ps_puts(8, 37, "Bu ekrani fotograflayin", 0x0F);
    ps_puts(9, 37, "ve QR'i okutun.", 0x0F);
    ps_puts(11, 37, "Rapor: RIP + CR2", 0x0B);
    ps_puts(12, 37, "ustteki degerler.", 0x0F);
    ps_puts(14, 37, "Kurtarma:", 0x0B);
    ps_puts(15, 37, "Gucu kesip yeniden acin.", 0x0F);
}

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

    { extern int nic_count(void); extern void net_telem(const char *s);
      if (nic_count() > 0) net_telem("PAN0"); }
    u64 rip0 = 0;
    fp = (u64*)rbp;
    if (fp && (u64)fp >= 0x1000 && (u64)fp < 0x1000000) {
        u64 r = fp[1];
        if (r >= 0x100000 && r <= 0x200000) rip0 = r;
    }
    { extern volatile u64 tick; panic_screen_vga(msg, rip0, cr2, g_panic_err, tick); }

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

    p_puts("\nSystem halted. TCO watchdog will reboot...\n");
    { extern int nic_count(void); extern void net_telem(const char *s);
      if (nic_count() > 0) net_telem("PAN1"); }
    { extern void frz_mark(unsigned int); frz_mark(0xF0u); }
    { extern int nic_count(void); extern void net_telem(const char *s);
      if (nic_count() > 0) net_telem("PAN1"); }
    { extern void frz_mark(unsigned int); frz_mark(0xF1u); }
    { extern int wd_active(void); extern int wd_hang_arm(unsigned short);
      if (wd_active()) wd_hang_arm(12); }
    { volatile u64 spin = 0;
      for (;;) { __asm__ volatile("sti"); spin++; } }
}

void _panic_err(const char *file, int line, const char *msg, u64 err) {
    g_panic_err = err;
    p_puts("Err: 0x");
    p_hex(err);
    p_putc('\n');
    _panic(file, line, msg);
}

void _assert(const char *file, int line, const char *expr) {
    _panic(file, line, expr);
}

/* Stack protector runtime (for -fstack-protector). */
unsigned long __stack_chk_guard = 0x595E5123u;
__attribute__((noreturn)) void __stack_chk_fail(void) {
    extern void ser_puts(const char *s);
    ser_puts("\nPANIC: stack smashing detected\n");
    { extern int wd_active(void); extern int wd_hang_arm(unsigned short);
      if (wd_active()) wd_hang_arm(12); }
    { volatile u64 spin2 = 0;
      for (;;) { __asm__ volatile("sti"); spin2++; } }
}
