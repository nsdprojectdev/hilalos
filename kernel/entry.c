#include "hilalos.h"
#include "font.h"
#include "cli.h"
#include "pmm.h"
#include "idt.h"
#include "isr.h"
#include "pic.h"
#include "paging.h"
#include "kmalloc.h"
#include "task.h"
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

#define COM1 0x3F8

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
    while (!(inb(COM1 + 5) & 0x20));
    outb(COM1, c);
    if (c == '\n') serial_putc('\r');
}

static void serial_puts(const char *s) {
    while (*s) serial_putc(*s++);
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
    if (c < 0x20 || c > 0x7E) c = '.';
    int idx = c - 0x20;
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
    extern u8 kernel_bss_start[], kernel_bss_end[];
    for (u64 *p = (u64*)kernel_bss_start; p < (u64*)kernel_bss_end; p++) *p = 0;
    for (volatile int i = 0; i < 100000; i++);  /* delay for serial */
    if (!bit) goto halt;
    if (bit->magic != 0x414C4948) goto halt;

    serial_init();
    trace_init();
    TRACE(TID_BOOT_START);

    unsigned long long fb_addr = bit->fb.addr;
    int w = (int)bit->fb.width;
    int h = (int)bit->fb.height;
    int pitch = (int)bit->fb.pitch;

    serial_puts("HilalOS Kernel v0.1-R2 starting...\n");

    void *fb = (void *)(unsigned long long)fb_addr;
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
    } else {
        serial_puts("No framebuffer (serial-only mode)\n");
    }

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
    TRACE(TID_IDT_SETUP);
    pic_init();
    TRACE(TID_PIC_INIT);

    serial_puts("Paging: 4GB identity map @ 0x300000\n");
    paging_init();
    TRACE(TID_PAGING_INIT);

    pmm_init(bit);
    TRACE(TID_PMM_INIT);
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
    TRACE(TID_HEAP_INIT);
    serial_puts("Heap: ready\n");

    serial_puts("Drivers: loading...\n");
    TRACE(TID_DRIVER_LOAD);
    drivers_init();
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

    vfs_init();
    TRACE(TID_VFS_INIT);
    serial_puts("VFS: ready (");
    serial_dec(romfs_root.count);
    serial_puts(" romfs + ");
    serial_dec(fat32_fs.count);
    serial_puts(" disk)\n");

    serial_puts("Tasks: init...\n");
    TRACE(TID_TASK_INIT);
    task_init();
    TRACE(TID_TASK_GO);
    g_bit = bit;
    task_go(cli_run);                    // CLI as proper task (PID 1)
    security_init();
    resource_init();
    service_init();
    service_register("shell", "CLI shell", 0);
    service_register("demo", "Demo counter task", demo);
    service_register("worker", "IPC worker task", worker);
    service_start("demo");
    service_start("worker");
    serial_puts("Tasks: ready (PID 1 = CLI)\n");

    gdt_init(kstack_top);
    TRACE(TID_GDT_LOAD);
    serial_puts("GDT: loaded (user segments + TSS)\n");

    serial_puts("Timer: masked until CLI start (no preempt during switch)\n");

    // Disable local APIC to prevent I/O-APIC routed interrupts
    u32 apic_lo, apic_hi;
    __asm__ volatile("rdmsr" : "=a"(apic_lo), "=d"(apic_hi) : "c"(0x1B));
    if (apic_lo & (1 << 11)) {
        apic_lo &= ~(1 << 11);
        __asm__ volatile("wrmsr" : : "a"(apic_lo), "d"(apic_hi), "c"(0x1B));
        serial_puts("APIC: disabled\n");
    } else {
        serial_puts("APIC: already disabled\n");
    }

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
