#include "cli.h"
#include "part.h"
#include "vgatext.h"
static void cmd_pci(int argc, char **argv);
#include "font.h"
#include "pmm.h"
#include "task.h"
#include "vfs.h"
#include "fat32.h"
#include "driver.h"
#include "keyboard.h"
#include "ata.h"
#ifndef MINIMAL
#include "bootmenu.h"
#endif
#include "service.h"
#include "resource.h"
#include "security.h"
#include "gui.h"
#include "apic.h"
#include "elf.h"
#include "gdt.h"
#include "paging.h"
#include "acpi.h"
#include "smp.h"
#include "hlp.h"
#ifndef MINIMAL
#include "mouse.h"
#include "nic.h"
#include "nvme.h"
#include "net.h"
#endif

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

#define UART_DBG_RING 1024
struct uart_dbg_rec { char c; unsigned char lsr_pre; unsigned char iir_pre; unsigned char msr_pre; unsigned char lsr_post; };
struct uart_dbg_rec uart_dbg_ring[UART_DBG_RING];
volatile unsigned int uart_dbg_idx = 0;

int ser_no_vga = 0;

void ser_putc(char c) {
    { extern void remote_cap_putc(char c); remote_cap_putc(c); }
    if (!ser_no_vga) { extern void fbcon_putc(char c); fbcon_putc(c); }
    volatile struct uart_dbg_rec *e = &uart_dbg_ring[uart_dbg_idx % UART_DBG_RING];
    e->c = c;
    e->lsr_pre = inb(COM1 + 5);
    e->iir_pre = inb(COM1 + 2);
    e->msr_pre = inb(COM1 + 6);
    while (!(inb(COM1 + 5) & 0x20));
    e->lsr_post = inb(COM1 + 5);
    uart_dbg_idx++;
    outb(COM1, c);
    if (!ser_no_vga) vga_putc(c);
    if (c == '\n') ser_putc('\r');
}

void ser_puts(const char *s) {
    while (*s) ser_putc(*s++);
}

static char ser_getc(void) {    while (1) {        if (keyboard_hasc()) { char c = keyboard_getc(); if (c >= 0) return c; }        if (inb(COM1 + 5) & 1) return inb(COM1);        { static u32 hbc = 0; extern void net_telem(const char *s); if (++hbc >= 1000000) { hbc = 0; net_telem("HB"); } }        task_yield();    }}

void ser_hex(u64 v) {
    const char *h = "0123456789ABCDEF";
    for (int i = 15; i >= 0; i--) ser_putc(h[(v >> (i*4)) & 0xF]);
}

static void ser_mac(const u8 *mac) {
    const char *h = "0123456789ABCDEF";
    for (int i = 0; i < 6; i++) {
        if (i) ser_putc(':');
        ser_putc(h[(mac[i] >> 4) & 0xF]);
        ser_putc(h[mac[i] & 0xF]);
    }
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
static void cmd_acpi(int argc, char **argv);
static void cmd_poweroff(int argc, char **argv);
static void cmd_free(int argc, char **argv);
static void cmd_alloc(int argc, char **argv);
static void cmd_drivers(int argc, char **argv);
static void cmd_tick(int argc, char **argv);
static void cmd_panictest(int argc, char **argv);
static void cmd_panic(int argc, char **argv);
static void cmd_vgadump(int argc, char **argv);
static void cmd_qrdump(int argc, char **argv);
static void cmd_ps(int argc, char **argv);
static void cmd_kill(int argc, char **argv);
static void cmd_exec(int argc, char **argv);
static void cmd_smp(int argc, char **argv);
static void cmd_pkg(int argc, char **argv);
static void cmd_send(int argc, char **argv);
static void cmd_recv(int argc, char **argv);
static void cmd_pwd(int argc, char **argv);
static void cmd_cd(int argc, char **argv);
static void cmd_disk(int argc, char **argv);
static void cmd_counter(int argc, char **argv);
static void cmd_msgq(int argc, char **argv);
static void cmd_mkdir(int argc, char **argv);
static void cmd_touch(int argc, char **argv);
static void cmd_write(int argc, char **argv);
static void cmd_rm(int argc, char **argv);
static void cmd_rmdir(int argc, char **argv);
static void cmd_cp(int argc, char **argv);
static void cmd_mv(int argc, char **argv);
static void cmd_ls(int argc, char **argv);
static void cmd_cat(int argc, char **argv);
static void cmd_netboot(int argc, char **argv);
static void cmd_watchdog(int argc, char **argv);
static void cmd_hfs(int argc, char **argv);
static void cmd_frzlog(int argc, char **argv);
static void cmd_chain(int argc, char **argv);
static void cmd_atadiag(int argc, char **argv);
static void cmd_snap(int argc, char **argv);
static void cmd_guishot(int argc, char **argv);
static void cmd_fbshot(int argc, char **argv);
static void cmd_menu(int argc, char **argv);
static void cmd_bulk(int argc, char **argv);
static void cmd_trtest(int argc, char **argv);
static void cmd_cfg(int argc, char **argv);
static void cmd_bccount(int argc, char **argv);
static void cmd_installboot(int argc, char **argv);
static void cmd_hddkernel(int argc, char **argv);
static void cmd_partinfo(int argc, char **argv);
static void cmd_rawwrite(int argc, char **argv);
static void cmd_hda(int argc, char **argv);
static void cmd_hdaverb(int argc, char **argv);
static void cmd_hdaconn(int argc, char **argv);
static void cmd_hdasetup(int argc, char **argv);
static void cmd_hdabeep(int argc, char **argv);
static void cmd_vbeinfo(int argc, char **argv);
static void cmd_service(int argc, char **argv);
static void cmd_resources(int argc, char **argv);
static void cmd_whoami(int argc, char **argv);
static void cmd_login(int argc, char **argv);
static void cmd_logout(int argc, char **argv);
static void cmd_users(int argc, char **argv);
static void cmd_chmod(int argc, char **argv);
static void cmd_chown(int argc, char **argv);
#ifndef MINIMAL
static void cmd_gui(int argc, char **argv);
static void cmd_mouse(int argc, char **argv);
static void cmd_nic(int argc, char **argv);
static void cmd_ping(int argc, char **argv);
static void cmd_dns(int argc, char **argv);
static void cmd_net(int argc, char **argv);
static void cmd_tcpget(int argc, char **argv);
static void cmd_tftp(int argc, char **argv);
static void cmd_install(int argc, char **argv);
#endif
static void cmd_nvme(int argc, char **argv);
static void cmd_ring3(int argc, char **argv);
static void cmd_usbintr(int argc, char **argv);
static void cmd_usbtest(int argc, char **argv);
static void cmd_usbstat(int argc, char **argv);

extern volatile u64 demo_count;
extern volatile u64 worker_count;

static char g_cwd[256] = "/";

static const struct {
    const char *name;
    const char *desc;
    void (*func)(int, char**);
} cmd_tbl[] = {
    {"pci","PCI",                cmd_pci},
    {"help","help",                  cmd_help},
    {"clear","clear",                  cmd_clear},
    {"version","ver",            cmd_version},
    {"uname","uname",         cmd_uname},
    {"echo","echo",                      cmd_echo},
    {"cpu","CPU",            cmd_cpu},
    {"ram","RAM",         cmd_ram},
    {"cd","Cd",                cmd_cd},
    {"pwd","Pwd",         cmd_pwd},
    {"disk","Disk",           cmd_disk},
    {"ls","Ls",                      cmd_ls},
    {"mkdir","Mkdir",                cmd_mkdir},
    {"rm","Rm",                     cmd_rm},
    {"rmdir","Remove empty directory", cmd_rmdir},
    {"cp","Cp",                       cmd_cp},
    {"mv","Mv",                cmd_mv},
    {"cat","Cat",                    cmd_cat},
    {"netboot","Netboot",        cmd_netboot},
    {"watchdog","Watchdog",        cmd_watchdog},
    {"hfs","HFS fs",        cmd_hfs},
    {"frzlog","FrzLog",        cmd_frzlog},
    {"chain","chain",              cmd_chain},
    {"atadiag","ATA",            cmd_atadiag},
    {"snap","Snap",         cmd_snap},
    {"guishot","shot",    cmd_guishot},
    {"fbshot","shot",     cmd_fbshot},
    {"menu","Menu",                cmd_menu},
    {"bulk","stress",          cmd_bulk},
    {"trtest","TR test",       cmd_trtest},
    {"cfg","Cfg",           cmd_cfg},
    {"bccount","cnt",             cmd_bccount},
    {"installboot","MBR",         cmd_installboot},
    {"hddkernel","HDD",   cmd_hddkernel},
    {"partinfo","Partitions", cmd_partinfo},
    {"rawwrite","Raw disk write", cmd_rawwrite},
    {"hda","HDA",         cmd_hda},
    {"hdaverb","verb",                 cmd_hdaverb},
    {"hdaconn","conns",           cmd_hdaconn},
    {"hdasetup","setup",         cmd_hdasetup},
    {"hdabeep","beep",            cmd_hdabeep},
    {"vbeinfo","VBE",        cmd_vbeinfo},
    {"service","svc", cmd_service},
    {"resources","res",         cmd_resources},
    {"whoami","who",                   cmd_whoami},
    {"login","User login",             cmd_login},
    {"logout","Drop to guest",         cmd_logout},
    {"users","List users",             cmd_users},
    {"chmod","Change file mode",       cmd_chmod},
    {"chown","Change file owner",      cmd_chown},
#ifndef MINIMAL
    {"gui","GUI",                   cmd_gui},
    {"mouse","mouse",               cmd_mouse},
    {"nic","NIC",            cmd_nic},
    {"ping","ping",                   cmd_ping},
    {"dns","Resolve hostname (A)",   cmd_dns},
    {"net","UDP",                  cmd_net},
    {"tcpget","TCP",                     cmd_tcpget},
    {"tftp",       "TFTP get",                  cmd_tftp},
#ifndef MINIMAL
    {"install",    "Install HDD",                cmd_install},
#endif
#endif
    {"nvme",       "NVMe id",           cmd_nvme},
    {"ring3",      "Ring3 test",       cmd_ring3},
    {"usbintr",    "USB intr",         cmd_usbintr},
    {"usbtest",    "USB init test",    cmd_usbtest},
    {"usbstat",    "USB status",       cmd_usbstat},
    {"touch",     "Touch",                     cmd_touch},
    {"write",     "Write file",                  cmd_write},
    {"tick",      "Ticks",                cmd_tick},
    {"panictest", "Panic dry-run",    cmd_panictest},
    {"panic",     "Real panic",          cmd_panic},
    {"vgadump",   "VGA text dump",     cmd_vgadump},
    {"qrdump",    "QR matrix dump",     cmd_qrdump},
    {"free",      "Free mem",       cmd_free},
    {"alloc",     "Alloc mem",         cmd_alloc},
    {"reboot",    "Reboot",                   cmd_reboot},
    {"shutdown",  "Shutdown",                 cmd_shutdown},
    {"acpi",      "ACPI info",                cmd_acpi},
    {"poweroff",  "ACPI power off",           cmd_poweroff},
    {"quit",      "Shutdown",           cmd_shutdown},
    {"exit",      "Shutdown",           cmd_shutdown},
    {"hilalinfo","info",      cmd_hilalinfo},
    {"bitinfo",   "Boot tbl",     cmd_bitinfo},
    {"memmap",    "Mem map",                 cmd_memmap},
    {"kernel",    "Kernel information",              cmd_kernel},
    {"drivers",   "List loaded drivers",             cmd_drivers},
    {"services",  "List running services",           cmd_help},
    {"update",    "System update",                   cmd_help},
    {"pkg",       "Package mgmt: list|store|install|remove", cmd_pkg},
    {"ps",        "List running tasks",              cmd_ps},
    {"kill",      "Terminate task by PID",             cmd_kill},
    {"exec",      "Spawn a task",                    cmd_exec},
    {"exec3","Exec ELF ring3", cmd_exec},
    {"smp","SMP CPUs",                 cmd_smp},
    {"send",      "Send IPC message",                cmd_send},
    {"recv",      "Receive IPC message",             cmd_recv},
    {"counter",   "Show task counters",              cmd_counter},
    {"msgq",      "Check IPC message queue",         cmd_msgq},
    {"yield",     "Yield CPU to next task",          cmd_help},
    {0, 0, 0}
};


static void cmd_pci(int argc, char **argv) {
    (void)argc; (void)argv;
    extern u32 pci_rd_raw(u8 b, u8 d, u8 f, u8 o);
    // Use direct CF8/CFC via io.h
    for (int b=0;b<4;b++) for(int d=0;d<32;d++) for(int f=0;f<8;f++) {
        // quick vendor check
        __asm__ volatile("outl %0, %%dx" :: "a"(0x80000000u|((b)<<16)|((d)<<11)|(f<<8)), "d"((u16)0xCF8));
        u32 vd; __asm__ volatile("inl %%dx, %0" : "=a"(vd) : "d"((u16)0xCFC));
        if (vd==0xFFFFFFFF || (vd&0xFFFF)==0) continue;
        __asm__ volatile("outl %0, %%dx" :: "a"(0x80000000u|((b)<<16)|((d)<<11)|(f<<8|8)), "d"((u16)0xCF8));
        u32 cls; __asm__ volatile("inl %%dx, %0" : "=a"(cls) : "d"((u16)0xCFC));
        u32 cc = (cls>>24)&0xFF; u32 sc=(cls>>16)&0xFF;
        ser_puts("PCI "); ser_hex(b); ser_puts(":"); ser_hex(d); ser_puts("."); ser_hex(f); ser_puts(" vend="); ser_hex(vd&0xFFFF); ser_puts(" dev="); ser_hex((vd>>16)&0xFFFF); ser_puts(" class="); ser_hex(cc); ser_puts(":"); ser_hex(sc); ser_putc(10);
        // BAR0
        __asm__ volatile("outl %0, %%dx" :: "a"(0x80000000u|((b)<<16)|((d)<<11)|(f<<8|0x10)), "d"((u16)0xCF8));
        u32 bar0; __asm__ volatile("inl %%dx, %0" : "=a"(bar0) : "d"((u16)0xCFC));
        ser_puts(" BAR0="); ser_hex(bar0); ser_putc(10);
        if ((vd&0xFFFF)==0x10EC) {
            __asm__ volatile("outl %0, %%dx" :: "a"(0x80000000u|((b)<<16)|((d)<<11)|(f<<8|0x18)), "d"((u16)0xCF8));
            u32 bar2; __asm__ volatile("inl %%dx, %0" : "=a"(bar2) : "d"((u16)0xCFC));
            ser_puts(" BAR2="); ser_hex(bar2); ser_putc(10);
    ser_puts("HilalOS v0.1 x86_64 - Turkish Dawn OS\n");
        }
    }
}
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
        int pitch = g_bit->fb.pitch ? g_bit->fb.pitch : g_bit->fb.width * 4;
        for (int y = 0; y < (int)g_bit->fb.height; y++)
            for (int x = 0; x < (int)g_bit->fb.width; x++)
                *(unsigned int *)((unsigned char *)g_bit->fb.addr + y * pitch + x * 4) = bg;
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
    ser_puts("Type  Start  Pages\n");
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
    ser_puts("HilalOS v0.1 x86_64 - Turkish Dawn OS\n");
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
    ser_puts("Entry: _start 0x100000\n");
    ser_puts("Architecture: x86_64\n");
    ser_puts("Format: HBO (HilalOS)\n");
    ser_puts("Loader: BOOTX64.EFI\n");
    ser_puts("Memory map:   0x");
    ser_hex((u64)g_bit->mmap.addr);
    ser_puts(" (");
    ser_dec(g_bit->mmap.entry_count);
    ser_puts(" entries)\n");
}

