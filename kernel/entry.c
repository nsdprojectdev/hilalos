#include "hilalos.h"
#include "font.h"
#include "cli.h"
#include "pmm.h"
#include "idt.h"
#include "isr.h"
#include "pic.h"
#include "apic.h"
#include "vgatext.h"
#include "paging.h"
#include "kmalloc.h"
#include "task.h"
#include "usb.h"
#include "vfs.h"
#include "romfs.h"
#include "ata.h"
#include "fat32.h"
#include "io.h"
#include "driver.h"
#include "service.h"
#include "resource.h"
#include "security.h"
#include "gdt.h"
#include "trace.h"
#include "net.h"

#define COM1 0x3F8

#define DIAG_STAGE 11

static void diag_beep(void) {
}

static void diag_reset(void) {
    for (;;) {
        __asm__ volatile("cli");
        for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) __asm__ volatile("pause");
        while (inb(0x64) & 1) (void)inb(0x60);
        outb(0x64, 0xFE);
        for (volatile u64 i = 0; i < 500000ULL; i++) __asm__ volatile("pause");
        outb(0xCF9, 0x02);
        for (volatile u64 i = 0; i < 100000ULL; i++) __asm__ volatile("pause");
        outb(0xCF9, 0x06);
        for (volatile u64 i = 0; i < 500000ULL; i++) __asm__ volatile("pause");
        { u8 v = inb(0x92); outb(0x92, v | 1); }
        for (volatile u64 i = 0; i < 500000ULL; i++) __asm__ volatile("pause");
        { struct { unsigned short limit; unsigned long long base; } __attribute__((packed)) idtr = {0, 0};
          __asm__ volatile("lidt %0" :: "m"(idtr));
          __asm__ volatile("int3"); }
        for (volatile u64 i = 0; i < 2000000ULL; i++) __asm__ volatile("pause");
    }
}

#define DIAG_PROBE(n) do { diag_beep(); if (DIAG_STAGE == (n)) diag_reset(); } while (0)

void diag_probe11(void) { DIAG_PROBE(11); }
void diag_probe_now(void) { DIAG_PROBE(11); }
u8 g_bootn = 0;
static u8 cmos_rd(u8 r) { outb(0x70, r); return inb(0x71); }
static void bootn_init(void) {
    u8 n = cmos_rd(0x0F);
    (void)n;
    g_bootn = 0;
}
void ckpt(int k) { if (g_bootn && (u8)k == g_bootn) diag_reset(); }


u32 g_chain_booted = 0;
u32 g_pxe_rescue = 0;

static void serial_init(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x03);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x0B);
}

static void serial_putc(char c) {
    outb(COM1, 48);
    while (!(inb(COM1 + 5) & 0x20));
    outb(COM1, 49);
    outb(COM1, c);
    outb(COM1, 50);
    vga_putc(c);
    if (c == '\n') serial_putc('\r');
}

static void serial_puts(const char *s) {
    outb(COM1, 80);
    outb(COM1, (unsigned char)*s);
    while (*s) serial_putc(*s++);
    outb(COM1, 81);
}

static void serial_dec(unsigned long long v) {
    char buf[24];
    int i = 24;
    buf[--i] = 0;
    if (v == 0) { serial_putc('0'); return; }
    while (v) { buf[--i] = '0' + (v % 10); v /= 10; }
    serial_puts(buf + i);
}
static void serial_hex(u64 v) {
    const char *h = "0123456789ABCDEF";
    for (int i = 15; i >= 0; i--) serial_putc(h[(v >> (i*4)) & 0xF]);
}

static void fb_put_pixel(void *fb, int x, int y, int pitch, unsigned int color) {
    unsigned int *pixel = (unsigned int *)((unsigned char *)fb + y * pitch + x * 4);
    *pixel = color;
}

static void fb_putchar(void *fb, int pitch, int x, int y, unsigned char c, unsigned int fg, unsigned int bg) {
    int idx = font_idx(c);
    for (int row = 0; row < 16; row++) {
        unsigned char bits = font8x16[idx][row];
        for (int col = 0; col < 8; col++) {
            unsigned int color = (bits & (0x80 >> col)) ? fg : bg;
            fb_put_pixel(fb, x + col, y + row, pitch, color);
        }
    }
}

