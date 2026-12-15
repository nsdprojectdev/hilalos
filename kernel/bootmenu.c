//=============================================================================
// HilalOS Boot Menu — graphical/text pre-OS boot manager (mini-OS style)
//=============================================================================
// Runs once at CLI startup (bootmenu_run). Framebuffer menu if GOP present,
// serial text menu otherwise (or mirrored on both).
//
// Entries: HilalOS Shell (default) + local *.sys HBO files + Network Boot
// (TFTP) + Diagnostics. No multi-OS support (out of scope by design).
//
// Boot path: HBO validate (magic+checksum) -> copy via position-independent
// stub on a pmm page -> jump to new kernel entry with BIT in RDI.
//=============================================================================

#include "hilalos.h"
#include "arch.h"
#include "io.h"
#include "task.h"
#include "keyboard.h"
#include "font.h"
#include "pmm.h"
#include "cli.h"
#include "bootmenu.h"

#ifndef MINIMAL
#include "net.h"
#include "vfs.h"
#include "resource.h"
#include "nic.h"
#define BM_TIMEOUT_TICKS 500
#define BM_MAX_ENTRIES 12
#define BM_STAGE_PAGES 256
#define BM_MAX_IMAGE (1024 * 1024)
#define BM_TFTP_SERVER 0xC0A80102u /* 192.168.1.2 default PXE server; set per your LAN */
#define BM_TFTP_FILE "boot.hbo"
#define BM_ROW_H 32

typedef enum { BM_SHELL, BM_LOCAL, BM_NET, BM_DIAG } bm_type_t;

typedef struct {
    char label[64];
    bm_type_t type;
    char arg[64];
} bm_entry_t;

static bm_entry_t bm_entries[BM_MAX_ENTRIES];
static int bm_count;
static int bm_sel;
static int bm_has_fb;
static int bm_fb_w, bm_fb_h, bm_fb_pitch;
static u32 *bm_fb;

/*---------------- framebuffer text ----------------*/

static void bm_px(int x, int y, u32 c) {
    if (x >= 0 && x < bm_fb_w && y >= 0 && y < bm_fb_h)
        bm_fb[y * (bm_fb_pitch / 4) + x] = c;
}

static void bm_fill(int x, int y, int w, int h, u32 c) {
    if (w <= 0 || h <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x >= bm_fb_w || y >= bm_fb_h) return;
    if (x + w > bm_fb_w) w = bm_fb_w - x;
    if (y + h > bm_fb_h) h = bm_fb_h - y;
    int stride = bm_fb_pitch / 4;
    u32 *rowp = bm_fb + y * stride + x;
    for (int r = 0; r < h; r++) {
        u32 *p = rowp;
        for (int i = 0; i < w; i++) *p++ = c;
        rowp += stride;
    }
}

static void bm_char(int x, int y, unsigned char c, u32 fg, u32 bg) {
    int idx = font_idx(c);
    for (int row = 0; row < 16; row++) {
        unsigned char bits = font8x16[idx][row];
        for (int col = 0; col < 8; col++)
            bm_px(x + col, y + row, (bits & (0x80 >> col)) ? fg : bg);
    }
}

static void bm_str(int x, int y, const char *s, u32 fg, u32 bg) {
    while (*s) {
        if (*s == '\n') break;
        bm_char(x, y, (unsigned char)*s, fg, bg);
        x += 10;
        s++;
    }
}

static void bm_str_center(int y, const char *s, u32 fg, u32 bg) {
    int len = 0;
    while (s[len]) len++;
    bm_str((bm_fb_w - len * 10) / 2, y, s, fg, bg);
}

static void bm_u32(int x, int y, u32 v, u32 fg, u32 bg) {
    char tmp[12];
    int len = 0;
    if (v == 0) tmp[len++] = '0';
    else {
        char rev[12];
        int r = 0;
        while (v > 0 && r < 11) { rev[r++] = '0' + v % 10; v /= 10; }
        while (r > 0) tmp[len++] = rev[--r];
    }
    tmp[len] = 0;
    bm_str(x, y, tmp, fg, bg);
}

/*---------------- entry list ----------------*/

static void bm_add(const char *label, bm_type_t type, const char *arg) {
    if (bm_count >= BM_MAX_ENTRIES) return;
    bm_entry_t *e = &bm_entries[bm_count++];
    int i = 0;
    while (label[i] && i < 63) { e->label[i] = label[i]; i++; }
    e->label[i] = 0;
    e->type = type;
    i = 0;
    if (arg) while (arg[i] && i < 63) { e->arg[i] = arg[i]; i++; }
    e->arg[i] = 0;
}