static void cmd_reboot(int argc, char **argv) {
    ser_puts("Rebooting...\n");
    outb(0xCF9, 0x02);
    outb(0xCF9, 0x06);
    for (volatile u64 i = 0; i < 2000000ULL; i++) __asm__ volatile("pause");
    ser_puts("rb1\n");
    { u8 v = inb(0x92); outb(0x92, v | 1); }
    for (volatile u64 i = 0; i < 2000000ULL; i++) __asm__ volatile("pause");
    ser_puts("rb2\n");
    { struct { unsigned short limit; unsigned long long base; } __attribute__((packed)) idtr = {0, 0};
      __asm__ volatile("lidt %0" :: "m"(idtr));
      __asm__ volatile("int3"); }
    ser_puts("rb3\n");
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

static void cmd_panictest(int argc, char **argv) {
    extern void panic_screen_vga(const char *msg, u64 rip, u64 cr2, u64 err, u64 tk);
    extern int ser_no_vga;
    (void)argc; (void)argv;
    panic_screen_vga("manual panictest (dry-run)", 0x70000270, 0x100000, 7, isr_get_tick());
    ser_no_vga = 1;
    ser_puts("panictest drawn (dry-run)\n");
    ser_no_vga = 0;
}

static void cmd_panic(int argc, char **argv) {
    (void)argc; (void)argv;
    ser_puts("panic: halting\n");
    extern void _panic(const char *file, int line, const char *msg);
    _panic("cli.c", 0, "manual panic test");
}

static void cmd_qrdump(int argc, char **argv) {
    extern int qr_debug_dump(const u8 *data, int len);
    char buf[64];
    int n = 0;
    if (argc < 2) { ser_puts("use: qrdump <text>\n"); return; }
    for (int i = 1; i < argc && n < 60; i++) {
        if (i > 1) buf[n++] = ' ';
        for (int k = 0; argv[i][k] && n < 60; k++) buf[n++] = argv[i][k];
    }
    ser_no_vga = 1;
    if (qr_debug_dump((const u8 *)buf, n) < 0) ser_puts("qr build fail\n");
    ser_no_vga = 0;
}

static void cmd_vgadump(int argc, char **argv) {    volatile u16 *vga = (volatile u16 *)0xB8000;
    extern int ser_no_vga;
    (void)argc; (void)argv;
    ser_no_vga = 1;
    for (int r = 0; r < 25; r++) {
        ser_puts("R");
        if (r < 10) ser_putc('0');
        ser_dec(r);
        ser_putc('|');
        for (int c = 0; c < 80; c++) {
            u8 ch = (u8)(vga[r * 80 + c] & 0xFF);
            char o = '.';
            if (ch >= 32 && ch < 127) o = (char)ch;
            else if (ch == 0xC9 || ch == 0xBB || ch == 0xC8 || ch == 0xCA ||
                     ch == 0xC1 || ch == 0xC2) o = '+';
            else if (ch == 0xCD) o = '=';
            else if (ch == 0xBA) o = '|';
            else if (ch == 0xDF || ch == 0xDC || ch == 0xDB) o = '#';
            ser_putc(o);
        }
        ser_puts("|\n");
    }
    ser_no_vga = 0;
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
    (void)argc; (void)argv;
    ser_puts("Shutting down...\n");
    __asm__ __volatile__("cli");
    for (;;) { __asm__ __volatile__("hlt"); }
}

static void cmd_acpi(int argc, char **argv) {
    (void)argc; (void)argv;
    if (acpi_init() != 0) { ser_puts("ACPI: FADT not found\n"); return; }
    ser_puts("ACPI FADT="); ser_hex(acpi_fadt_phys());
    ser_puts(" RSDP="); ser_hex(acpi_rsdp_phys());
    ser_puts(" DSDT="); ser_hex(acpi_dsdt_phys());
    ser_puts("\nACPI PM1a="); ser_hex(acpi_pm1a_cnt());
    ser_puts(" PM1b="); ser_hex(acpi_pm1b_cnt());
    ser_puts(" SLP_TYPa="); ser_hex(acpi_slp_typa());
    ser_puts(" SLP_TYPb="); ser_hex(acpi_slp_typb());
    ser_putc('\n');
}

static void cmd_poweroff(int argc, char **argv) {
    (void)argc; (void)argv;
    if (acpi_init() != 0) { ser_puts("ACPI poweroff unavailable\n"); return; }
    ser_puts("ACPI poweroff...\n");
    acpi_poweroff();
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

static void cmd_kill(int argc, char **argv) {
    if (argc < 2) { ser_puts("use: kill pid\n"); return; }
    u64 pid = 0;
    for (const char *p = argv[1]; *p; p++) {
        if (*p < '0' || *p > '9') { ser_puts("bad pid\n"); return; }
        pid = pid * 10 + (*p - '0');
    }
    int r = task_kill(pid);
    if (r == 0) { ser_puts("killed "); ser_dec(pid); ser_putc('\n'); }
    else if (r == -2) ser_puts("cannot kill running task\n");
    else ser_puts("no such task\n");
}

static void cmd_exec(int argc, char **argv) {
    if (argc < 2) {
        ser_puts("use: exec|exec3 path\n");
        return;
    }
    if (vfs_access(argv[1], PERM_EXEC) != 0) {
        ser_puts(argv[0][4] == '3' ? "exec3: permission denied\n"
                                   : "exec: permission denied\n");
        return;
    }
    if (argv[0][0] == 'e' && argv[0][4] == '3') {
        extern int elf_load_user(const char *path, u64 *entry, u64 *stack);
        extern void enter_ring3(void (*entry)(void), u64 user_rsp, u64 arg, u64 pml4);
        extern void user_fds_reset(void);
        extern void user_mm_reset(void);
        extern u64 user_pml4_phys(void);
        extern void fork_abandon_cleanup(void);
        u64 e3 = 0, st3 = 0;
        /* A new program gets a clean address space, fd table and IPC
         * namespace.  mm first: it unmaps shm from the old space
         * before ipc_reset frees the segments. */
        fork_abandon_cleanup();
        user_mm_reset();
        user_fds_reset();
        if (elf_load_user(argv[1], &e3, &st3) < 0) { ser_puts("exec3: elf_load_user failed\n"); return; }
        /* argv[0..] = program path + remaining CLI tokens */
        if (argc >= 2 && argc - 1 <= 32) {
            const char *kargv[32];
            int kargc = 0;
            u64 nrsp = st3;
            for (int i = 1; i < argc; i++) kargv[kargc++] = argv[i];
            if (user_setup_argv(st3 + 16, kargc, kargv, &nrsp) == 0) st3 = nrsp;
        }
        ser_puts("exec3: ring3 entry=");
        ser_hex(e3);
        ser_putc('\n');
        enter_ring3((void (*)(void))(unsigned long long)e3, st3, 0, user_pml4_phys());
        ser_puts("exec3: returned (exit/fault)\n");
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

static void cmd_pkg(int argc, char **argv) {
    if (argc < 2) { pkg_list(); return; }
    if (argv[1][0] == 'l') { pkg_list(); return; }
    if (argv[1][0] == 's') { pkg_store(); return; }
    if (argv[1][0] == 'i') {
        if (argc < 3) { ser_puts("usage: pkg install <file.hlp>\n"); return; }
        pkg_install(argv[2]);
        return;
    }
    if (argv[1][0] == 'r') {
        if (argc < 3) { ser_puts("usage: pkg remove <name>\n"); return; }
        pkg_remove(argv[2]);
        return;
    }
    ser_puts("usage: pkg [list|store|install <file.hlp>|remove <name>]\n");
}

static volatile u64 pid_run_counts[256];

/* Never-yielding spinner for the AP preempt test (leaks by
 * design; diagnostic only — power off to reclaim). */
static void smp_spin_entry(void) {
    u64 pid = task_get_pid() & 0xFF;
    for (;;)
        pid_run_counts[pid]++;
}

/* SMP dispatch self-test: busy tasks homed across online CPUs;
 * each increment lands in cpu_run_counts[own cpu]. */
static void smp_load_entry(void) {
    for (volatile int i = 0; i < 30000000; i++)
        cpu_run_counts[task_this_cpu() & 0xFF]++;
    task_exit_cleanup();
}

static void cmd_smp(int argc, char **argv) {
    if (argc > 1 && argv[1][0] == 'p' && argv[1][1] == 'r') {
        /* AP-preempt proof: 8 never-yielding spinners; with more
         * spinners than APs some CPU must timeshare two of them.
         * Every pid count must advance (else its CPU never
         * preempted).  Tasks leak by design (diagnostic). */
        smp_start();
        for (int i = 0; i < 256; i++) pid_run_counts[i] = 0;
        ser_puts("smp preempt test: 8 spinners (leak; poweroff to reclaim)\n");
        for (int i = 0; i < 8; i++) {
            task_t *t = task_create(smp_spin_entry);
            ser_puts("  pid ");
            ser_dec(t ? t->pid : 0);
            ser_puts(" cpu ");
            ser_dec(t ? t->cpu : 9999);
            ser_putc('\n');
        }
        {
            extern volatile u64 tick;
            u64 t0 = tick;
            while (tick - t0 < 300) task_yield();
        }
        for (int pid = 0; pid < 256; pid++) {
            if (pid_run_counts[pid]) {
                ser_puts("  pid ");
                ser_dec((u64)pid);
                ser_puts(" count ");
                ser_dec(pid_run_counts[pid]);
                ser_putc('\n');
            }
        }
        return;
    }
    if (argc > 1 && argv[1][0] == 't') {
        smp_start();
        for (int i = 0; i < 256; i++) cpu_run_counts[i] = 0;
        for (int i = 0; i < 4; i++) task_create(smp_load_entry);
        extern volatile u64 tick;
        u64 t0 = tick;
        while (tick - t0 < 300) task_yield();
        ser_puts("smp test load counts:");
        {
            u32 ids[16];
            int n = smp_online_apic_ids(ids, 16);
            for (int i = 0; i < n; i++) {
                ser_puts(" cpu");
                ser_dec(ids[i]);
                ser_putc('=');
                ser_dec(cpu_run_counts[ids[i] & 0xFF]);
            }
        }
        ser_putc('\n');
        return;
    }
    if (argc > 1 && argv[1][0] == 's') {
        smp_scan();
        smp_info();
        return;
    }
    if (argc > 1 && argv[1][0] == 'p') {
        smp_ping();
        smp_info();
        return;
    }
    if (argc > 1 && argv[1][0] == 'i') {
        smp_info();
        return;
    }
    int n = smp_start();
    if (n < 0) ser_puts("smp: not available (APIC/MADT missing)\n");
    smp_info();
}

static void cmd_send(int argc, char **argv) {
    if (argc < 2) { ser_puts("use: send pid [a b c d]\n"); return; }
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
    ser_puts("mouse:  "); ser_dec(mouse_irq_count()); ser_putc('\n');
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
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static int s_len(const char *a) {
    int n = 0;
    while (a[n]) n++;
    return n;
}

static void cmd_cd(int argc, char **argv) {
    if (argc < 2) { ser_puts(g_cwd); ser_putc('\n'); return; }
    char canon[160];
    if (vfs_canonical(argv[1], canon, sizeof(canon)) != 0) {
        ser_puts("cd: path too long\n");
        return;
    }
    if (!vfs_is_dir(canon)) {
        ser_puts("cd: not a directory: ");
        ser_puts(argv[1]);
        ser_putc('\n');
        return;
    }
    if (vfs_access(canon, PERM_EXEC) != 0) {
        ser_puts("cd: permission denied\n");
        return;
    }
    int i = 0;
    while (canon[i] && i < 255) { g_cwd[i] = canon[i]; i++; }
    g_cwd[i] = 0;
    vfs_set_cwd(canon);
}

static void cmd_disk(int argc, char **argv) {
    ser_puts("FAT32 partition active: ");
    ser_dec(fat32_fs.count);
    ser_puts(" file(s) found\n");
    (void)argc;
}

static void cmd_mkdir(int argc, char **argv) {
    if (argc < 2) { ser_puts("use: mkdir dir\n"); return; }
    if (vfs_create(argv[1], 1) == 0) ser_puts("ok\n");
    else ser_puts("failed\n");
}

static void cmd_touch(int argc, char **argv) {
    if (argc < 2) { ser_puts("use: touch file\n"); return; }
    if (vfs_exists(argv[1])) { ser_puts("exists\n"); return; }
    if (vfs_create(argv[1], 0) == 0) ser_puts("ok\n");
    else ser_puts("failed\n");
}

static void cmd_write(int argc, char **argv) {
    if (argc < 3) { ser_puts("use: write file text...\n"); return; }
    if (vfs_is_dir(argv[1])) { ser_puts("is a directory\n"); return; }
    char buf[512];
    u32 n = 0;
    for (int i = 2; i < argc; i++) {
        if (i > 2 && n < sizeof(buf) - 2) buf[n++] = ' ';
        for (const char *p = argv[i]; *p && n < sizeof(buf) - 2; p++) buf[n++] = *p;
    }
    buf[n++] = '\n';
    if (vfs_exists(argv[1])) { if (vfs_delete(argv[1]) != 0) { ser_puts("delete failed\n"); return; } }
    if (vfs_create(argv[1], 0) != 0) { ser_puts("create failed\n"); return; }
    int w = vfs_write(argv[1], (const u8 *)buf, 0, n);
    if (w < 0) { ser_puts("write failed\n"); return; }
    ser_puts("ok (");
    ser_dec(n);
    ser_puts(" bytes)\n");
}

static void cmd_rm(int argc, char **argv) {
    if (argc < 2) { ser_puts("use: rm file\n"); return; }
    if (vfs_delete(argv[1]) == 0) ser_puts("ok\n");
    else ser_puts("failed\n");
}

static void cmd_rmdir(int argc, char **argv) {
    if (argc < 2) { ser_puts("use: rmdir dir\n"); return; }
    if (vfs_is_dir(argv[1]) && vfs_delete(argv[1]) == 0) ser_puts("ok\n");
    else ser_puts("failed (not an empty directory?)\n");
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
    if (argc < 3) { ser_puts("use: cp src dst\n"); return; }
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
    u64 npg = (sz + 4095) / 4096;
    u64 phys = pmm_alloc_n(npg);
    if (!phys) { ser_puts("no memory\n"); return; }
    u8 *tmp = (u8*)(unsigned long long)phys;
    int r = vfs_read(argv[1], tmp, 0, sz);
    if (r <= 0) { ser_puts("read failed\n"); pmm_free_n(phys, npg); return; }
    if (!vfs_exists(dst)) {
        if (vfs_create(dst, 0)) { ser_puts("create failed\n"); pmm_free_n(phys, npg); return; }
    }
    if (vfs_write(dst, tmp, 0, sz) < 0) { ser_puts("write failed\n"); }
    else ser_puts("ok\n");
    pmm_free_n(phys, npg);
}

static void cmd_mv(int argc, char **argv) {
    if (argc < 3) { ser_puts("use: mv src dst\n"); return; }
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
    const char *path = (argc > 1) ? argv[1] : ".";
    vfs_entry_t buf[32];
    int n = vfs_list_dir(path, buf, 32);
    if (n < 0) { ser_puts("ls: cannot open directory (permission denied?)\n"); return; }
    if (n == 0) { ser_puts("empty\n"); return; }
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
    if (argc < 2) { ser_puts("use: cat file\n"); return; }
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
    if (argc < 2) { ser_puts("use: service cmd [name]\n"); return; }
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
        if (argc < 3) { ser_puts("use: service start <name>\n"); return; }
        if (service_start(argv[2]) == 0) ser_puts("started\n");
        else ser_puts("failed\n");
    } else if (s_strcmp(argv[1], "stop") == 0) {
        if (argc < 3) { ser_puts("use: service stop <name>\n"); return; }
        if (service_stop(argv[2]) == 0) ser_puts("stopped\n");
        else ser_puts("failed\n");
    } else if (s_strcmp(argv[1], "restart") == 0) {
        if (argc < 3) { ser_puts("use: service restart <name>\n"); return; }
        if (service_restart(argv[2]) == 0) ser_puts("ok\n");
        else ser_puts("failed\n");
    } else if (s_strcmp(argv[1], "status") == 0) {
        if (argc < 3) { ser_puts("use: service status <name>\n"); return; }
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
    ser_puts("Disk:\n");
    ser_puts("  Devices: "); ser_dec(resource_disk_count()); ser_putc('\n');
    ser_puts("Network:\n");
    if (nic_count() > 0) {
        u32 ntx = 0, nrx = 0;
        nic_stats(0, &ntx, &nrx);
        ser_puts("  NIC0 TX: "); ser_dec(ntx);
        ser_puts(" pkts  RX: "); ser_dec(nrx); ser_puts(" pkts\n");
        ser_puts("  IP: 10.0.2.15\n");
    } else {
        ser_puts("  no NIC\n");
    }
    (void)argc; (void)argv;
}
static void cmd_whoami(int argc, char **argv) {
    ser_puts(security_get_name());
    ser_puts(" uid="); ser_dec(security_get_uid());
    ser_puts(" gid="); ser_dec(security_get_gid());
    ser_putc('\n');
    (void)argc; (void)argv;
}

static void ser_octal(u32 v) {
    char b[12];
    int n = 0;
    if (!v) { ser_putc('0'); return; }
    while (v && n < 12) { b[n++] = (char)('0' + (v & 7)); v >>= 3; }
    while (n > 0) ser_putc(b[--n]);
}

static int cli_parse_dec(const char *s, u32 *out) {
    if (!s || !*s) return -1;
    u32 v = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return -1;
        v = v * 10 + (u32)(*s - '0');
    }
    *out = v;
    return 0;
}

static int cli_parse_octal(const char *s, u32 *out) {
    if (!s || !*s) return -1;
    u32 v = 0;
    int n = 0;
    for (; *s; s++, n++) {
        if (*s < '0' || *s > '7' || n >= 4) return -1;
        v = (v << 3) | (u32)(*s - '0');
    }
    *out = v & 0777u;
    return 0;
}

/* Per-user home directories: /root (0700) and /home/<name> (0700,
 * owner = the user).  Created lazily while a root session is active;
 * on the flat pre-tree HFS images they simply appear at the root. */
static void ensure_dir(const char *path, u32 mode, u32 uid, u32 gid) {
    if (!vfs_is_dir(path)) vfs_create(path, 1);
    if (vfs_is_dir(path)) {
        vfs_chmod(path, mode);
        vfs_chown(path, uid, gid);
    }
}

static void ensure_homes(void) {
    ensure_dir("/home", 0755, 0, 0);
    ensure_dir("/root", 0700, 0, 0);
    int n = security_user_count();
    for (int i = 0; i < n; i++) {
        u32 uid = security_user_uid_at(i);
        if (uid == 0) continue;
        char home[64];
        const char *pre = "/home/";
        const char *nm = security_user_name_at(i);
        int k = 0;
        while (pre[k]) { home[k] = pre[k]; k++; }
        int j = 0;
        while (nm[j] && k < 60) home[k++] = nm[j++];
        home[k] = 0;
        ensure_dir(home, 0700, uid, uid);
    }
}

static void goto_home(void) {
    char home[64];
    u32 uid = (u32)security_get_uid();
    int k = 0;
    if (uid == 0) {
        const char *r = "/root";
        while (r[k]) { home[k] = r[k]; k++; }
    } else {
        const char *pre = "/home/";
        const char *nm = security_get_name();
        while (pre[k]) { home[k] = pre[k]; k++; }
        int j = 0;
        while (nm && nm[j] && k < 60) home[k++] = nm[j++];
    }
    home[k] = 0;
    if (vfs_is_dir(home)) {
        int i = 0;
        while (home[i] && i < 255) { g_cwd[i] = home[i]; i++; }
        g_cwd[i] = 0;
        vfs_set_cwd(home);
    }
}

static void cmd_login(int argc, char **argv) {
    if (argc < 3) { ser_puts("use: login <user> <password>\n"); return; }
    if (security_is_root()) ensure_homes();
    int r = security_login(argv[1], argv[2]);
    if (r == 0) {
        ser_puts("login: "); ser_puts(security_get_name());
        ser_puts(" uid="); ser_dec(security_get_uid());
        ser_putc('\n');
        goto_home();
    } else if (r == -2) {
        ser_puts("login: wrong password\n");
    } else {
        ser_puts("login: no such user\n");
    }
}

static void cmd_logout(int argc, char **argv) {
    if (security_is_root()) ensure_homes();
    security_logout();
    ser_puts("logout: guest session (uid 1001)\n");
    goto_home();
    (void)argc; (void)argv;
}

static void cmd_users(int argc, char **argv) {
    int n = security_user_count();
    for (int i = 0; i < n; i++) {
        ser_puts(security_user_name_at(i));
        ser_puts(" uid="); ser_dec(security_user_uid_at(i));
        ser_puts(" gid="); ser_dec(security_user_gid_at(i));
        if (security_user_uid_at(i) == security_get_uid()) ser_puts("  *");
        ser_putc('\n');
    }
    (void)argc; (void)argv;
}

static void cmd_chmod(int argc, char **argv) {
    if (argc < 3) { ser_puts("use: chmod <octal> <file>\n"); return; }
    u32 mode;
    if (cli_parse_octal(argv[1], &mode) != 0) { ser_puts("chmod: bad mode\n"); return; }
    if (vfs_chmod(argv[2], mode) != 0) {
        ser_puts("chmod: failed (denied or unsupported fs)\n");
        return;
    }
    ser_puts("chmod: ");
    ser_puts(argv[2]);
    ser_puts(" -> 0");
    ser_octal(mode);
    ser_putc('\n');
}

static void cmd_chown(int argc, char **argv) {
    if (argc < 4) { ser_puts("use: chown <uid> <gid> <file>\n"); return; }
    u32 uid, gid;
    if (cli_parse_dec(argv[1], &uid) != 0 || cli_parse_dec(argv[2], &gid) != 0) {
        ser_puts("chown: bad uid/gid\n");
        return;
    }
    if (vfs_chown(argv[3], uid, gid) != 0) {
        ser_puts("chown: failed (root only, HFS only)\n");
        return;
    }
    ser_puts("chown: ok\n");
}

#ifndef MINIMAL
static void cmd_gui(int argc, char **argv) {
    if (argc > 1 && argv[1][0] == 's' && argv[1][1] == 'h') {
        gui_shot();
        return;
    }
    gui_start();
    (void)argc; (void)argv;
}
static void cmd_mouse(int argc, char **argv) {
    int x, y, b;
    mouse_get_state(&x, &y, &b);
    ser_puts("  Position: "); ser_dec(x); ser_puts(", "); ser_dec(y); ser_putc('\n');
    ser_puts("  Buttons:  "); ser_dec(b); ser_putc('\n');
    ser_puts("  IRQ12 count: "); ser_dec(mouse_irq_count()); ser_putc('\n');
    {
        extern u32 usb_mouse_dbg(u32 *pkts, u32 *polls);
        u32 pk = 0, po = 0;
        u32 ma = usb_mouse_dbg(&pk, &po);
        ser_puts("  USB mouse addr: "); ser_dec(ma); ser_putc('\n');
        ser_puts("  USB mouse pkts: "); ser_dec(pk); ser_putc('\n');
        ser_puts("  USB mouse polls: "); ser_dec(po); ser_putc('\n');
    }
    {
        extern void keyboard_stats(u32 *fill, u32 *isr_total, u32 *calls, u32 *caps);
        extern volatile u32 kbd_usb_puts;
        extern volatile u32 hid_kbd_reports;
        extern u8 hid_kbd_lastrep[8];
        u32 fill = 0, isr = 0, calls = 0, caps = 0;
        keyboard_stats(&fill, &isr, &calls, &caps);
        ser_puts("  Kbd buf fill: "); ser_dec(fill);
        ser_puts(" isr: "); ser_dec(isr);
        ser_puts(" usbputs: "); ser_dec(kbd_usb_puts);
        ser_puts(" getc calls/caps: "); ser_dec(calls); ser_putc('/'); ser_dec(caps); ser_putc('\n');
        ser_puts("  USB kbd reports: "); ser_dec(hid_kbd_reports);
        ser_puts(" last:");
        for (int i = 0; i < 8; i++) { ser_putc(' '); ser_hex(hid_kbd_lastrep[i]); }
        ser_putc('\n');
    }
    (void)argc; (void)argv;
}

static u8 s_arp_frame[60];
static void cmd_nic(int argc, char **argv) {
    (void)argc;
    if (nic_count() == 0) { ser_puts("no NIC\n"); return; }
    u8 mac[6];
    if (nic_get_mac(0, mac)) { ser_puts("mac read failed\n"); return; }
    ser_puts("  MAC: "); ser_mac(mac); ser_putc('\n');
    u32 tx, rx;
    nic_stats(0, &tx, &rx);
    ser_puts("  TX packets: "); ser_dec(tx); ser_putc('\n');
    ser_puts("  RX packets: "); ser_dec(rx); ser_putc('\n');
    if (argc > 1 && s_strcmp(argv[1], "dbg") == 0) {
        nic_dump(0);
        return;
    }
    if (argc > 1 && s_strcmp(argv[1], "lb") == 0) {
        int r = nic_loopback_test(0);
        ser_puts("  LB result: "); ser_dec(r); ser_putc(10);
        return;
    }
    /* ARP who-has 10.0.2.2 (QEMU gateway) broadcast test frame */
    if (argc > 1 && s_strcmp(argv[1], "arp") == 0) {
        for (int i = 0; i < 6; i++) { s_arp_frame[i] = 0xFF; }
        for (int i = 0; i < 6; i++) { s_arp_frame[6 + i] = mac[i]; }
        s_arp_frame[12] = 0x08; s_arp_frame[13] = 0x06;
        s_arp_frame[14] = 0x00; s_arp_frame[15] = 0x01;
        s_arp_frame[16] = 0x08; s_arp_frame[17] = 0x00;
        s_arp_frame[18] = 6;    s_arp_frame[19] = 4;
        s_arp_frame[20] = 0x00; s_arp_frame[21] = 0x01;
        for (int i = 0; i < 6; i++) { s_arp_frame[22 + i] = mac[i]; }
        s_arp_frame[28] = 10; s_arp_frame[29] = 0; s_arp_frame[30] = 0; s_arp_frame[31] = 2;
        for (int i = 0; i < 6; i++) { s_arp_frame[32 + i] = 0; }
        s_arp_frame[38] = 10; s_arp_frame[39] = 0; s_arp_frame[40] = 0; s_arp_frame[41] = 15;
        for (int i = 42; i < 60; i++) s_arp_frame[i] = 0;
        int rc = nic_tx_packet(0, s_arp_frame, 60);
        ser_puts("  ARP sent (rc="); ser_dec(rc); ser_putc(')');
        ser_putc('\n');
        for (int i = 0; i < 200; i++) {
            u32 len = 64;
            u8 pkt[64];
            int r = nic_rx_packet(0, pkt, &len);
            if (r > 0) {
                ser_puts("  RX: "); ser_dec(r); ser_puts(" bytes, ethertype ");
                ser_hex(pkt[12] << 8 | pkt[13]); ser_putc('\n');
                break;
            }
            task_yield();
        }
    }
    /* Loopback test: send on NIC0, poll RX on NIC1 (hub-connected) */
    if (argc > 1 && s_strcmp(argv[1], "loop") == 0) {
        for (int i = 0; i < 6; i++) { s_arp_frame[i] = 0xFF; }
        for (int i = 0; i < 6; i++) { s_arp_frame[6 + i] = mac[i]; }
        s_arp_frame[12] = 0x08; s_arp_frame[13] = 0x06;
        s_arp_frame[14] = 0x00; s_arp_frame[15] = 0x01;
        s_arp_frame[16] = 0x08; s_arp_frame[17] = 0x00;
        s_arp_frame[18] = 6;    s_arp_frame[19] = 4;
        s_arp_frame[20] = 0x00; s_arp_frame[21] = 0x01;
        for (int i = 0; i < 6; i++) { s_arp_frame[22 + i] = mac[i]; }
        s_arp_frame[28] = 10; s_arp_frame[29] = 0; s_arp_frame[30] = 0; s_arp_frame[31] = 2;
        for (int i = 0; i < 6; i++) { s_arp_frame[32 + i] = 0; }
        s_arp_frame[38] = 10; s_arp_frame[39] = 0; s_arp_frame[40] = 0; s_arp_frame[41] = 15;
        for (int i = 42; i < 60; i++) s_arp_frame[i] = 0;
        int rc = nic_tx_packet(0, s_arp_frame, 60);
        ser_puts("  ARP sent on NIC0 (rc="); ser_dec(rc); ser_putc(')');
        ser_putc('\n');
        if (nic_count() > 1) {
            u8 mac1[6];
            if (nic_get_mac(1, mac1)) { ser_puts("  mac1 read failed\n"); }
            ser_puts("  NIC1 MAC: "); ser_mac(mac1); ser_putc('\n');
            int got = 0;
            for (int i = 0; i < 400; i++) {
                u32 len = 64;
                u8 pkt[64];
                int r2 = nic_rx_packet(1, pkt, &len);
                if (r2 > 0) {
                    ser_puts("  NIC1 RX: "); ser_dec(r2); ser_puts(" bytes, ethertype ");
                    ser_hex(pkt[12] << 8 | pkt[13]); ser_putc('\n');
                    got = 1;
                    break;
                }
                task_yield();
            }
            if (!got) ser_puts("  NIC1 RX: NO PACKET\n");
        }
    }
}

#include "pmm.h"
static void cmd_dns(int argc, char **argv) {
    if (argc < 2) { ser_puts("use: dns <name> [server-ip]\n"); return; }
    u32 server = net_dns_server();
    if (argc >= 3 && ip_pton(argv[2], &server)) { ser_puts("bad server ip\n"); return; }
    u32 ip;
    ser_puts(argv[1]); ser_puts(" -> ");
    if (dns_resolve(argv[1], server, &ip, 300) != 0) { ser_puts("failed\n"); return; }
    ser_dec((ip >> 24) & 0xFF); ser_putc('.');
    ser_dec((ip >> 16) & 0xFF); ser_putc('.');
    ser_dec((ip >> 8) & 0xFF); ser_putc('.');
    ser_dec(ip & 0xFF); ser_putc('\n');
}

static void cmd_ping(int argc, char **argv) {
    if (argc < 2) { ser_puts("use: ping ip\n"); return; }
    if (nic_count() == 0) { ser_puts("no NIC\n"); return; }
    u32 ip;
    if (ip_pton(argv[1], &ip)) {
        if (dns_resolve(argv[1], net_dns_server(), &ip, 300) != 0) {
            ser_puts("cannot resolve\n"); return;
        }
    }
    ser_puts("ping "); ser_puts(argv[1]); ser_puts(" ... ");
    int r = icmp_ping(ip, 0x1234, 1);
    if (r == 0) ser_puts("ok (echo reply)\n");
    else if (r == -2) ser_puts("timeout\n");
    else ser_puts("tx error\n");
}


static void cmd_tcpget(int argc, char **argv) {
    if (argc < 4) { ser_puts("use: tcpget ip|host port path\n"); return; }
    u32 ip;
    if (ip_pton(argv[1], &ip)) {
        if (dns_resolve(argv[1], net_dns_server(), &ip, 300) != 0) {
            ser_puts("cannot resolve "); ser_puts(argv[1]); ser_putc('\n'); return;
        }
    }
    int port = 0;
    for (char *p = argv[2]; *p; p++) port = port * 10 + (*p - 48);
    if (tcp_connect(ip, (u16)port)) { ser_puts("connect fail\n"); return; }
    ser_puts("connected\n");
    {
        static char req[256];
        u32 w = 0;
        const char *g = "GET ";
        for (u32 i = 0; g[i] && w < 200; i++) req[w++] = g[i];
        for (u32 i = 0; argv[3][i] && w < 200; i++) req[w++] = argv[3][i];
        const char *h = " HTTP/1.0\r\nHost: x\r\n\r\n";
        for (u32 i = 0; h[i] && w < 250; i++) req[w++] = h[i];
        if (tcp_send((const u8*)req, w)) { ser_puts("send fail\n"); tcp_close(); return; }
    }
    for (;;) {
        static u8 rb[512];
        int n = tcp_recv(rb, sizeof(rb), 500);
        if (n < 0) break;
        if (n == 0) { ser_puts("(timeout)\n"); break; }
        for (int i = 0; i < n; i++) {
            char c = (char)rb[i];
            ser_putc((c >= 32 && c < 127) || c == 10 || c == 13 ? c : 46);
        }
    }
    tcp_close();
    ser_puts("\n[tcpget done]\n");
}

static void cmd_net(int argc, char **argv) {
    if (argc < 2) {
        ser_puts("use: net ip|dns|udp|rx\n");
        return;
    }
    if (s_strcmp(argv[1], "ip") == 0) {
        if (argc >= 3) {
            u32 nip; if (ip_pton(argv[2], &nip)==0) { net_set_ip(nip); ser_puts("ip set to "); ser_puts(argv[2]); ser_putc(10); } else ser_puts("bad ip\n"); return;
        }
        u32 ip = net_ip();
        ser_puts("ip="); { ser_dec((ip>>24)&0xFF); ser_putc(46); ser_dec((ip>>16)&0xFF); ser_putc(46); ser_dec((ip>>8)&0xFF); ser_putc(46); ser_dec(ip&0xFF); } ser_puts(" mac=");
        u8 mac[6];
        net_get_mac(mac);
        { const char *h = "0123456789ABCDEF";
          for (int i = 0; i < 6; i++) {
            if (i) ser_putc(':');
            ser_putc(h[(mac[i] >> 4) & 0xF]);
            ser_putc(h[mac[i] & 0xF]);
          } ser_putc('\n'); }
        (void)ip;
    } else if (s_strcmp(argv[1], "dns") == 0) {
        if (argc >= 3) {
            u32 nip; if (ip_pton(argv[2], &nip)==0) { net_set_dns_server(nip); ser_puts("dns server set to "); ser_puts(argv[2]); ser_putc(10); } else ser_puts("bad ip\n"); return;
        }
        u32 ip = net_dns_server();
        ser_puts("dns="); { ser_dec((ip>>24)&0xFF); ser_putc(46); ser_dec((ip>>16)&0xFF); ser_putc(46); ser_dec((ip>>8)&0xFF); ser_putc(46); ser_dec(ip&0xFF); } ser_putc('\n');
    } else if (s_strcmp(argv[1], "udp") == 0) {
        if (argc < 5) { ser_puts("use: net udp ip port data\n"); return; }
        u32 ip;
        if (ip_pton(argv[2], &ip)) { ser_puts("bad ip\n"); return; }
        int port = 0;
        for (char *p = argv[3]; *p; p++) port = port * 10 + (*p - '0');
        ser_puts("udp -> "); ser_puts(argv[2]); ser_puts(":");
        ser_dec(port); ser_puts(" data="); ser_puts(argv[4]); ser_putc('\n');
        int r = udp_tx(ip, 12345, (u16)port, (const u8*)argv[4], s_len(argv[4]));
        if (r) { ser_puts("tx error "); ser_dec(r); ser_putc('\n'); }
        else ser_puts("udp sent\n");
    } else if (s_strcmp(argv[1], "rx") == 0) {
        ser_puts("udp rx count="); ser_dec(udp_rx_count()); ser_putc('\n');
        u8 buf[512];
        u32 len = 0;
        udp_rx_last(buf, &len);
        if (len) {
            ser_puts("last: ");
            for (u32 i = 0; i < len; i++) {
                char c = (char)buf[i];
                ser_putc((c >= ' ' && c < 127) ? c : '.');
            }
            ser_putc('\n');
        } else {
            ser_puts("(no udp packet received)\n");
        }
    } else {
        ser_puts("unknown: "); ser_puts(argv[1]); ser_putc('\n');
    }
}


static void cmd_tftp(int argc, char **argv) {
    if (argc < 3) {
        ser_puts("use: tftp ip file [addr]\n");
        return;
    }
    u32 sip;
    if (ip_pton(argv[1], &sip)) { ser_puts("bad ip\n"); return; }
    u32 addr = 0;
    int autofree = 0;
    u64 autophys = 0;
    u32 autonpg = 0;
    /* Default scratch comes from PMM (0x1000000 overlaps allocator range). */
    if (argc < 4) {
        autonpg = 128;
        autophys = pmm_alloc_n(autonpg);
        if (!autophys) { ser_puts("no memory\n"); return; }
        addr = (u32)autophys;
        autofree = 1;
    }
    if (argc >= 4) {
        addr = 0;
        const char *s = argv[3];
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
        while (*s) {
            char ch = *s++;
            u8 v;
            if (ch >= '0' && ch <= '9') v = ch - '0';
            else if (ch >= 'a' && ch <= 'f') v = ch - 'a' + 10;
            else if (ch >= 'A' && ch <= 'F') v = ch - 'A' + 10;
            else break;
            addr = (addr << 4) | v;
        }
    }
    int sz = tftp_get(sip, argv[2], (u8 *)(unsigned long long)addr, 512 * 1024);
    if (sz > 0) {
        ser_puts("TFTP: loaded ");
        ser_dec(sz);
        ser_puts(" bytes\n");
    } else {
        ser_puts("TFTP: failed\n");
    }
    if (autofree) pmm_free_n(autophys, autonpg);
}

#ifndef MINIMAL
static void cmd_install(int argc, char **argv) {
    (void)argc; (void)argv;
    char model[41];
    u64 sectors = 0;
    ser_puts("HilalOS HDD installer\n");
    extern int ahci_identify(u16 *out);
    {
        u16 _dbg[256];
        int _r = ahci_identify(_dbg);
        ser_puts("[inst] ahci_identify="); ser_dec(_r); ser_puts(" sig="); ser_hex(_dbg[0]); ser_putc(10);
        (void)_r;
    }
    if (ata_identify(model, &sectors) != 0) {
        ser_puts("No ATA disk (try IDE mode)\n");
        return;
    }
    {
        int i = 40;
        while (i > 0 && (model[i - 1] == ' ' || model[i - 1] == 0)) i--;
        model[i] = 0;
    }
    ser_puts("Disk: ");
    ser_puts(model);
    ser_puts("  size: ");
    ser_dec((sectors * 512ull) / (1024ull * 1024ull));
    ser_puts(" MB\n");
    ser_puts("WARNING: erases the disk! Type YES to continue:\n");
    char line[16];
    readline(line, 16);
    if (s_strcmp(line, "YES") != 0) {
        ser_puts("aborted\n");
        return;
    }
    extern int install_write(void);
    if (install_write() == 0)
        ser_puts("Done. Remove USB, reboot.\n");
    else
        ser_puts("Install FAILED.\n");
}
#endif

static void cmd_nvme(int argc, char **argv) {
    (void)argc; (void)argv;
    if (nvme_count() == 0) { ser_puts("no NVMe\n"); return; }
    u8 *b = (u8*)(unsigned long long)pmm_alloc();
    if (!b) { ser_puts("no page\n"); return; }
    int rc = nvme_identify(0, b);
    if (rc) { ser_puts("identify rc="); ser_dec(rc); ser_putc('\n'); return; }
    ser_puts("  VID: "); ser_hex((b[0] | (b[1] << 8)) & 0xFFFF);
    ser_puts("  SSVID: "); ser_hex((b[2] | (b[3] << 8)) & 0xFFFF); ser_putc('\n');
    ser_puts("  SN:  ");
    for (int i = 0; i < 20; i++) ser_putc(b[8 + i]);
    ser_putc('\n');
    ser_puts("  MN:  ");
    for (int i = 0; i < 40; i++) ser_putc(b[24 + i]);
    ser_putc('\n');
    rc = nvme_identify_ns(0, 1, b);
    if (rc) { ser_puts("ns identify rc="); ser_dec(rc); ser_putc('\n'); return; }
    u64 nsz = (u64)b[0] | ((u64)b[1] << 8) | ((u64)b[2] << 16) | ((u64)b[3] << 24) |
              ((u64)b[4] << 32) | ((u64)b[5] << 40) | ((u64)b[6] << 48) | ((u64)b[7] << 56);
    ser_puts("  NSZE: "); ser_hex(nsz); ser_puts(" ("); ser_hex(nsz * 512); ser_puts(" bytes)\n");
    rc = nvme_read(0, 0, b, 0);
    if (rc) { ser_puts("read rc="); ser_dec(rc); ser_putc('\n'); return; }
    ser_puts("  LBA0 data:");
    for (int i = 0; i < 32; i++) { ser_putc(' '); ser_hex(b[i]); }
    ser_putc('\n');
    ser_puts("  LBA0 ascii: ");
    for (int i = 0; i < 16; i++) {
        char c = (char)b[i];
        ser_putc((c >= ' ' && c < 127) ? c : '.');
    }
    ser_putc('\n');
    rc = nvme_read(0, 1, b, 0);
    if (rc) { ser_puts("read1 rc="); ser_dec(rc); ser_putc('\n'); return; }
    ser_puts("  LBA1 data first8:");
    for (int i = 0; i < 8; i++) { ser_putc(' '); ser_hex(b[i]); }
    ser_putc('\n');
}

extern u8 user_prog_start[], user_prog_end[];

static void cmd_ring3(int argc, char **argv) {
    (void)argc; (void)argv;
    { extern void net_telem(const char *s); net_telem("R3a"); }
    u64 code_len = (u64)user_prog_end - (u64)user_prog_start;
    u64 code_phys = pmm_alloc();
    u64 stack_phys = pmm_alloc();
    if (!code_phys || !stack_phys) { ser_puts("  no free page\n"); return; }
    u8 *dst = (u8*)(unsigned long long)code_phys;
    u8 *src = (u8*)(unsigned long long)user_prog_start;
    for (u64 i = 0; i < code_len; i++) dst[i] = src[i];
    u64 user_virt = 0x70000000ULL;
    { extern void user_mm_reset(void); extern void user_fds_reset(void);
      extern void fork_abandon_cleanup(void);
      fork_abandon_cleanup();
      user_mm_reset(); user_fds_reset(); }
    paging_map_user_page(user_virt, code_phys);
    paging_map_user_page(user_virt + 0x1000, stack_phys);
    u64 mode = 0;
    if (argc > 1 && argv[1][0] == 'p' && argv[1][1] == 'f') mode = 1;
    if (argc > 1 && argv[1][0] == 'p' && argv[1][1] == 'f' && argv[1][2] == '2') mode = 2;
    ser_puts("  [ring3] mapped code+stack ("); ser_dec(code_len); ser_puts("B), entering...\n");
    { extern void net_telem(const char *s); net_telem("R3b"); }
    { extern u64 user_pml4_phys(void);
      enter_ring3((void (*)(void))(unsigned long long)user_virt,
                  user_virt + 0x1000 + 0xFC0, mode, user_pml4_phys()); }
    { extern void net_telem(const char *s); net_telem("R3c"); }
    ser_puts("  [ring3] returned to kernel (exit/fault)\n");
}

static void cmd_usbtest(int argc, char **argv) {
    (void)argc; (void)argv;
    extern void usb_set_off(int v);
    extern int usb_init(void);
    extern void usb_report(void);
    ser_puts("usbtest: enabling USB...\n");
    usb_set_off(0);
    int r = usb_init();
    ser_puts("usbtest: init="); ser_dec(r); ser_putc('\n');
    usb_report();
}

static void cmd_usbstat(int argc, char **argv) {
    (void)argc; (void)argv;
    extern void usb_report(void);
    usb_report();
}

static void cmd_usbintr(int argc, char **argv) {
    (void)argc; (void)argv;
    extern int usb_count(void);
    extern int usb_intr_start_first(int addr, int ep_num, int max_pkt);
    extern int usb_intr_poll(u8 *out, int out_len);
    ser_puts("[usbintr] controllers: "); ser_dec(usb_count()); ser_putc('\n');
    int r = usb_intr_start_first(1, 1, 8);
    if (r) { ser_puts("  start failed\n"); return; }
    ser_puts("  listening...\n");
    ser_puts("  q exits (remote)\n");
    for (int k = 0; k < 500; k++) {
        u8 rep[8];
        int n = usb_intr_poll(rep, sizeof rep);
        if (n > 0) {
            ser_puts("  [usbint] report: ");
            for (int j = 0; j < n; j++) { ser_hex(rep[j]); ser_putc(' '); }
            ser_putc('\n');
            if (n >= 2 && rep[2] == 0x14) { ser_puts("  [usbint] done ('q')\n"); return; }
        }
        volatile int i; for (i = 0; i < 2000; i++) asm volatile("pause");
    }
    ser_puts("  timeout\n");
}


static void cmd_chain(int argc, char **argv) {
    (void)argc; (void)argv;
    extern u32 g_chain_booted;
    ser_puts("chain_booted=");
    ser_dec(g_chain_booted);
    ser_puts(" mem510=");
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
    ser_hex(*(volatile u32 *)(unsigned long long)0x510);
#pragma GCC diagnostic pop
    ser_putc('\n');
}

static void cmd_frzlog(int argc, char **argv) {
    extern int ata_read_sectors(u32 lba, u32 count, u8 *buf);
    (void)argc; (void)argv;
    u8 sec[512];
    if (ata_read_sectors(262144u, 1, sec) != 0) { ser_puts("frzlog: ata read fail\n"); return; }
    if (sec[0] != 'F' || sec[1] != 'R' || sec[2] != 'Z' || sec[3] != 'L') {
        ser_puts("frzlog: no log yet\n"); return;
    }
    u32 seq = (u32)sec[4] | ((u32)sec[5] << 8) | ((u32)sec[6] << 16) | ((u32)sec[7] << 24);
    u64 tk = 0;
    for (int i = 0; i < 8; i++) tk |= (u64)sec[8 + i] << (8 * i);
    u32 stage = (u32)sec[16] | ((u32)sec[17] << 8) | ((u32)sec[18] << 16) | ((u32)sec[19] << 24);
    u16 sts1 = (u16)sec[20] | ((u16)sec[21] << 8);
    u16 sts2 = (u16)sec[22] | ((u16)sec[23] << 8);
    u16 tc2 = (u16)sec[24] | ((u16)sec[25] << 8);
    u16 bs1 = (u16)sec[26] | ((u16)sec[27] << 8);
    u16 bs2 = (u16)sec[28] | ((u16)sec[29] << 8);
    u16 bt2 = (u16)sec[30] | ((u16)sec[31] << 8);
    u32 smi = (u32)sec[32] | ((u32)sec[33] << 8) | ((u32)sec[34] << 16) | ((u32)sec[35] << 24);
    u32 gcs = (u32)sec[36] | ((u32)sec[37] << 8) | ((u32)sec[38] << 16) | ((u32)sec[39] << 24);
    u32 bsmi = (u32)sec[40] | ((u32)sec[41] << 8) | ((u32)sec[42] << 16) | ((u32)sec[43] << 24);
    u32 bgcs = (u32)sec[44] | ((u32)sec[45] << 8) | ((u32)sec[46] << 16) | ((u32)sec[47] << 24);
    u16 btmr = (u16)sec[52] | ((u16)sec[53] << 8);
    ser_puts("frzlog seq="); ser_dec(seq);
    ser_puts(" tick="); ser_dec(tk);
    ser_puts(" stage="); ser_hex(stage);
    ser_puts(" sts1="); ser_hex(sts1);
    ser_puts(" sts2="); ser_hex(sts2);
    ser_puts(" tco2cnt="); ser_hex(tc2);
    ser_puts(" smi="); ser_hex(smi);
    ser_puts(" gcs="); ser_hex(gcs);
    ser_puts(" boot[sts1="); ser_hex(bs1);
    ser_puts(" sts2="); ser_hex(bs2);
    ser_puts(" tco2="); ser_hex(bt2);
    ser_puts(" smi="); ser_hex(bsmi);
    ser_puts(" gcs="); ser_hex(bgcs);
    ser_puts(" boot_tmr="); ser_hex(btmr);
    ser_puts("]\n");
}

static void cmd_hfs(int argc, char **argv) {
    extern int hfs_mount(u32 base_lba);
    extern int hfs_info(void);
    extern int hfs_ls_root(void);
    if (hfs_mount(1048576u) != 0) { ser_puts("hfs: no HFS superblock at LBA1048576\n"); return; }
    if (argc > 1 && argv[1][0] == 'l') {
        if (hfs_ls_root() < 0) ser_puts("hfs: ls failed\n");
        return;
    }
    if (argc > 1 && argv[1][0] == 'i') {
        hfs_info();
        return;
    }
    if (argc > 1 && argv[1][0] == 'm') {
        extern int hfs_mkfile(const char *name, const char *data, u32 len);
        if (!security_is_root()) { ser_puts("hfs: mkfile requires root\n"); return; }
        if (argc < 4) { ser_puts("usage: hfs mkfile <name> <text...>\n"); return; }
        char buf[512];
        u32 n = 0;
        for (int ai = 3; ai < argc && n < sizeof(buf) - 1; ai++) {
            if (ai > 3 && n < sizeof(buf) - 1) buf[n++] = ' ';
            for (const char *q = argv[ai]; *q && n < sizeof(buf) - 1; q++) buf[n++] = *q;
        }
        buf[n] = 0;
        int rc = hfs_mkfile(argv[2], buf, n);
        ser_puts(rc == 0 ? "hfs: created\n" : "hfs: mkfile failed\n");
        return;
    }
    if (argc > 1 && argv[1][0] == 'c') {
        extern int hfs_cat(const char *name);
        if (argc < 3) { ser_puts("usage: hfs cat <name>\n"); return; }
        if (vfs_access(argv[2], PERM_READ) != 0) { ser_puts("hfs: permission denied\n"); return; }
        if (hfs_cat(argv[2]) != 0) ser_puts("hfs: cat failed (not found?)\n");
        return;
    }
    ser_puts("usage: hfs info|ls|cat <name>|mkfile <name> <text...>\n");
}

static void cmd_watchdog(int argc, char **argv) {
    extern int wd_init(void);
    extern int wd_status(u16 *tco, u16 *rld, u16 *cnt);
    extern void wd_pet(void);
    extern void wd_stop(void);
    extern int wd_arm_ticks(u16 ticks);
    extern int wd_hang_arm(u16 ticks);
    extern int wd_test_reset(void);
    extern int wd_rearm(void);
    extern int wd_smi_set(int on);
    extern int wd_active(void);
    extern int wd_reset_armed(void);
    extern u32 wd_gcs_base(void);
    extern u32 wd_gcs_value(void);
    extern u32 wd_smi_value(void);
    extern u16 wd_sts1(void);
    extern u16 wd_sts2(void);
    extern u16 wd_tmr_init(void);
    extern u16 wd_tco2cnt(void);
    extern u16 wd_boot_sts1(void);
    extern u16 wd_boot_sts2(void);
    extern u16 wd_boot_tco2(void);
    extern u8 wd_boot_cf9(void);
    extern int wd_fullrst_set(int on);
    extern int wd_cf9(void);
    extern void frz_mark(u32 stage);

    frz_mark(0x40u + (argc > 1 ? (u32)(unsigned char)argv[1][0] : 0u));
    if (argc > 1 && argv[1][0] == 'h') {
        if (wd_init() != 0 || !wd_active()) { ser_puts("watchdog: no TCO\n"); return; }
        if (!wd_reset_armed()) { ser_puts("watchdog: NO_REBOOT stuck, reset will NOT happen\n"); return; }
        u16 ticks = (u16)(wd_tmr_init() & 0x3FFu);
        if (ticks < 4u) ticks = 0x1Eu;
        if (wd_hang_arm(ticks) != 0) { ser_puts("watchdog: hang arm failed\n"); return; }
        ser_puts("watchdog: hard hang, TCO reset expected in ~");
        ser_dec(((u64)ticks * 12u + 9u) / 10u);
        ser_puts("s (ticks=");
        ser_dec(ticks);
        ser_puts(")\n");
        __asm__ volatile("cli");
        for (;;) __asm__ volatile("hlt");
    }
    if (argc > 1 && argv[1][0] == 'g') {
        if (wd_init() != 0 || !wd_active()) { ser_puts("watchdog: no TCO\n"); return; }
        u16 n = 4;
        if (argc > 2) {
            u16 v = 0;
            char *p2 = argv[2];
            while (*p2 >= '0' && *p2 <= '9' && v <= 0x3FFu) {
                v = (u16)(v * 10u + (u16)(*p2 - '0'));
                p2++;
            }
            if (v >= 4u && v <= 0x3FFu) n = v;
        }
        if (wd_hang_arm(n) != 0) { ser_puts("watchdog: spin arm failed\n"); return; }
        ser_puts("watchdog: SPIN hang (IF=1), TCO reset in ~");
        ser_dec(((u64)n * 12u + 9u) / 10u);
        ser_puts("s\n");
        { volatile u64 spin = 0;
          for (;;) { __asm__ volatile("sti"); spin++; } }
    }
    if (argc > 1 && argv[1][0] == 'z') {
        ser_puts("watchdog: CF9 hard reset (PLTRST#, FULL_RST=0)...\n");
        outb(0xCF9, (u8)(inb(0xCF9) & ~0x08u));
        outb(0xCF9, 0x02);
        outb(0xCF9, 0x06);
        for (;;) { __asm__ volatile("pause"); }
    }
    if (argc > 1 && argv[1][0] == 'f') {
        int on = !(argc > 2 && argv[2][0] == 'o' && argv[2][1] == 'f');
        int cur = wd_fullrst_set(on);
        ser_puts("watchdog: FULL_RST ");
        ser_puts(on ? "on" : "off");
        ser_puts(" cf9="); ser_hex((u64)(u32)wd_cf9());
        ser_puts(cur == (on ? 1 : 0) ? " ok\n" : " FAILED\n");
        return;
    }
    if (argc > 1 && argv[1][0] == 'p') { wd_pet(); ser_puts("watchdog: petted\n"); return; }
    if (argc > 1 && argv[1][0] == 'o') { wd_stop(); ser_puts("watchdog: stopped (halted, NO_REBOOT=1)\n"); return; }
    if (argc > 1 && argv[1][0] == 'x') {
        if (wd_init() != 0 || !wd_active()) { ser_puts("watchdog: no TCO\n"); return; }
        if (!wd_reset_armed()) { ser_puts("watchdog: NO_REBOOT stuck, aborting test\n"); return; }
        if (wd_test_reset() != 0) { ser_puts("watchdog: test arm failed\n"); return; }
        ser_puts("watchdog: TEST armed (4 ticks), platform reset in ~5s\n");
        return;
    }
    if (argc > 1 && argv[1][0] == 'r') {
        if (wd_rearm() != 0) { ser_puts("watchdog: not initialized\n"); return; }
        ser_puts("watchdog: rearmed (30 ticks), auto-pet on\n");
        return;
    }
    if (argc > 1 && argv[1][0] == 't') {
        if (wd_init() != 0 || !wd_active()) { ser_puts("watchdog: no TCO\n"); return; }
        u16 n = 0;
        if (argc > 2) {
            char *p2 = argv[2];
            while (*p2 >= '0' && *p2 <= '9' && n <= 0x3FFu) {
                n = (u16)(n * 10u + (u16)(*p2 - '0'));
                p2++;
            }
        }
        if (n < 4u || n > 0x3FFu) { ser_puts("usage: watchdog t <ticks 4..1023>\n"); return; }
        if (wd_arm_ticks(n) != 0) { ser_puts("watchdog: set failed\n"); return; }
        ser_puts("watchdog: ticks="); ser_dec(n);
        ser_puts(" (~"); ser_dec(((u64)n * 12u + 9u) / 10u); ser_puts("s if hung)\n");
        return;
    }
    if (argc > 1 && argv[1][0] == 's') {
        if (wd_init() != 0) { ser_puts("watchdog: no TCO\n"); return; }
        if (argc < 3) { ser_puts("usage: watchdog s on|off\n"); return; }
        int on = (argv[2][0] == 'o' && argv[2][1] == 'n');
        u32 before = wd_smi_value();
        int rc = wd_smi_set(on);
        u32 after = wd_smi_value();
        ser_puts("watchdog: SMI_EN "); ser_hex(before);
        ser_puts(" -> "); ser_hex(after);
        ser_puts(rc == 0 ? "  ok\n" : "  FAILED\n");
        return;
    }
    u16 tco = 0, rld = 0, cnt = 0;
    if (wd_init() != 0) { ser_puts("watchdog: no TCO base\n"); return; }
    wd_status(&tco, &rld, &cnt);
    ser_puts("  TCO base: "); ser_hex(tco);
    ser_puts("  reload: "); ser_hex(rld);
    ser_puts("  cnt: "); ser_hex(cnt);
    ser_puts("  tmr-init: "); ser_hex(wd_tmr_init());
    ser_puts("  tco2cnt: "); ser_hex(wd_tco2cnt());
    ser_puts("  boot[sts1:"); ser_hex(wd_boot_sts1());
    ser_puts(" sts2:"); ser_hex(wd_boot_sts2());
    ser_puts(" tco2:"); ser_hex(wd_boot_tco2()); ser_puts("]");
    ser_puts(" cf9:"); ser_hex((u64)(u32)wd_cf9());
    ser_puts(" bootcf9:"); ser_hex((u64)wd_boot_cf9());
    ser_puts("  sts1: "); ser_hex(wd_sts1());
    ser_puts("  sts2: "); ser_hex(wd_sts2());
    ser_puts("  GCS: "); ser_hex(wd_gcs_base()); ser_puts("="); ser_hex(wd_gcs_value());
    ser_puts("  SMI_EN: "); ser_hex(wd_smi_value());
    ser_puts("  armed: "); ser_dec((u64)wd_active());
    ser_puts("  NO_REBOOT=0: "); ser_dec((u64)wd_reset_armed());
    ser_putc('\n');
}

static void cmd_netboot(int argc, char **argv) {
    (void)argc; (void)argv;
    extern int bootmenu_netboot(void);
    extern void hdd_netboot_count_set(u32);
    hdd_netboot_count_set(0);
    if (bootmenu_netboot() != 0)
        ser_puts("netboot failed\n");
}

static void cmd_atadiag(int argc, char **argv) {
    (void)argc; (void)argv;
    extern u16 ata_sel_base; extern u8 ata_sel_drive;
    extern int ata_identify(char *model_out, u64 *lba_out);
    ser_puts("ata sel base=");
    ser_hex(ata_sel_base);
    ser_puts(" drive=");
    ser_hex(ata_sel_drive);
    ser_putc('\n');
    struct {u16 base; u8 drive;} tbl[4] = {{0x1F0,0xE0},{0x1F0,0xF0},{0x170,0xE0},{0x170,0xF0}};
    for (int i = 0; i < 4; i++) {
        outb(tbl[i].base + 6, tbl[i].drive);
        for (int k = 0; k < 4; k++) inb(tbl[i].base + 7);
        u8 st = inb(tbl[i].base + 7);
        ser_puts("port ");
        ser_hex(tbl[i].base);
        ser_puts(tbl[i].drive == 0xE0 ? " master st=" : " slave st=");
        ser_hex(st);
        ser_putc('\n');
    }
    char model[41]; u64 lba = 0;
    model[0] = 0;
    if (ata_identify(model, &lba) == 0) {
        ser_puts("identify: ");
        ser_puts(model);
        ser_puts(" lba=");
        ser_dec(lba);
        ser_putc('\n');
    } else {
        ser_puts("identify: FAILED\n");
    }
}

static int cli_strcmp(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static void cmd_snap(int argc, char **argv) {
    extern int snap_save(const char *name);
    extern int snap_restore(const char *name);
    if (argc < 3) { ser_puts("use: snap save|restore\n"); return; }
    if (cli_strcmp(argv[1], "save") == 0) {
        if (snap_save(argv[2]) == 0) ser_puts("snap saved\n");
        else ser_puts("snap save FAILED\n");
    } else if (cli_strcmp(argv[1], "restore") == 0) {
        if (snap_restore(argv[2]) == 0) ser_puts("snap ok, reboot to use\n");
        else ser_puts("snap restore FAILED\n");
    } else {
        ser_puts("use: snap save|restore\n");
    }
}

static void cmd_guishot(int argc, char **argv) {
    (void)argc; (void)argv;
    gui_shot_net();
}

static void cmd_fbshot(int argc, char **argv) {
    (void)argc; (void)argv;
    fbshot_net();
}

static void cmd_menu(int argc, char **argv) {
    (void)argc; (void)argv;
    extern int bootmenu_run(void);
    bootmenu_run();
}

static void cmd_bulk(int argc, char **argv) {
    if (argc < 2) { ser_puts("Usage: bulk <n>\n"); return; }
    int n = 0;
    for (char *p = argv[1]; *p; p++) n = n * 10 + (*p - '0');
    if (n <= 0 || n > 500) { ser_puts("range 1..500\n"); return; }
    char name[32];
    int ok = 0, fail = 0;
    for (int i = 0; i < n; i++) {
        int k = 0;
        name[k++] = 'f';
        int v = i, d = 100;
        if (v == 0) name[k++] = '0';
        else { while (d > v) d /= 10; while (d) { name[k++] = '0' + v / d; v %= d; d /= 10; } }
        name[k++] = '.'; name[k++] = 't'; name[k++] = 'x'; name[k++] = 't'; name[k++] = 0;
        if (vfs_create(name, 0) == 0) ok++;
        else fail++;
    }
    ser_puts("bulk: ok=");
    ser_dec((u64)ok);
    ser_puts(" fail=");
    ser_dec((u64)fail);
    ser_puts(" total=");
    ser_dec((u64)fat32_fs.count);
    ser_putc('\n');
}

static void cmd_vbeinfo(int argc, char **argv) {
    (void)argc; (void)argv;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
    volatile u8 *info = (volatile u8 *)(unsigned long long)0x6000;
    volatile u8 *res = (volatile u8 *)(unsigned long long)0x6300;
    volatile u8 *mi = (volatile u8 *)(unsigned long long)0x6200;
    ser_puts(" modeinfo x=");
    ser_hex(((u32)mi[19] << 8) | mi[18]);
    ser_puts(" y=");
    ser_hex(((u32)mi[21] << 8) | mi[20]);
    ser_puts(" bpp=");
    ser_hex(mi[25]);
    ser_puts(" model=");
    ser_hex(mi[27]);
    ser_puts(" phys=");
    ser_hex((u64)(((u32)mi[43] << 24) | ((u32)mi[42] << 16) | ((u32)mi[41] << 8) | mi[40]));
    ser_putc('\n');
    ser_puts("vbe sig=");
    for (int i = 0; i < 4; i++) ser_putc((char)info[i]);
    ser_puts(" ver=");
    ser_hex(((u32)info[5] << 8) | info[4]);
    ser_puts(" fb=");
    ser_hex((u64)(((u32)res[3] << 24) | ((u32)res[2] << 16) | ((u32)res[1] << 8) | res[0]));
    ser_puts(" wh=");
    ser_dec((u64)(((u32)res[7] << 24) | ((u32)res[6] << 16) | ((u32)res[5] << 8) | res[4]));
    ser_putc('x');
    ser_dec((u64)(((u32)res[11] << 24) | ((u32)res[10] << 16) | ((u32)res[9] << 8) | res[8]));
    ser_puts(" bpp=");
    ser_dec((u64)(((u32)res[15] << 24) | ((u32)res[14] << 16) | ((u32)res[13] << 8) | res[12]));
    ser_puts(" pitch=");
    ser_dec((u64)(((u32)res[19] << 24) | ((u32)res[18] << 16) | ((u32)res[17] << 8) | res[16]));
    ser_putc('\n');
#pragma GCC diagnostic pop
}

static void cmd_hda(int argc, char **argv) {
    (void)argc; (void)argv;
    extern void hda_diag(void);
    extern void hda_set_off(int v);
    extern int hda_init(void);
    hda_set_off(0);
    ser_puts("hda: init...\n");
    int r = hda_init();
    ser_puts("hda: init="); ser_dec((u64)(u32)(r < 0 ? 999 : r)); ser_putc('\n');
    hda_diag();
}

static u32 cli_hex(const char *s) {
    u32 v = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    while (*s) {
        char ch = *s++;
        u32 d;
        if (ch >= '0' && ch <= '9') d = ch - '0';
        else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
        else break;
        v = (v << 4) | d;
    }
    return v;
}

static void cmd_hdaverb(int argc, char **argv) {
    if (argc < 4) { ser_puts("use: hdaverb nid verb par\n"); return; }
    extern u32 hda_cmd(u32 nid, u32 verb, u32 param);
    u32 r = hda_cmd(cli_hex(argv[1]), cli_hex(argv[2]), cli_hex(argv[3]));
    ser_puts("resp=");
    ser_hex(r);
    ser_putc('\n');
}

static void cmd_hdaconn(int argc, char **argv) {
    if (argc < 2) { ser_puts("Usage: hdaconn <nid>\n"); return; }
    extern void hda_conns(u32 nid);
    hda_conns(cli_hex(argv[1]));
}

static void cmd_hdasetup(int argc, char **argv) {
    (void)argc; (void)argv;
    extern void hda_setup(void);
    hda_setup();
}

static void cmd_hdabeep(int argc, char **argv) {
    (void)argc; (void)argv;
    extern void hda_play(void);
    hda_play();
}

static void cmd_bccount(int argc, char **argv) {
    (void)argc; (void)argv;
    extern u32 bootcount_get(void);
    u32 v = bootcount_get();
    ser_puts("bootcount=");
    if (v == 0xFFFFFFFF) ser_puts("read-fail");
    else ser_dec((u64)v);
    ser_putc('\n');
}

static u32 cli_ip(const char *s) {
    u32 a[4] = {0, 0, 0, 0};
    int ai = 0;
    u32 cur = 0;
    int dig = 0;
    while (*s && ai < 4) {
        if (*s >= '0' && *s <= '9') { cur = cur * 10 + (*s - '0'); dig = 1; }
        else if (*s == '.') { a[ai++] = cur; cur = 0; dig = 0; }
        else break;
        s++;
    }
    if (dig && ai == 3) { a[3] = cur; return (a[0] << 24) | (a[1] << 16) | (a[2] << 8) | a[3]; }
    return 0;
}

static void cmd_partinfo(int argc, char **argv) {
    (void)argc; (void)argv;
    extern int part_init(void);
    if (g_partitions.count == 0) part_init();
    ser_puts("partitions: ");
    ser_dec(g_partitions.count);
    ser_putc('\n');
    for (u32 i = 0; i < g_partitions.count; i++) {
        part_entry_t *e = &g_partitions.entries[i];
        if (!e->valid) continue;
        ser_puts(" [");
        ser_dec(i);
        ser_puts("] type=");
        ser_hex(e->type);
        ser_puts(" lba=");
        ser_dec(e->lba_start);
        ser_puts(" count=");
        ser_dec(e->lba_count);
        ser_puts(" end=");
        ser_dec((u64)e->lba_start + e->lba_count);
        ser_putc('\n');
    }
}

static void cmd_rawwrite(int argc, char **argv) {
    extern int tftp_get(u32 server_ip, const char *filename, u8 *buf, u32 buf_size);
    extern int ata_write_sectors(u32 lba, u32 count, const u8 *buf);
    extern u64 pmm_alloc_n(u64 n);
    extern void pmm_free_n(u64 phys, u64 n);
    extern u32 cli_ip(const char *s);
    if (argc < 4) { ser_puts("usage: rawwrite <lba>=640 <server_ip> <file>\n"); return; }
    u32 lba = 0;
    {
        const char *q = argv[1];
        while (*q >= '0' && *q <= '9') { lba = lba * 10u + (u32)(*q - '0'); q++; }
    }
    if (lba < 640u) { ser_puts("rawwrite: lba must be >= 640 (protected boot/kernel area)\n"); return; }
    u32 sip = cli_ip(argv[2]);
    if (!sip) sip = 0x0A000201u;
    const u32 maxsz = 8u * 1024u * 1024u;
    u64 npg = (maxsz + 4095) / 4096;
    u64 phys = pmm_alloc_n(npg);
    if (!phys) { ser_puts("rawwrite: no memory\n"); return; }
    u8 *stage = (u8 *)(unsigned long long)phys;
    int sz = tftp_get(sip, argv[3], stage, maxsz);
    if (sz <= 0) { ser_puts("rawwrite: tftp failed\n"); pmm_free_n(phys, npg); return; }
    u32 nsec = ((u32)sz + 511u) / 512u;
    ser_puts("rawwrite: writing ");
    ser_dec(sz);
    ser_puts(" bytes to LBA ");
    ser_dec(lba);
    ser_puts("...\n");
    for (u32 i = 0; i < nsec; i++) {
        u8 sec[512];
        u32 base = i * 512u;
        for (u32 j = 0; j < 512u; j++) {
            u32 f = base + j;
            sec[j] = (f < (u32)sz) ? stage[f] : 0;
        }
        if (ata_write_sectors(lba + i, 1, sec) != 0) {
            ser_puts("rawwrite: ata write fail\n");
            pmm_free_n(phys, npg);
            return;
        }
    }
    ser_puts("rawwrite: ok\n");
    pmm_free_n(phys, npg);
}

static void cmd_hddkernel(int argc, char **argv) {
    extern int hddkernel_write(u32 server_ip, const char *filename);
    u32 sip = 0x0A000201u;
    const char *fn = "boot.hbo";
    if (argc >= 2 && argv[1][0]) {
        u32 v = cli_ip(argv[1]);
        if (v) sip = v;
    }
    if (argc >= 3 && argv[2][0]) fn = argv[2];
    if (hddkernel_write(sip, fn) == 0) ser_puts("hddkernel ok\n");
    else ser_puts("hddkernel FAILED\n");
}

static void cmd_installboot(int argc, char **argv) {
    (void)argc; (void)argv;
    extern int install_boot(void);
    if (install_boot() == 0) ser_puts("installboot ok\n");
    else ser_puts("installboot FAILED\n");
}

static void cmd_trtest(int argc, char **argv) {
    (void)argc; (void)argv;
    extern void keyboard_isr(u8 scancode);
    extern char keyboard_getc(void);
    /* synth: AltGr down, g, g up, AltGr up -> expect 0xF0 */
    keyboard_isr(0xE0); keyboard_isr(0x38);
    keyboard_isr(0x22);
    keyboard_isr(0xF0); keyboard_isr(0x22);
    keyboard_isr(0xE0); keyboard_isr(0xF0); keyboard_isr(0x38);
    char got = keyboard_getc();
    ser_puts("tr=");
    ser_hex((u64)(unsigned char)got);
    ser_puts(got == (char)0xF0 ? " PASS\n" : " FAIL\n");
}

/* ---- persistent config (/hilal.cfg key=value) ---- */
static int cfg_get_impl(const char *key, char *out, u32 outsz) {
    extern int vfs_exists(const char *name);
    extern u32 vfs_size(const char *name);
    extern int vfs_read(const char *name, u8 *buf, u32 offset, u32 size);
    if (!vfs_exists("hilal.cfg")) return -1;
    u32 sz = vfs_size("hilal.cfg");
    if (sz == 0 || sz > 2048) return -1;
    static u8 cbuf[2048];
    if (vfs_read("hilal.cfg", cbuf, 0, sz) <= 0) return -1;
    u32 i = 0;
    while (i < sz) {
        u32 ls = i;
        while (i < sz && cbuf[i] != '\n') i++;
        u32 le = i;
        if (i < sz) i++;
        u32 k = ls;
        while (k < le && cbuf[k] != '=' && cbuf[k] != ' ') k++;
        u32 kl = 0;
        while (key[kl] && kl < 32) kl++;
        u32 match = 1;
        if ((u32)(k - ls) != kl) match = 0;
        else {
            for (u32 q = 0; q < kl; q++)
                if (cbuf[ls + q] != (u8)key[q]) { match = 0; break; }
        }
        if (match) {
            u32 v = k;
            if (v < le && cbuf[v] == '=') v++;
            while (v < le && cbuf[v] == ' ') v++;
            u32 n = 0;
            while (v + n < le && n + 1 < outsz) { out[n] = (char)cbuf[v + n]; n++; }
            out[n] = 0;
            return 0;
        }
    }
    return -1;
}
int config_get(const char *key, char *out, u32 outsz) {
    return cfg_get_impl(key, out, outsz);
}

static void cmd_cfg(int argc, char **argv) {
    extern int vfs_exists(const char *name);
    extern int vfs_delete(const char *name);
    extern int vfs_create(const char *name, u8 is_dir);
    extern int vfs_write(const char *name, const u8 *buf, u32 offset, u32 size);
    if (argc < 2) { ser_puts("use: cfg get|set|save\n"); return; }
    if (argv[1][0] == 'g' && argc >= 3) {
        static char val[128];
        if (cfg_get_impl(argv[2], val, sizeof(val)) == 0) { ser_puts(val); ser_putc('\n'); }
        else ser_puts("not set\n");
    } else if (argv[1][0] == 's' && argv[1][1] == 'e' && argc >= 4) {
        static u8 nbuf[2048];
        /* rebuild file preserving other keys */
        extern u32 vfs_size(const char *name);
        extern int vfs_read(const char *name, u8 *buf, u32 offset, u32 size);
        u32 sz = 0;
        if (vfs_exists("hilal.cfg")) {
            sz = vfs_size("hilal.cfg");
            if (sz > 2000) sz = 0;
            else if (sz) vfs_read("hilal.cfg", nbuf, 0, sz);
        }
        /* drop existing line for key */
        u32 w = 0, i = 0, kl = 0;
        while (argv[2][kl]) kl++;
        static u8 tmp[2048];
        while (i < sz) {
            u32 ls = i;
            while (i < sz && nbuf[i] != '\n') i++;
            u32 le = i;
            if (i < sz) i++;
            u32 k = ls;
            while (k < le && nbuf[k] != '=') k++;
            int same = ((u32)(k - ls) == kl);
            if (same) {
                for (u32 q = 0; q < kl; q++)
                    if (nbuf[ls + q] != (u8)argv[2][q]) { same = 0; break; }
            }
            if (!same) {
                for (u32 q = ls; q < i && w < sizeof(tmp) - 1; q++) tmp[w++] = nbuf[q];
            }
        }
        /* append key=value */
        for (u32 q = 0; q < kl && w < sizeof(tmp) - 1; q++) tmp[w++] = (u8)argv[2][q];
        if (w < sizeof(tmp) - 1) tmp[w++] = '=';
        {
            u32 q = 0;
            while (argv[3][q] && w < sizeof(tmp) - 1) { tmp[w++] = (u8)argv[3][q]; q++; }
        }
        if (w < sizeof(tmp) - 1) tmp[w++] = '\n';
        if (vfs_exists("hilal.cfg")) vfs_delete("hilal.cfg");
        if (vfs_create("hilal.cfg", 0) != 0) { ser_puts("create failed\n"); return; }
        if (vfs_write("hilal.cfg", tmp, 0, w) < 0) ser_puts("write failed\n");
        else ser_puts("ok\n");
    } else {
        ser_puts("use: cfg get|set\n");
    }
}

int cli_exec(char *line) {
    char *argv[MAX_ARGS];
    int argc = parse(line, argv);
    if (argc == 0) return 0;
    for (int i = 0; cmd_tbl[i].name; i++) {
        const char *a = argv[0];
        const char *b = cmd_tbl[i].name;
        int match = 1;
        while (*a && *b) { if (*a++ != *b++) { match = 0; break; } }
        if (match && !*a && !*b) {
            cmd_tbl[i].func(argc, argv);
            return 0;
        }
    }
    ser_puts("Unknown command: ");
    ser_puts(argv[0]);
    ser_putc('\n');
    return -1;
}

void cli_run(void) {
#ifdef SIMLOOP
    { extern void frz_mark(u32); extern int wd_hang_arm(unsigned short);
      frz_mark(0xEEu); wd_hang_arm(30);
      for (;;) __asm__ volatile("hlt"); }
#endif
#ifdef RESCUE_BOOT
    {
        extern u32 g_pxe_rescue;
        volatile u16 *vga = (volatile u16 *)(unsigned long long)0xB8000;
        const char *cm = "C g=";
        for (int i = 0; cm[i]; i++) vga[22 * 80 + i] = (u16)(u8)cm[i] | 0x0F00;
        vga[22 * 80 + 4] = (u16)(u8)('0' + (g_pxe_rescue ? 1 : 0)) | 0x0F00;
        if (g_pxe_rescue) {
            g_pxe_rescue = 0;
            extern int install_boot(void);
            extern int hddkernel_local(void);
            int rb = install_boot();
            int rh = hddkernel_local();
            const char *rm = "R b= h=";
            for (int i = 0; rm[i]; i++) vga[21 * 80 + i] = (u16)(u8)rm[i] | 0x0F00;
            vga[21 * 80 + 4] = (u16)(u8)('0' + (rb == 0 ? 0 : 1)) | 0x0F00;
            vga[21 * 80 + 7] = (u16)(u8)('0' + (rh == 0 ? 0 : 1)) | 0x0F00;
            const char *msg = (rb == 0 && rh == 0) ? "RESCUE OK - COLD BOOT" :
                              (rb == 0 ? "RESCUE bOK hFAIL" : "RESCUE bFAIL");
            for (int i = 0; msg[i]; i++) vga[20 * 80 + i] = (u16)(u8)msg[i] | 0x0F00;
            ser_puts(msg);
            ser_puts("\n");
            if (rb == 0 && rh == 0) {
                extern void frz_mark(u32);
                frz_mark(0x52u); /* 'R': rescue installed to HDD, for frzlog */
                ser_puts("[rescue] installed, rebooting\n");
                outb(0xCF9, (u8)(inb(0xCF9) | 0x08u)); /* FULL_RST: power cycle */
                outb(0xCF9, 0x02);
                outb(0xCF9, 0x06);
            }
            for (;;) __asm__ volatile("hlt");
        }
    }
#endif
    { extern void ckpt(int); ckpt(4); }
    { extern void vga_putc(char c); vga_putc('D'); }
    { extern void net_telem(const char *s); net_telem("C0"); }
    { extern void ckpt(int); ckpt(5); }
    { extern void vga_putc(char c); vga_putc('E'); }
    { extern void ser_puts(const char *); ser_puts("K5 "); }
    { extern void usb_hid_start(void); usb_hid_start(); }
    { extern void ckpt(int); ckpt(6); }
    { extern void vga_putc(char c); vga_putc('F'); }
    { extern void ser_puts(const char *); ser_puts("K6 "); }
#ifdef HANGATBOOT
    for (;;) { __asm__ volatile("hlt"); }
#endif
#ifdef DIRECT_NETBOOT
    for (;;) { extern int bootmenu_netboot(void); bootmenu_netboot(); }
#endif
#ifdef AUTOINSTALL
    { extern int autoinstall_run(void);
      if (autoinstall_run() != 0) for (;;) { __asm__ volatile("hlt"); } }
#endif
#if !defined(MINIMAL) && !defined(SKIP_MENU)
    { extern void ser_puts(const char *); ser_puts("K7 "); }
    { extern void ckpt(int); ckpt(7); }
    { extern void vga_putc(char c); vga_putc('G'); }
    {
        /* Fresh boot: straight to network boot (abort: any key -> shell).
         * Chained boot: straight to shell. Menu via 'menu' command. */
        extern u32 g_chain_booted;
        extern int bootmenu_netboot(void);
        extern void net_telem(const char *s);
        net_telem(g_chain_booted ? "GC1" : "GC0");
        if (!g_chain_booted) {
            net_telem("NB0");
            bootmenu_netboot();
            net_telem("NB1");
        }
    }
    // Chained boot: straight to network boot (self-updating dev loop; any key = CLI)
    {
        extern u32 g_chain_booted;
        if (g_chain_booted) {
            extern int bootmenu_netboot(void);
            bootmenu_netboot();
        }
    }
    { extern void ser_puts(const char *); ser_puts("K8 "); }
#endif
#ifdef SKIP_MENU
    ser_puts("[rescue] menu skipped\n");
#endif
    if (!apic_is_enabled()) {
        outb(0x21, 0xF8);
        outb(0xA1, 0xEF);
    }
    /* Timer IRQ live from here (pets flowing): shorten watchdog for fast recovery. */
    { extern int wd_arm_ticks(unsigned short); extern int wd_active(void);
      if (wd_active()) wd_arm_ticks(12); }
    /* USB init only on demand (usbtest cmd): boot-time interrogate can stall on some devices. */
    int ap_ok = 0;
    {
        extern int icmp_ping(u32 ip, u16 id, u16 seq);
        int pr = icmp_ping(0x0A000202, 0x1234, 1);
        if (pr == 0) ap_ok = 1;
    }
    char line[MAX_LINE];
    char *argv[MAX_ARGS];
    (void)argv;

    { extern void fbcon_clear(void); fbcon_clear(); }
    ser_puts("AUTOPING result: ");
    ser_puts(ap_ok ? "OK\n" : "FAIL\n");
    {
        extern int install_boot(void);
        extern int hddkernel_local(void);
        extern int heal_needed(void);
        extern void bootcount_reset(void);
        /* Hold the scheduler lock across HEAL so no yield/preempt can
         * switch away mid-install (the yield wrapper respects it),
         * and mask timer interrupts entirely: HEAL takes ~1s, well
         * within the watchdog window, and the timer restore path has
         * a latent corruption when it lands inside install_boot.
         * Installer-era optimization: if MBR/stage2/kernel on disk
         * already match the running image bit-for-bit (heal_needed
         * is read-only), skip the rewrites entirely. */
        int prev_locked = task_preempt_disable();
        __asm__ volatile("cli");
        if (heal_needed() == 0) {
            ser_puts("HEAL skip (installed)\n");
            { extern void net_telem(const char *s); net_telem("H1"); }
        } else {
            if (install_boot() == 0) ser_puts("HEAL bOK\n");
            else ser_puts("HEAL bFAIL\n");
            if (hddkernel_local() == 0) { ser_puts("HEAL hOK\n"); { extern void net_telem(const char *s); net_telem("H1"); } { extern int install_stamp(void); install_stamp(); } }
            else { ser_puts("HEAL hFAIL\n"); { extern void net_telem(const char *s); net_telem("H0"); } }
            ser_puts("HEAL done\n");
        }
        bootcount_reset();
        __asm__ volatile("sti");
        task_preempt_restore(prev_locked);
        { extern void net_telem(const char *s); net_telem("C4"); }
    }
#ifdef AUTOSHOT
    { extern void gui_shot(void); gui_shot(); for (;;) { __asm__ volatile("hlt"); } }
#endif
#ifdef AUTOGUI
    { extern void gui_start(void); gui_start(); }
#endif
    { extern void bootcount_reset(void); bootcount_reset(); }
    { extern void net_telem(const char *s); net_telem("C5"); }
    { extern void ser_puts(const char *); ser_puts("K9 "); }
    task_preempt_restore(0);
    ensure_homes();
    while (1) {
        ser_puts("hilal> ");
        readline(line, MAX_LINE);
        cli_exec(line);
    }
}

#endif
