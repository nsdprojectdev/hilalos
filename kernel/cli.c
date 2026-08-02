#include "cli.h"
#include "font.h"
#include "pmm.h"
#include "task.h"
#include "vfs.h"
#include "fat32.h"
#include "driver.h"
#include "keyboard.h"
#include "service.h"
#include "resource.h"
#include "security.h"
#include "gui.h"
#include "elf.h"

#define COM1 0x3F8
#define MAX_LINE 256
#define MAX_ARGS 16

bit_table *g_bit;

static inline unsigned char inb(unsigned short port) {
    unsigned char val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}
static inline void outb(unsigned short port, unsigned char val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

void ser_putc(char c) {
    while (!(inb(COM1 + 5) & 0x20));
    outb(COM1, c);
    if (c == '\n') ser_putc('\r');
}

void ser_puts(const char *s) {
    while (*s) ser_putc(*s++);
}

static char ser_getc(void) {    while (1) {        if (keyboard_hasc()) return keyboard_getc();        if (inb(COM1 + 5) & 1) return inb(COM1);        task_yield();    }}

void ser_hex(u64 v) {
    const char *h = "0123456789ABCDEF";
    for (int i = 15; i >= 0; i--) ser_putc(h[(v >> (i*4)) & 0xF]);
}

void ser_dec(u64 v) {
    char buf[24];
    int i = 24;
    buf[--i] = 0;
    if (v == 0) { ser_putc('0'); return; }
    while (v) { buf[--i] = '0' + (v % 10); v /= 10; }
    ser_puts(buf + i);
}

static void readline(char *buf, int max) {
    int i = 0;
    while (1) {
        char c = ser_getc();
        if (c == '\r' || c == '\n') {
            ser_putc('\r');
            ser_putc('\n');
            buf[i] = 0;
            return;
        }
        if (c == '\b' || c == 0x7F) {
            if (i > 0) { i--; ser_puts("\b \b"); }
            continue;
        }
        if (i < max - 1 && c >= ' ') {
            buf[i++] = c;
            ser_putc(c);
        }
    }
}

static int parse(char *line, char **argv) {
    int argc = 0;
    while (*line) {
        while (*line == ' ') line++;
        if (!*line) break;
        argv[argc++] = line;
        while (*line && *line != ' ') line++;
        if (*line) *line++ = 0;
        if (argc >= MAX_ARGS) break;
    }
    return argc;
}

static void cmd_help(int argc, char **argv);
static void cmd_clear(int argc, char **argv);
static void cmd_version(int argc, char **argv);
static void cmd_uname(int argc, char **argv);
static void cmd_echo(int argc, char **argv);
static void cmd_cpu(int argc, char **argv);
static void cmd_ram(int argc, char **argv);
static void cmd_memmap(int argc, char **argv);
static void cmd_hilalinfo(int argc, char **argv);
static void cmd_bitinfo(int argc, char **argv);
static void cmd_kernel(int argc, char **argv);
static void cmd_reboot(int argc, char **argv);
static void cmd_shutdown(int argc, char **argv);
static void cmd_free(int argc, char **argv);
static void cmd_alloc(int argc, char **argv);
static void cmd_drivers(int argc, char **argv);
static void cmd_tick(int argc, char **argv);
static void cmd_ps(int argc, char **argv);
static void cmd_exec(int argc, char **argv);
static void cmd_send(int argc, char **argv);
static void cmd_recv(int argc, char **argv);
static void cmd_pwd(int argc, char **argv);
static void cmd_cd(int argc, char **argv);
static void cmd_disk(int argc, char **argv);
static void cmd_counter(int argc, char **argv);
static void cmd_msgq(int argc, char **argv);
static void cmd_mkdir(int argc, char **argv);
static void cmd_touch(int argc, char **argv);
static void cmd_rm(int argc, char **argv);
static void cmd_cp(int argc, char **argv);
static void cmd_mv(int argc, char **argv);
static void cmd_ls(int argc, char **argv);
static void cmd_cat(int argc, char **argv);
static void cmd_service(int argc, char **argv);
static void cmd_resources(int argc, char **argv);
static void cmd_whoami(int argc, char **argv);
#ifndef MINIMAL
static void cmd_gui(int argc, char **argv);
#endif

extern volatile u64 demo_count;
extern volatile u64 worker_count;

static char g_cwd[256] = "/";

static const struct {
    const char *name;
    const char *desc;
    void (*func)(int, char**);
} cmd_tbl[] = {
    {"help",      "Show this help",                  cmd_help},
    {"clear",     "Clear terminal",                  cmd_clear},
    {"version",   "Show HilalOS version",            cmd_version},
    {"uname",     "Show system information",         cmd_uname},
    {"echo",      "Print text",                      cmd_echo},
    {"cpu",       "Show CPU information",            cmd_cpu},
    {"ram",       "Show memory information",         cmd_ram},
    {"cd",        "Change directory",                cmd_cd},
    {"pwd",       "Print working directory",         cmd_pwd},
    {"disk",      "Show disk information",           cmd_disk},
    {"ls",        "List files",                      cmd_ls},
    {"mkdir",     "Create directory",                cmd_mkdir},
    {"rm",        "Remove file",                     cmd_rm},
    {"cp",        "Copy file",                       cmd_cp},
    {"mv",        "Move/rename file",                cmd_mv},
    {"cat",       "Display file",                    cmd_cat},
    {"service", "Manage services (list/start/stop/restart)", cmd_service},
    {"resources", "Show system resource usage",         cmd_resources},
    {"whoami",    "Show current user",                   cmd_whoami},
#ifndef MINIMAL
    {"gui",        "Start GUI desktop",                   cmd_gui},
#endif
    {"touch",     "Create file",                     cmd_touch},
    {"tick",      "Show timer ticks",                cmd_tick},
    {"free",      "Show free physical memory",       cmd_free},
    {"alloc",     "Allocate physical pages",         cmd_alloc},
    {"reboot",    "Reboot system",                   cmd_reboot},
    {"shutdown",  "Shutdown system",                 cmd_shutdown},
    {"hilalinfo", "HilalOS system information",      cmd_hilalinfo},
    {"bitinfo",   "Dump Boot Information Table",     cmd_bitinfo},
    {"memmap",    "Dump memory map",                 cmd_memmap},
    {"kernel",    "Kernel information",              cmd_kernel},
    {"drivers",   "List loaded drivers",             cmd_drivers},
    {"services",  "List running services",           cmd_help},
    {"update",    "System update",                   cmd_help},
    {"pkg",       "Package management",              cmd_help},
    {"ps",        "List running tasks",              cmd_ps},
    {"exec",      "Spawn a task",                    cmd_exec},
    {"send",      "Send IPC message",                cmd_send},
    {"recv",      "Receive IPC message",             cmd_recv},
    {"counter",   "Show task counters",              cmd_counter},
    {"msgq",      "Check IPC message queue",         cmd_msgq},
    {"yield",     "Yield CPU to next task",          cmd_help},
    {0, 0, 0}
};

static void cmd_help(int argc, char **argv) {
    ser_puts("HilalOS Commands:\n");
    for (int i = 0; cmd_tbl[i].name; i++) {
        ser_puts("  ");
        ser_puts(cmd_tbl[i].name);
        int pad = 14;
        int len = 0;
        const char *p = cmd_tbl[i].name;
        while (*p++) len++;
        while (len++ < pad) ser_putc(' ');
        ser_puts(cmd_tbl[i].desc);
        ser_putc('\n');
    }
}

static void cmd_clear(int argc, char **argv) {
    ser_puts("\033[2J\033[H");
    if (g_bit && g_bit->fb.width && g_bit->fb.addr) {
        unsigned int bg = 0x001B3A5B;
        for (int y = 0; y < (int)g_bit->fb.height; y++)
            for (int x = 0; x < (int)g_bit->fb.width; x++)
                *(unsigned int *)((unsigned char *)g_bit->fb.addr + y * (int)g_bit->fb.pitch + x * 4) = bg;
    }
}

static void cmd_version(int argc, char **argv) {
    ser_puts("HilalOS v0.1 (Phobos)\n");
}

static void cmd_uname(int argc, char **argv) {
    ser_puts("HilalOS\n");
    ser_puts("Version: 0.1 (Phobos)\n");
    ser_puts("Arch:    x86_64\n");
    ser_puts("Kernel:  Microkernel\n");
    if (g_bit && g_bit->cpu.vendor[0]) {
        ser_puts("CPU:     ");
        char vendor[16];
        *(u64*)(vendor)     = g_bit->cpu.vendor[0];
        *(u64*)(vendor + 8) = g_bit->cpu.vendor[1];
        vendor[12] = 0;
        ser_puts(vendor);
        ser_putc('\n');
    }
}

static void cmd_echo(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (i > 1) ser_putc(' ');
        ser_puts(argv[i]);
    }
    ser_putc('\n');
}