static void bm_build_list(void) {
    bm_count = 0;
    bm_add("HilalOS Shell", BM_SHELL, 0);
    /* Multi-OS (.sys image) boot entries disabled until approved. */
    bm_add("Network Boot (TFTP)", BM_NET, 0);
    bm_add("Diagnostics", BM_DIAG, 0);
    extern u32 g_chain_booted;
    bm_sel = g_chain_booted ? 0 : 1; // chained via TFTP -> Shell; fresh -> NetBoot
}

/*---------------- rendering ----------------*/

#define BM_BG   0x00102040
#define BM_HL   0x00336699
#define BM_FG   0x00CCCCCC
#define BM_WHITE 0x00FFFFFF

static void bm_draw(int timeout_sec) {
    if (bm_has_fb) {
        bm_fill(0, 0, bm_fb_w, bm_fb_h, BM_BG);
        bm_str_center(80, "HILAL BOOT MANAGER", BM_WHITE, BM_BG);
        bm_str_center(104, "v0.1", BM_FG, BM_BG);
        int y0 = 180;
        for (int i = 0; i < bm_count; i++) {
            int y = y0 + i * BM_ROW_H;
            char row[72];
            int k = 0;
            row[k++] = '0' + i + 1;
            row[k++] = '.';
            row[k++] = ' ';
            int j = 0;
            while (bm_entries[i].label[j] && k < 70) row[k++] = bm_entries[i].label[j++];
            row[k] = 0;
            if (i == bm_sel) {
                bm_fill(220, y - 4, bm_fb_w - 440, BM_ROW_H, BM_HL);
                bm_str(240, y, row, BM_WHITE, BM_HL);
            } else {
                bm_str(240, y, row, BM_FG, BM_BG);
            }
        }
        int fy = bm_fb_h - 80;
        bm_str_center(fy, "[1-9] boot  [j/k] move  [Enter] default  [q] shell",
                      BM_FG, BM_BG);
        if (timeout_sec >= 0) {
            char t[48];
            const char *pre = "Auto-boot in ";
            int k = 0, j = 0;
            while (pre[j]) t[k++] = pre[j++];
            t[k++] = '0' + timeout_sec;
            t[k++] = 's';
            t[k++] = 0;
            bm_str_center(fy + 24, t, BM_FG, BM_BG);
        }
    }
    /* serial mirror */
    ser_puts("\n--- HILAL BOOT MANAGER ---\n");
    for (int i = 0; i < bm_count; i++) {
        ser_putc(i == bm_sel ? '>' : ' ');
        ser_putc(' ');
        ser_dec(i + 1);
        ser_puts(". ");
        ser_puts(bm_entries[i].label);
        ser_putc('\n');
    }
    if (timeout_sec >= 0) {
        ser_puts("Auto-boot in ");
        ser_dec(timeout_sec);
        ser_puts("s (any key stops timer)\n");
    }
}

/*---------------- HBO chain loader ----------------*/

extern u8 hbo_stub[];
extern u8 hbo_stub_end[];
extern u64 hbo_p_src, hbo_p_dst, hbo_p_len, hbo_p_bss;
extern u64 hbo_p_stack, hbo_p_bit, hbo_p_entry;

static u32 hbo_u32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static int hbo_valid(const u8 *img, u32 len, u32 *ksize_out, u32 *bss_out,
                     u32 *entry_out) {
    if (len < 36) return -1;
    if (img[0] != 'H' || img[1] != 'B' || img[2] != 'O' || img[3] != 1)
        return -1;
    if (img[4] != 1) return -1; /* version */
    u32 entry_off = hbo_u32(img + 12);
    u32 ksize = hbo_u32(img + 16);
    u32 bss = hbo_u32(img + 20);
    u32 cks = hbo_u32(img + 24);
    if (ksize == 0 || ksize > 2 * 1024 * 1024) return -1;
    if (bss > 2 * 1024 * 1024) return -1;
    if (36 + ksize > len) return -1;
    u32 calc = 0;
    for (u32 i = 0; i + 4 <= ksize; i += 4)
        calc ^= hbo_u32(img + 36 + i);
    if (calc != cks) return -1;
    *ksize_out = ksize;
    *bss_out = bss;
    *entry_out = 0x100000u + entry_off;
    return 0;
}