static int fb_puts(void *fb, int pitch, int x, int y, const char *s, unsigned int fg, unsigned int bg) {
    int orig_x = x;
    while (*s) {
        if (*s == '\n') {
            x = orig_x;
            y += 20;
        } else {
            fb_putchar(fb, pitch, x, y, *s, fg, bg);
            x += 10;
        }
        s++;
    }
    return y + 20;
}

static void *g_fb_ptr_tb;
static int g_fb_pitch_tb;
static int g_fb_y_tb;
static unsigned int g_fb_bg_tb;
void fb_mark(const char *s) {
    if (!g_fb_ptr_tb) return;
    g_fb_y_tb = fb_puts(g_fb_ptr_tb, g_fb_pitch_tb, 40, g_fb_y_tb, s,
                        0x00FFFF00, g_fb_bg_tb);
}

volatile u64 demo_count;
volatile u64 worker_count;

void demo(void) {
    while (1) {
        demo_count++;
        for (volatile int i = 0; i < 100000; i++);
        task_yield();
    }
}

void worker(void) {
    while (1) {
        u64 from, a, b, c, d;
        if (task_recv(&from, &a, &b, &c, &d) == 0)
            worker_count += a + b + c + d;
        task_yield();
    }
}

__attribute__((section(".text._start"))) void _start(bit_table *bit) {
    DIAG_PROBE(1);
    extern u8 kernel_bss_start[], kernel_bss_end[];
    outb(COM1, 'b');
    for (u64 *p = (u64*)kernel_bss_start; p < (u64*)kernel_bss_end; p++) *p = 0;
    { extern void vga_putc(char c); vga_putc('Z'); }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
    g_chain_booted = (*(volatile u32 *)(unsigned long long)0x510 == 0x48424F42) ? 1 : 0;
    *(volatile u32 *)(unsigned long long)0x510 = 0;
    g_pxe_rescue = (*(volatile u32 *)(unsigned long long)0x90004 == 0x5245) ? 1 : 0;
    *(volatile u32 *)(unsigned long long)0x90004 = 0;
    {
        volatile u16 *vgak = (volatile u16 *)(unsigned long long)0xB8000;
        const char *km = "K g=";
        for (int ki = 0; km[ki]; ki++) vgak[23 * 80 + 2 + ki] = (u16)(u8)km[ki] | 0x0F00;
        vgak[23 * 80 + 2 + 4] = (u16)(u8)('0' + (g_pxe_rescue ? 1 : 0)) | 0x0F00;
    }
    { extern void vga_putc(char c); vga_putc('a'); }
#pragma GCC diagnostic pop

    bootn_init();    { extern void ckpt(int); ckpt(1); }
    { extern void vga_putc(char c); vga_putc('b'); }
    outb(COM1, 'c');
    for (volatile int i = 0; i < 100000; i++);  /* delay for serial */
    if (!bit) { outb(COM1, 'B'); { extern void vga_putc(char c); vga_putc('B'); } goto halt; }
    if (bit->magic != 0x414C4948) { outb(COM1, 'M'); { extern void vga_putc(char c); vga_putc('M'); } goto halt; }
    outb(COM1, 'e');
    serial_init();
    { extern void vga_putc(char c); vga_putc('e'); }
    DIAG_PROBE(2);
    { extern void vga_putc(char c); vga_putc('2'); }
    outb(COM1, 'h');
    TRACE(TID_BOOT_START);
    outb(COM1, 105);

    unsigned long long fb_addr = bit->fb.addr;
    int w = (int)bit->fb.width;
    int h = (int)bit->fb.height;
    int pitch = (int)bit->fb.pitch;

    serial_puts("HilalOS Kernel v0.1-R2 starting...\n");
    outb(COM1, 106);
    outb(COM1, *(volatile unsigned char *)0x113bc0);
    outb(COM1, 107);

    void *fb = (void *)(unsigned long long)fb_addr;
    { extern void fbcon_init(u64 addr, int w, int h, int pitch);
      fbcon_init(fb_addr, w, h, pitch); }
    char buf[128];
    int bi;
    const char *hex = "0123456789ABCDEF";
    unsigned long long val;

    if (fb_addr && w && h) {
        serial_puts("Framebuffer: ");
        serial_dec(fb_addr);
        serial_putc(' ');
        serial_dec(w);
        serial_putc('x');
        serial_dec(h);
        serial_puts("\n");

        unsigned int bg = 0x001B3A5B;
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                fb_put_pixel(fb, x, y, pitch, bg);
            }
        }

        outb(COM1, 108);
        int cy = 40;
        cy = fb_puts(fb, pitch, 40, cy, "HilalOS Kernel v0.1", 0x00FFFFFF, bg);
        cy = fb_puts(fb, pitch, 40, cy, "x86_64  UEFI  Boot  OK", 0x00AAAAAA, bg);

        cy += 20;
        bi = 0;
        val = bit->fb.addr;
        buf[bi++] = 'F'; buf[bi++] = 'B'; buf[bi++] = ':'; buf[bi++] = ' ';
        for (int i = 15; i >= 0; i--) buf[bi++] = hex[(val >> (i*4)) & 0xF];
        buf[bi++] = 0;
        cy = fb_puts(fb, pitch, 40, cy, buf, 0x00FFFF00, bg);

        val = bit->fb.width;
        bi = 0;
        buf[bi++] = 'W'; buf[bi++] = ':';
        if (val >= 1000) buf[bi++] = hex[(val / 1000) % 10];
        if (val >= 100) buf[bi++] = hex[(val / 100) % 10];
        if (val >= 10) buf[bi++] = hex[(val / 10) % 10];
        buf[bi++] = hex[val % 10];
        buf[bi++] = ' ';
        val = bit->fb.height;
        buf[bi++] = 'H'; buf[bi++] = ':';
        if (val >= 1000) buf[bi++] = hex[(val / 1000) % 10];
        if (val >= 100) buf[bi++] = hex[(val / 100) % 10];
        if (val >= 10) buf[bi++] = hex[(val / 10) % 10];
        buf[bi++] = hex[val % 10];
        buf[bi++] = 0;
        cy = fb_puts(fb, pitch, 40, cy, buf, 0x00FFFF00, bg);
        g_fb_ptr_tb = fb; g_fb_pitch_tb = pitch; g_fb_y_tb = cy + 20; g_fb_bg_tb = bg;
    } else {
        serial_puts("No framebuffer\n");
    }
    { extern void vga_putc(char c); vga_putc('f'); }
    DIAG_PROBE(3);
    { extern void vga_putc(char c); vga_putc('3'); }

    if (bit->acpi.rsdp) {
        serial_puts("ACPI RSDP: ");
        val = bit->acpi.rsdp;
        bi = 0;
        for (int i = 15; i >= 0; i--) buf[bi++] = hex[(val >> (i*4)) & 0xF];
        buf[bi++] = 0;
        serial_puts(buf);
        serial_puts("\n");
    } else {
        serial_puts("ACPI: not found\n");
    }

    idt_init();
    isr_init();
    { extern void vga_putc(char c); vga_putc('i'); }
    TRACE(TID_IDT_SETUP);
    fb_mark("IDT");
    pic_init();
    { extern void vga_putc(char c); vga_putc('p'); }
    TRACE(TID_PIC_INIT);
    fb_mark("PIC");

    serial_puts("Paging: 4GB identity\n");
    paging_init();
    { extern void vga_putc(char c); vga_putc('P'); }
    serial_puts("Watchdog: ");
    if (g_pxe_rescue) {
        serial_puts("skipped (PXE rescue)\n");
    } else {
        extern int wd_init(void); extern int wd_reset_armed(void);
        int wr = wd_init();
        if (wr != 0) serial_puts("no TCO\n");
        else if (wd_reset_armed()) serial_puts("armed (ICH7 TCO, ~36s)\n");
        else serial_puts("TCO up, NO_REBOOT stuck\n");
    }
    DIAG_PROBE(4);
    { extern void vga_putc(char c); vga_putc('4'); }
    TRACE(TID_PAGING_INIT);
    fb_mark("PAGING");

    pmm_init(bit);
    DIAG_PROBE(5);
    { extern void vga_putc(char c); vga_putc('5'); }
    TRACE(TID_PMM_INIT);
    fb_mark("PMM");
    u64 kstack_top = 0;
    {
        u64 kstack = pmm_alloc();
        if (kstack) {
            kstack_top = kstack + 4096;
            u64 new_rsp = kstack + 4096 - 16;
            __asm__ volatile("mov %0, %%rsp" : : "r"(new_rsp));
        }
    }
    serial_puts("PMM: ");
    serial_dec(pmm_free_total() / (1024*1024));
    serial_puts(" MB free\n");
    kmalloc_init();
    DIAG_PROBE(6);
    { extern void vga_putc(char c); vga_putc('6'); }
    TRACE(TID_HEAP_INIT);
    fb_mark("HEAP");
    serial_puts("Heap: ready\n");

    serial_puts("Drivers: loading...\n");
    TRACE(TID_DRIVER_LOAD);
    fb_mark("DRIVERS");
    drivers_init();
    { extern void vga_putc(char c); vga_putc('d'); }
    DIAG_PROBE(7);
    { extern void vga_putc(char c); vga_putc('7'); }
    {
        driver_t *drs[DRIVER_MAX];
        int nd = driver_list(drs, DRIVER_MAX);
        for (int i = 0; i < nd; i++) {
            if (drs[i]->loaded) {
                serial_puts("  [ok]  ");
                serial_puts(drs[i]->name);
                serial_puts(" - ");
                serial_puts(drs[i]->desc);
                serial_putc('\n');
            }
        }
    }
    if (driver_find("ata") && driver_find("ata")->loaded) {
        serial_puts("Disk: device found\n");
        if (fat32_init() == 0) {
            serial_puts("FAT32: ");
            serial_dec(fat32_fs.count);
            serial_puts(" files\n");
        } else {
            serial_puts("FAT32: not found\n");
        }
    } else {
        serial_puts("Disk: no device\n");
    }

    { extern void bootcount_inc(void); bootcount_inc(); }
    vfs_init();
    DIAG_PROBE(8);
    { extern void vga_putc(char c); vga_putc('8'); }
    TRACE(TID_VFS_INIT);
    fb_mark("VFS");
    serial_puts("VFS: ready (");
    serial_dec(romfs_root.count);
    serial_puts(" romfs + ");
    serial_dec(fat32_fs.count);
    serial_puts(" disk)\n");

    serial_puts("Tasks: init...\n");
    TRACE(TID_TASK_INIT);
    fb_mark("TASKS");
    task_init();
    TRACE(TID_TASK_GO);
    g_bit = bit;


    { extern void ckpt(int); ckpt(2); }    { extern void vga_putc(char c); vga_putc('A'); }    task_go(cli_run);                    // CLI as proper task (PID 1)
    security_init();
    resource_init();
    service_init();
    service_register("shell", "CLI shell", 0);
    service_register("demo", "Demo counter task", demo);
    service_register("worker", "IPC worker task", worker);
    service_start("demo");
    service_start("worker");

    { extern int sched_locked; sched_locked = 1; }  /* hold: no task switch until CLI ready */
    net_init();

    { extern void ckpt(int); ckpt(3); }    { extern void vga_putc(char c); vga_putc('B'); }
    DIAG_PROBE(9);
    gdt_init(kstack_top);
    TRACE(TID_GDT_LOAD);


    if (apic_init() == 0) {
        serial_puts("APIC: enabled (LAPIC + I/O APIC)\n");
    } else {
        serial_puts("APIC: not available, PIC mode\n");
    }


    { extern void ckpt(int); ckpt(4); }    { extern void vga_putc(char c); vga_putc('C'); }    DIAG_PROBE(10);

    {
        u16 cs_val;
        __asm__ volatile("mov %%cs, %0" : "=r"(cs_val));
        serial_puts("CS=");
        serial_hex(cs_val);
        serial_puts("\n");
    }
    // Timer stays masked during boot; CLI task enables it after the
    // one-time switch so the boot stack never races with timer interrupts.
    TRACE(TID_CLI_START);
    TRACE(TID_BOOT_END);
    fb_mark("CLI");
    serial_puts("Starting CLI...\n");

    // One-time switch from boot stack to CLI task
    __asm__ volatile(
        "movq %0, %%rsp\n"
        "popq %%rax\n"
        "popq %%rcx\n"
        "popq %%rdx\n"
        "popq %%rbx\n"
        "popq %%rbp\n"
        "popq %%rsi\n"
        "popq %%rdi\n"
        "popq %%r8\n"
        "popq %%r9\n"
        "popq %%r10\n"
        "popq %%r11\n"
        "popq %%r12\n"
        "popq %%r13\n"
        "popq %%r14\n"
        "popq %%r15\n"
        "addq $8, %%rsp\n"
        "iretq\n"
        : : "r"(current->rsp) : "memory"
    );

halt:
    while (1) {
        __asm__ volatile("cli; hlt");
    }
}