static void cmd_cpu(int argc, char **argv) {
    if (!g_bit) { ser_puts("No BIT available\n"); return; }
    ser_puts("Vendor: ");
    char vendor[16];
    *(u64*)(vendor)     = g_bit->cpu.vendor[0];
    *(u64*)(vendor + 8) = g_bit->cpu.vendor[1];
    vendor[12] = 0;
    ser_puts(vendor);
    ser_putc('\n');

    unsigned int eax, ebx, ecx, edx;
    __asm__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1));
    ser_puts("Family:  ");
    ser_dec((eax >> 8) & 0xF);
    ser_putc('.');
    ser_dec((eax >> 4) & 0xF);
    ser_putc('\n');

    __asm__("cpuid" : "=a"(eax) : "a"(0x80000000));
    if (eax >= 0x80000004) {
        char brand[48];
        __asm__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000002));
        *(u32*)(brand)      = eax;
        *(u32*)(brand + 4)  = ebx;
        *(u32*)(brand + 8)  = ecx;
        *(u32*)(brand + 12) = edx;
        __asm__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000003));
        *(u32*)(brand + 16) = eax;
        *(u32*)(brand + 20) = ebx;
        *(u32*)(brand + 24) = ecx;
        *(u32*)(brand + 28) = edx;
        __asm__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000004));
        *(u32*)(brand + 32) = eax;
        *(u32*)(brand + 36) = ebx;
        *(u32*)(brand + 40) = ecx;
        *(u32*)(brand + 44) = edx;
        brand[47] = 0;
        ser_puts("Brand:   ");
        ser_puts(brand);
        ser_putc('\n');
    }
}