static void hbo_boot(const u8 *img, u32 len) {
    u32 ksize, bss, entry;
    if (hbo_valid(img, len, &ksize, &bss, &entry) != 0) {
        ser_puts("[boot] bad HBO image\n");
        return;
    }
    u64 stub_page = pmm_alloc();
    u64 stack_page = pmm_alloc();
    if (!stub_page || !stack_page) {
        ser_puts("[boot] out of memory\n");
        return;
    }
    u64 stubsz = (u64)(hbo_stub_end - hbo_stub);
    u8 *dst = (u8 *)(unsigned long long)stub_page;
    for (u64 i = 0; i < stubsz; i++) dst[i] = hbo_stub[i];
#define PP(n) (*(u64 *)(unsigned long long)(stub_page + ((u64)&hbo_p_##n - (u64)hbo_stub)))
    PP(src) = (u64)(unsigned long long)(img + 36);
    PP(dst) = 0x100000u;
    PP(len) = ksize;
    PP(bss) = bss;
    PP(stack) = stack_page + 4096 - 16;
    PP(bit) = (u64)(unsigned long long)g_bit;
    PP(entry) = entry;
#undef PP
    ser_puts("[boot] bit=");
    ser_hex((u64)(unsigned long long)g_bit);
    if (g_bit) { ser_puts(" magic="); ser_hex(*(volatile u32 *)(unsigned long long)g_bit); }
    ser_puts("\n[boot] jumping to 0x");
    ser_hex(entry);
    ser_putc('\n');
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
    *(volatile u32 *)(unsigned long long)0x510 = 0x48424F42; // chained-boot magic
#pragma GCC diagnostic pop
    arch_cli();
    ((void (*)(void))(unsigned long long)stub_page)();
    for (;;) { arch_hlt(); }
}

/*---------------- actions ----------------*/

static void bm_action_diag(void) {
    ser_puts("\n--- Diagnostics ---\n");
    ser_puts("OS: HilalOS v0.1 x86_64\n");
    ser_puts("RAM total: ");
    ser_dec(resource_mem_total() / (1024 * 1024));
    ser_puts(" MB  free: ");
    ser_dec(resource_mem_free() / (1024 * 1024));
    ser_puts(" MB\n");
    ser_puts("Disk devices: ");
    ser_dec(resource_disk_count());
    ser_putc('\n');
    if (nic_count() > 0) {
        u32 tx = 0, rx = 0;
        nic_stats(0, &tx, &rx);
        ser_puts("NIC0 TX: ");
        ser_dec(tx);
        ser_puts(" RX: ");
        ser_dec(rx);
        ser_putc('\n');
    } else {
        ser_puts("NIC: none\n");
    }
    if (bm_has_fb) {
        int y = bm_fb_h / 2 - 60;
        bm_fill(200, y - 30, bm_fb_w - 400, 200, 0x00112233);
        bm_str_center(y, "-- Diagnostics --", BM_WHITE, 0x00112233);
        bm_str(260, y + 30, "OS: HilalOS v0.1 x86_64", BM_FG, 0x00112233);
        bm_str(260, y + 52, "RAM free: ", BM_FG, 0x00112233);
        bm_u32(360, y + 52, (u32)(resource_mem_free() / (1024 * 1024)),
               BM_FG, 0x00112233);
        bm_str(420, y + 52, "MB", BM_FG, 0x00112233);
        bm_str(260, y + 74, "See serial for full report.", BM_FG, 0x00112233);
        bm_str(260, y + 96, "Press any key...", BM_FG, 0x00112233);
    } else {
        ser_puts("Press any key...\n");
    }
    /* wait for a key */
    while (!keyboard_hasc()) {
        if (inb(0x3F8 + 5) & 1) break;
        task_yield();
    }
    if (keyboard_hasc()) keyboard_getc();
    else inb(0x3F8);
}

static u8 *bm_stage_alloc(void) {
    u64 base = pmm_alloc_n(BM_STAGE_PAGES);
    if (!base) {
        ser_puts("[boot] stage alloc failed\n");
        return 0;
    }
    return (u8 *)(unsigned long long)base;
}