static void cmd_ram(int argc, char **argv) {
    if (!g_bit) { ser_puts("No BIT available\n"); return; }
    if (!g_bit->mmap.addr || !g_bit->mmap.entry_count) {
        ser_puts("No memory map available\n");
        return;
    }
    char *desc = (char*)g_bit->mmap.addr;
    u64 entry_size = g_bit->mmap.entry_size;
    u64 count = g_bit->mmap.entry_count;
    u64 total = 0, free = 0;
    for (u64 i = 0; i < count; i++) {
        u8 *e = (u8*)desc + i * entry_size;
        u32 type = *(u32*)e;
        u64 pages = *(u64*)(e + 0x18);
        u64 bytes = pages * 4096;
        total += bytes;
        if (type == 7) free += bytes;
    }
    ser_puts("Total:  ");
    ser_dec(total / (1024*1024));
    ser_puts(" MB\n");
    ser_puts("Free:   ");
    ser_dec(free / (1024*1024));
    ser_puts(" MB\n");
}

static void cmd_memmap(int argc, char **argv) {
    if (!g_bit || !g_bit->mmap.addr || !g_bit->mmap.entry_count) {
        ser_puts("No memory map available\n");
        return;
    }
    char *desc = (char*)g_bit->mmap.addr;
    u64 entry_size = g_bit->mmap.entry_size;
    u64 count = g_bit->mmap.entry_count;
    const char *types[] = {"Reserved", "LoaderCode", "LoaderData", "BS_Code",
                           "BS_Data", "RT_Code", "RT_Data", "Conventional",
                           "Unusable", "ACPI_Reclaim", "ACPI_NVS", "MMIO",
                           "MMIO_Port", "PalCode"};
    ser_puts("Type                  Start               Pages\n");
    for (u64 i = 0; i < count; i++) {
        u8 *e = (u8*)desc + i * entry_size;
        u32 type = *(u32*)e;
        u64 start = *(u64*)(e + 0x08);
        u64 pages = *(u64*)(e + 0x18);
        const char *tn = (type < 14) ? types[type] : "Unknown";
        ser_puts(tn);
        int pad = 20;
        for (int p = 0; tn[p]; p++) pad--;
        while (pad-- > 0) ser_putc(' ');
        ser_hex(start);
        ser_puts("  ");
        ser_dec(pages);
        ser_putc('\n');
    }
}

static void cmd_hilalinfo(int argc, char **argv) {
    ser_puts("\n");
    ser_puts("  ╔══════════════════════════╗\n");
    ser_puts("  ║       H i l a l O S       ║\n");
    ser_puts("  ║    v0.1 - Phobos Release  ║\n");
    ser_puts("  ║   x86_64  Microkernel     ║\n");
    ser_puts("  ║      Turkish Dawn OS      ║\n");
    ser_puts("  ╚══════════════════════════╝\n");
    ser_puts("\n");
}

static void cmd_bitinfo(int argc, char **argv) {
    if (!g_bit) { ser_puts("BIT not available\n"); return; }
    ser_puts("BIT @ 0x80000\n");
    ser_puts("  magic:   0x"); ser_hex(g_bit->magic); ser_putc('\n');
    ser_puts("  version: "); ser_dec(g_bit->version); ser_putc('\n');
    ser_puts("  fb.addr: 0x"); ser_hex(g_bit->fb.addr); ser_putc('\n');
    ser_puts("  fb:      "); ser_dec(g_bit->fb.width); ser_putc('x');
    ser_dec(g_bit->fb.height); ser_puts(" pitch="); ser_dec(g_bit->fb.pitch); ser_putc('\n');
    ser_puts("  mmap:    0x"); ser_hex(g_bit->mmap.addr);
    ser_puts("  entries="); ser_dec(g_bit->mmap.entry_count); ser_putc('\n');
    ser_puts("  acpi:    0x"); ser_hex(g_bit->acpi.rsdp); ser_putc('\n');
    ser_puts("  systab:  0x"); ser_hex(g_bit->boot.systab); ser_putc('\n');
    ser_puts("  runtime: 0x"); ser_hex(g_bit->boot.runtime); ser_putc('\n');
    ser_puts("  sizeof:  "); ser_dec(sizeof(bit_table)); ser_puts(" bytes\n");
}

static void cmd_kernel(int argc, char **argv) {
    if (!g_bit) { ser_puts("No BIT\n"); return; }
    ser_puts("Kernel base:  0x100000\n");
    ser_puts("Entry point:  _start at 0x100000\n");
    ser_puts("Architecture: x86_64\n");
    ser_puts("Format:       HBO (HilalOS Boot)\n");
    ser_puts("Loader:       UEFI BOOTX64.EFI\n");
    ser_puts("Memory map:   0x");
    ser_hex((u64)g_bit->mmap.addr);
    ser_puts(" (");
    ser_dec(g_bit->mmap.entry_count);
    ser_puts(" entries)\n");
}

static void cmd_reboot(int argc, char **argv) {
    ser_puts("Rebooting...\n");
    while (inb(0x64) & 0x02);
    outb(0x64, 0xFE);
    __asm__("cli; hlt");
}