static void bm_action_local(const char *name) {
    ser_puts("[boot] loading ");
    ser_puts(name);
    ser_putc('\n');
    u8 *stage = bm_stage_alloc();
    if (!stage) return;
    /* find size: read directory via vfs_size */
    extern u32 vfs_size(const char *name);
    u32 sz = vfs_size(name);
    if (sz == 0 || sz > BM_MAX_IMAGE) {
        ser_puts("[boot] bad size\n");
        return;
    }
    extern int vfs_read(const char *name, u8 *buf, u32 offset, u32 size);
    if (vfs_read(name, stage, 0, sz) <= 0) {
        ser_puts("[boot] read failed\n");
        return;
    }
    hbo_boot(stage, sz);
    ser_puts("[boot] bad image\n");
}

static void bm_action_net(void) {
    ser_puts("[PXE] boot from 192.168.1.2:" BM_TFTP_FILE "\n");
    if (nic_count() == 0) {
        ser_puts("[boot] no NIC\n");
        return;
    }
    u8 *stage = bm_stage_alloc();
    if (!stage) return;
    int sz = tftp_get(BM_TFTP_SERVER, BM_TFTP_FILE, stage, BM_MAX_IMAGE);
    if (sz <= 0) {
        ser_puts("[boot] TFTP failed\n");
        return;
    }
    hbo_boot(stage, (u32)sz);
    ser_puts("[boot] bad image\n");
}

/* Remote-triggerable network boot (CLI 'netboot'). Returns 0 ok (never returns), -1 fail. */
/* Remote-triggerable network boot (CLI 'netboot').
 * PXE-style: keeps retrying until success or user aborts. */
#define NETBOOT_MAX 5

int bootmenu_netboot(void) {
    { extern void ckpt(int); ckpt(8); }
    { extern void vga_putc(char c); vga_putc('H'); }
    { extern void net_telem(const char *s); net_telem("NB2"); }

    if (nic_count() == 0) {
        ser_puts("[boot] no NIC\n");
        return -1;
    }

    { extern u32 hdd_netboot_count_get(void); extern void hdd_netboot_count_set(u32);
      u32 nb = hdd_netboot_count_get();
      if (nb >= NETBOOT_MAX) {
          ser_puts("[PXE] chainload limit reached (");
          ser_dec(NETBOOT_MAX);
          ser_puts("), dropping to CLI\n");
          { extern void net_telem(const char *s); net_telem("NLIM"); }
          return 0;
      }
      hdd_netboot_count_set(nb + 1);
    }

    u8 *stage = bm_stage_alloc();
    if (!stage) {
        { extern void net_telem(const char *s); net_telem("BMF"); }
        return -1;
    }

    ser_puts("[PXE] continuous network boot mode\n");
    ser_puts("[PXE] target 192.168.1.2:" BM_TFTP_FILE "  (any key = abort)\n");
    { extern u64 isr_get_tick(void);
      extern int keyboard_hasc(void); extern char keyboard_getc(void);
      ser_puts("[PXE] netboot in 3s (any key = CLI)...");
      u64 t0 = isr_get_tick();
      while (isr_get_tick() - t0 < 300) {
          if (keyboard_hasc()) { (void)keyboard_getc(); ser_puts("\n[PXE] cancelled by keyboard\n"); return -1; }
          if (inb(0x3F8 + 5) & 1) {
              char c = (char)inb(0x3F8);
              if (c == 'q' || c == 0x1B || c == ' ') { ser_puts("\n[PXE] cancelled by user\n"); return -1; }
          }
          task_yield();
      }
      ser_puts(" go\n");
    }


    { extern void ckpt(int); ckpt(9); }    int attempt = 0;
    for (;;) {
        { extern int keyboard_hasc(void); extern char keyboard_getc(void);
          if (keyboard_hasc()) { (void)keyboard_getc(); ser_puts("[PXE] aborted by keyboard\n"); return -1; } }
        attempt++;
        if (attempt > 4) { ser_puts("[PXE] retry limit, dropping to CLI\n"); return -1; }
        ser_puts("[PXE] attempt ");
        ser_dec(attempt);
        ser_puts("...\n");

        { extern void net_telem(const char *s); net_telem("BMA"); }


    { extern void ckpt(int); ckpt(10); }        int sz = tftp_get(BM_TFTP_SERVER, BM_TFTP_FILE, stage, BM_MAX_IMAGE);

        if (sz > 0) {
            ser_puts("[PXE] got image, size=");
            ser_dec(sz);
            ser_puts("\n");
            hbo_boot(stage, (u32)sz);
            /* hbo_boot never returns on success */
            ser_puts("[boot] image rejected\n");
            /* fall through and retry */
        } else {
            ser_puts("[PXE] TFTP failed, retrying...\n");
            { extern int nic_init(void); nic_init(); }
        }

        /* Kisa bekleme + klavye kontrolu (abort) */
        for (int i = 0; i < 30; i++) {          // ~3 saniye (task_yield ile)
            /* serial'dan da abort */
            if (inb(0x3F8 + 5) & 1) {
                char c = (char)inb(0x3F8);
                if (c == 'q' || c == 0x1B || c == ' ') {
                    ser_puts("[PXE] aborted by user\n");
                    return -1;
                }
            }
            task_yield();
        }
    }
}