static void cmd_drivers(int argc, char **argv) {
    driver_t *drs[DRIVER_MAX];
    int n = driver_list(drs, DRIVER_MAX);
    if (n <= 0) { ser_puts("no drivers\n"); return; }
    for (int i = 0; i < n; i++) {
        ser_puts(drs[i]->loaded ? "[*] " : "[ ] ");
        ser_puts(drs[i]->name);
        int pad = 12;
        for (const char *p = drs[i]->name; *p; p++) pad--;
            while (pad > 0) { ser_putc(32); pad--; }
        ser_puts(drs[i]->desc);
        ser_putc('\n');
    }
    ser_dec(n);
    ser_puts(" driver(s)\n");
    (void)argc;
}

extern u64 isr_get_tick(void);

static void cmd_tick(int argc, char **argv) {
    ser_puts("Timer ticks: ");
    ser_dec(isr_get_tick());
    ser_puts(" (");
    ser_dec(isr_get_tick() / 100);
    ser_puts("s)\n");
}

static void cmd_free(int argc, char **argv) {
    ser_puts("Free memory: ");
    ser_dec(pmm_free_total() / (1024*1024));
    ser_puts(" MB\n");
}

static void cmd_alloc(int argc, char **argv) {
    int n = 1;
    if (argc > 1) {
        n = 0;
        const char *p = argv[1];
        while (*p) { n = n * 10 + (*p - '0'); p++; }
    }
    if (n > 256) { ser_puts("Max 256 at a time\n"); return; }
    u64 addr = pmm_alloc_n(n);
    if (addr) {
        ser_puts("Allocated ");
        ser_dec(n);
        ser_puts(" page(s) at 0x");
        ser_hex(addr);
        ser_putc('\n');
    } else {
        ser_puts("Allocation failed\n");
    }
}

static void cmd_shutdown(int argc, char **argv) {
    ser_puts("Shutting down...\n");
    ser_puts("(not implemented)\n");
}

static void ps_cb(u64 pid, int state, void *ctx) {
    (void)ctx;
    ser_dec(pid);
    ser_puts("    ");
    ser_puts(state == TASK_RUNNABLE ? "RUN" : "DEAD");
    ser_putc('\n');
}

static void cmd_ps(int argc, char **argv) {
    ser_puts("PID  State\n");
    ser_puts("---  -----\n");
    task_foreach(ps_cb, 0);
}

static void cmd_exec(int argc, char **argv) {
    if (argc < 2) {
        ser_puts("Usage: exec <path>\n");
        return;
    }
    u64 entry;
    extern int elf_load(const char *path, u64 *entry);
    if (elf_load(argv[1], &entry) < 0) {
        ser_puts("elf_load failed\n");
        return;
    }
    task_t *t = task_create((void (*)(void))entry);
    if (t) { ser_puts("Task "); ser_dec(t->pid); ser_puts(" spawned\n"); }
    else ser_puts("spawn failed\n");
}

static void cmd_send(int argc, char **argv) {
    if (argc < 2) { ser_puts("Usage: send <pid> [a b c d]\n"); return; }
    u64 pid = 0;
    const char *p = argv[1];
    while (*p) { pid = pid * 10 + (*p - '0'); p++; }
    u64 a = 0, b = 0, c = 0, d = 0;
    if (argc > 2) { p = argv[2]; while (*p) { a = a * 10 + (*p - '0'); p++; } }
    if (argc > 3) { p = argv[3]; while (*p) { b = b * 10 + (*p - '0'); p++; } }
    if (argc > 4) { p = argv[4]; while (*p) { c = c * 10 + (*p - '0'); p++; } }
    if (argc > 5) { p = argv[5]; while (*p) { d = d * 10 + (*p - '0'); p++; } }
    int r = task_send(pid, a, b, c, d);
    if (r) ser_puts("send failed\n");
    else ser_puts("ok\n");
}

static void cmd_recv(int argc, char **argv) {
    u64 from, a, b, c, d;
    int r = task_recv(&from, &a, &b, &c, &d);
    if (r) { ser_puts("no messages\n"); return; }
    ser_puts("from: "); ser_dec(from);
    ser_puts("  "); ser_dec(a);
    ser_puts(" "); ser_dec(b);
    ser_puts(" "); ser_dec(c);
    ser_puts(" "); ser_dec(d);
    ser_putc('\n');
    (void)argc; (void)argv;
}