/*---------------- main ----------------*/

extern u64 isr_get_tick(void);

/* CMOS RTC seconds (0-59). Works with all IRQs masked; 1s resolution. */
static int rtc_sec(void) {
    int t;
    for (t = 0; t < 100000; t++) {
        outb(0x70, 0x0A);
        if (!(inb(0x71) & 0x80)) break;
    }
    outb(0x70, 0x00);
    u8 s = inb(0x71);
    outb(0x70, 0x0B);
    if (!(inb(0x71) & 0x04))
        s = (u8)(((s >> 4) * 10) + (s & 0x0F));
    return (int)(s % 60);
}

/* PIT ch0 polled countdown: IRQ/RTC independent. PIT runs at 1193182 Hz
   (programmed by pic_init). Returns 1 when `secs` seconds have elapsed
   since first call (call once per menu loop iteration). */
static int pit_timeout(int secs) {
    static u32 acc;
    static u16 prev;
    static int started;
    u16 cur;
    outb(0x43, 0x00);
    cur = inb(0x40);
    cur |= (u16)inb(0x40) << 8;
    if (!started) {
        started = 1;
        prev = cur;
        acc = 0;
        return 0;
    }
    acc += (u32)((u16)(prev - cur));
    prev = cur;
    return acc >= (u32)secs * 1193182u;
}

int bootmenu_run(void) {
    bm_has_fb = (g_bit && g_bit->fb.addr) ? 1 : 0;
    if (bm_has_fb) {
        bm_fb = (u32 *)(unsigned long long)g_bit->fb.addr;
        bm_fb_w = (int)g_bit->fb.width;
        bm_fb_h = (int)g_bit->fb.height;
        bm_fb_pitch = (int)g_bit->fb.pitch;
        if (bm_fb_pitch == 0) bm_fb_pitch = bm_fb_w * 4;
    }
    bm_build_list();
    for (int i = 0; i < 8 && (inb(0x64) & 1); i++) (void)inb(0x60);

    int timer_on = 1;
    int last_sec = -1;
    int rtc_start = rtc_sec();
    (void)pit_timeout(5);
    bm_draw(5);

    for (;;) {
        int have_key = 0;
        char c = 0;
        if (inb(0x3F8 + 5) & 1) {
            c = (char)inb(0x3F8);
            have_key = 1;
        }
        if (have_key) {
            if (c >= '1' && c <= '9') {
                int idx = c - '1';
                if (idx < bm_count) {
                    bm_sel = idx;
                    break;
                }
                timer_on = 0;
            } else if (c == '\n' || c == '\r') {
                break;
            } else if (c == 'j' || c == 's') {
                timer_on = 0;
                bm_sel = (bm_sel + 1) % bm_count;
                bm_draw(-1);
            } else if (c == 'k' || c == 'w') {
                timer_on = 0;
                bm_sel = (bm_sel + bm_count - 1) % bm_count;
                bm_draw(-1);
            } else if (c == 'q' || c == 0x1B) {
                return 0;
            }
            /* unknown/phantom keys: ignored, timer keeps running */
        }
        int left = 5;
        if (timer_on) {
            int now = rtc_sec();
            int el = now - rtc_start;
            if (el < 0) el += 60;
            left = 5 - el;
            if (left <= 0 || pit_timeout(5)) break; // timeout -> run selected entry
            if (left != last_sec) { last_sec = left; bm_draw(left); }
        }

        task_yield();
    }

    /* run selected */
    bm_entry_t *e = &bm_entries[bm_sel];
    if (e->type == BM_SHELL) return 0;
    if (e->type == BM_DIAG) {
        bm_action_diag();
        return bootmenu_run();
    }
    if (e->type == BM_LOCAL) bm_action_local(e->arg);
    else if (e->type == BM_NET) bm_action_net();
    return bootmenu_run();
}

#else /* MINIMAL */

int bootmenu_run(void) {
    return 0;
}

#endif