static void cmd_counter(int argc, char **argv) {
    ser_puts("demo:   "); ser_dec(demo_count); ser_putc('\n');
    ser_puts("worker: "); ser_dec(worker_count); ser_putc('\n');
    (void)argc; (void)argv;
}

static void msgq_cb(u64 pid, int state, void *ctx) {
    (void)ctx; (void)state;
    u64 n = task_msg_count(pid);
    ser_puts("PID "); ser_dec(pid); ser_puts(": "); ser_dec(n); ser_puts(" msgs\n");
}

static void cmd_msgq(int argc, char **argv) {
    task_foreach(msgq_cb, 0);
    (void)argc; (void)argv;
}

static void cmd_pwd(int argc, char **argv) {
    ser_puts(g_cwd);
    ser_putc('\n');
    (void)argc;
}

static int s_strcmp(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static void cmd_cd(int argc, char **argv) {
    if (argc < 2) { ser_puts(g_cwd); ser_putc('\n'); return; }
    const char *path = argv[1];
    if (s_strcmp(path, "/") == 0) {
        g_cwd[0] = '/'; g_cwd[1] = 0;
        return;
    }
    if (s_strcmp(path, ".") == 0) return;
    if (s_strcmp(path, "..") == 0) {
        int len = 0;
        while (g_cwd[len]) len++;
        if (len <= 1) { g_cwd[0] = '/'; g_cwd[1] = 0; return; }
        while (len > 1 && g_cwd[len - 1] != '/') len--;
        if (len > 1) len--;
        g_cwd[len] = 0;
        return;
    }
    if (path[0] == '/') {
        int i = 1;
        g_cwd[0] = '/';
        while (path[i] && i < 255) { g_cwd[i] = path[i]; i++; }
        g_cwd[i] = 0;
    } else {
        int len = 0;
        while (g_cwd[len]) len++;
        if (len > 1) { g_cwd[len] = '/'; len++; }
        int i = 0;
        while (path[i] && len < 255) { g_cwd[len++] = path[i++]; }
        g_cwd[len] = 0;
    }
}

static void cmd_disk(int argc, char **argv) {
    ser_puts("FAT32 partition active: ");
    ser_dec(fat32_fs.count);
    ser_puts(" file(s) found\n");
    (void)argc;
}

static void cmd_mkdir(int argc, char **argv) {
    if (argc < 2) { ser_puts("Usage: mkdir <dirname>\n"); return; }
    if (vfs_create(argv[1], 1) == 0) ser_puts("ok\n");
    else ser_puts("failed\n");
}

static void cmd_touch(int argc, char **argv) {
    if (argc < 2) { ser_puts("Usage: touch <filename>\n"); return; }
    if (vfs_exists(argv[1])) { ser_puts("exists\n"); return; }
    if (vfs_create(argv[1], 0) == 0) ser_puts("ok\n");
    else ser_puts("failed\n");
}

static void cmd_rm(int argc, char **argv) {
    if (argc < 2) { ser_puts("Usage: rm <filename>\n"); return; }
    if (vfs_delete(argv[1]) == 0) ser_puts("ok\n");
    else ser_puts("failed\n");
}

static const char *s_basename(const char *path) {
    const char *p = path;
    const char *last = path;
    while (*p) {
        if (*p == '/') last = p + 1;
        p++;
    }
    return last;
}

static void s_join(const char *dir, const char *name, char *out, int max) {
    int i = 0;
    while (*dir && i < max - 1) out[i++] = *dir++;
    if (i > 0 && out[i-1] != '/' && i < max - 1) out[i++] = '/';
    while (*name && i < max - 1) out[i++] = *name++;
    out[i] = 0;
}

static void cmd_cp(int argc, char **argv) {
    if (argc < 3) { ser_puts("Usage: cp <src> <dst>\n"); return; }
    if (!vfs_exists(argv[1])) { ser_puts("source not found\n"); return; }
    const char *dst = argv[2];
    char dstbuf[64];
    if (vfs_is_dir(argv[2])) {
        s_join(argv[2], s_basename(argv[1]), dstbuf, 64);
        dst = dstbuf;
    } else {
        int len = 0;
        while (argv[2][len]) len++;
        if (len > 0 && argv[2][len-1] == '/') {
            s_join(argv[2], s_basename(argv[1]), dstbuf, 64);
            dst = dstbuf;
        }
    }
    u32 sz = vfs_size(argv[1]);
    if (sz == 0) {
        if (!vfs_exists(dst)) vfs_create(dst, 0);
        ser_puts("ok\n");
        return;
    }
    u8 *tmp = (u8*)(unsigned long long)0x1000000;
    int r = vfs_read(argv[1], tmp, 0, sz);
    if (r <= 0) { ser_puts("read failed\n"); return; }
    if (!vfs_exists(dst)) {
        if (vfs_create(dst, 0)) { ser_puts("create failed\n"); return; }
    }
    if (vfs_write(dst, tmp, 0, sz) < 0) { ser_puts("write failed\n"); }
    else ser_puts("ok\n");
}

static void cmd_mv(int argc, char **argv) {
    if (argc < 3) { ser_puts("Usage: mv <src> <dst>\n"); return; }
    const char *dst = argv[2];
    char dstbuf[64];
    if (vfs_is_dir(argv[2])) {
        s_join(argv[2], s_basename(argv[1]), dstbuf, 64);
        dst = dstbuf;
    } else {
        int len = 0;
        while (argv[2][len]) len++;
        if (len > 0 && argv[2][len-1] == '/') {
            s_join(argv[2], s_basename(argv[1]), dstbuf, 64);
            dst = dstbuf;
        }
    }
    if (vfs_rename(argv[1], dst) == 0) ser_puts("ok\n");
    else ser_puts("failed\n");
}

static void cmd_ls(int argc, char **argv) {
    vfs_entry_t buf[32];
    int n = vfs_list(buf, 32);
    if (n <= 0) { ser_puts("empty\n"); return; }
    int dcount = 0, fcount = 0;
    for (int i = 0; i < n; i++) {
        if (buf[i].type == VFS_DIR) {
            ser_puts("[dir]  ");
            dcount++;
        } else {
            ser_puts("       ");
            fcount++;
        }
        ser_puts(buf[i].name);
        int pad = 16;
        for (const char *p = buf[i].name; *p; p++) pad--;
            while (pad > 0) { ser_putc(32); pad--; }
        ser_dec(buf[i].size);
        ser_puts(" bytes\n");
    }
    ser_dec(dcount);
    ser_puts(" dir(s), ");
    ser_dec(fcount);
    ser_puts(" file(s)\n");
    (void)argc; (void)argv;
}

static void cmd_cat(int argc, char **argv) {
    if (argc < 2) { ser_puts("Usage: cat <filename>\n"); return; }
    u32 sz = vfs_size(argv[1]);
    if (sz == 0) { ser_puts("File not found or empty\n"); return; }
    ser_puts("--- ");
    ser_puts(argv[1]);
    ser_puts(" (");
    ser_dec(sz);
    ser_puts(" bytes) ---\n");
    u8 buf[256];
    u32 off = 0;
    while (off < sz) {
        int r = vfs_read(argv[1], buf, off, 256);
        if (r <= 0) break;
        for (int i = 0; i < r; i++) ser_putc((char)buf[i]);
        off += r;
    }
    if (off > 0 && buf[off > 0 ? off - 1 : 0] != '\n') ser_putc('\n');
    (void)argc;
}


static void cmd_service(int argc, char **argv) {
    if (argc < 2) { ser_puts("Usage: service <list|start|stop|restart|status> [name]\n"); return; }
    if (s_strcmp(argv[1], "list") == 0) {
        service_t *buf[SERVICE_MAX];
        int n = service_list(buf, SERVICE_MAX);
        if (n <= 0) { ser_puts("no services\n"); return; }
        for (int i = 0; i < n; i++) {
            ser_puts(buf[i]->state == SERVICE_RUNNING ? "[RUN] " : "[STOP] ");
            ser_puts(buf[i]->name);
            int pad = 20;
            for (const char *p = buf[i]->name; *p; p++) pad--;
            while (pad > 0) { ser_putc(32); pad--; }
            ser_puts(buf[i]->desc);
            ser_putc(10);
        }
        ser_dec(n);
        ser_puts(" service(s)\n");
    } else if (s_strcmp(argv[1], "start") == 0) {
        if (argc < 3) { ser_puts("Usage: service start <name>\n"); return; }
        if (service_start(argv[2]) == 0) ser_puts("started\n");
        else ser_puts("failed\n");
    } else if (s_strcmp(argv[1], "stop") == 0) {
        if (argc < 3) { ser_puts("Usage: service stop <name>\n"); return; }
        if (service_stop(argv[2]) == 0) ser_puts("stopped\n");
        else ser_puts("failed\n");
    } else if (s_strcmp(argv[1], "restart") == 0) {
        if (argc < 3) { ser_puts("Usage: service restart <name>\n"); return; }
        if (service_restart(argv[2]) == 0) ser_puts("ok\n");
        else ser_puts("failed\n");
    } else if (s_strcmp(argv[1], "status") == 0) {
        if (argc < 3) { ser_puts("Usage: service status <name>\n"); return; }
        int s = service_status(argv[2]);
        if (s < 0) ser_puts("not found\n");
        else ser_puts(s == SERVICE_RUNNING ? "running\n" : "stopped\n");
    } else {
        ser_puts("unknown subcommand\n");
    }
}
static void cmd_resources(int argc, char **argv) {
    ser_puts("Memory:\n");
    ser_puts("  Total: "); ser_dec(resource_mem_total() / (1024*1024)); ser_puts(" MB\n");
    ser_puts("  Free:  "); ser_dec(resource_mem_free() / (1024*1024)); ser_puts(" MB\n");
    ser_puts("  Used:  "); ser_dec(resource_mem_used() / (1024*1024)); ser_puts(" MB\n");
    ser_puts("CPU:\n");
    ser_puts("  Ticks: "); ser_dec(resource_cpu_ticks()); ser_puts(" (");
    ser_dec(resource_cpu_ticks() / 100); ser_puts("s)\n");
    (void)argc; (void)argv;
}
static void cmd_whoami(int argc, char **argv) {
    ser_puts("uid: "); ser_dec(security_get_uid()); ser_putc('\n');
    (void)argc; (void)argv;
}

#ifndef MINIMAL
static void cmd_gui(int argc, char **argv) {
    gui_start();
    (void)argc; (void)argv;
}
#endif




void cli_run(void) {
    __asm__ volatile("sti");
    outb(0x21, 0xFE);  // IRQ0 (timer) open, rest masked
    outb(0xA1, 0xFF);
    ser_puts("\nHilalOS Kernel v0.1 - CLI ready\n");
    ser_puts("Type 'help' for commands.\n\n");
    char line[MAX_LINE];
    char *argv[MAX_ARGS];

    while (1) {
        ser_puts("hilal> ");
        readline(line, MAX_LINE);
        int argc = parse(line, argv);
        if (argc == 0) continue;
        int found = 0;
        for (int i = 0; cmd_tbl[i].name; i++) {
            const char *a = argv[0];
            const char *b = cmd_tbl[i].name;
            int match = 1;
            while (*a && *b) { if (*a++ != *b++) { match = 0; break; } }
            if (match && !*a && !*b) {
                cmd_tbl[i].func(argc, argv);
                found = 1;
                break;
            }
        }
        if (!found) {
            ser_puts("Unknown command: ");
            ser_puts(argv[0]);
            ser_putc('\n');
        }
    }
}
