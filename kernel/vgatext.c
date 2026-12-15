// VGA text-mode console (80x25 @ 0xB8000) — fallback when no framebuffer.
// All kernel text output is mirrored here (see ser_putc hooks).
// Freestanding: direct memory + CRT ports only.
#include "hilalos.h"
#include "io.h"
#include "vgatext.h"

#define VGA_COLS 80
#define VGA_ROWS 25
#define VGA_BASE ((volatile u16 *)0xB8000)

static int vga_row = -1;   /* -1 = not yet synced with BIOS cursor */
static int vga_col = 0;

static void vga_sync_cursor(void) {
    int pos = vga_row * VGA_COLS + vga_col;
    outb(0x3D4, 0x0F);
    outb(0x3D5, (u8)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (u8)((pos >> 8) & 0xFF));
}

static void vga_lazy_init(void) {
    int lo, hi, pos;
    if (vga_row >= 0) return;
    outb(0x3D4, 0x0F);
    lo = inb(0x3D5);
    outb(0x3D4, 0x0E);
    hi = inb(0x3D5);
    pos = (hi << 8) | lo;
    if (pos < 0 || pos >= VGA_COLS * VGA_ROWS) pos = 0;
    vga_row = pos / VGA_COLS;
    vga_col = pos % VGA_COLS;
}

static void vga_scroll(void) {
    int r, c;
    for (r = 0; r < VGA_ROWS - 1; r++)
        for (c = 0; c < VGA_COLS; c++)
            VGA_BASE[r * VGA_COLS + c] = VGA_BASE[(r + 1) * VGA_COLS + c];
    for (c = 0; c < VGA_COLS; c++)
        VGA_BASE[(VGA_ROWS - 1) * VGA_COLS + c] = (u16)0x0700;
    vga_row = VGA_ROWS - 1;
}

/* Minimal CSI subset so full-screen apps (editor) can address the
 * text console: ESC[A/B/C/D moves, ESC[<r>;<c>H position,
 * ESC[2J clear+home, ESC[K clear-to-EOL.  Serial mirror is raw. */
static int vga_csi_state;
static int vga_csi_p1, vga_csi_p2, vga_csi_np;

static void vga_csi_apply(char fin) {
    int p1 = vga_csi_p1 ? vga_csi_p1 : 1;
    switch (fin) {
        case 'A': vga_row -= p1; if (vga_row < 0) vga_row = 0; break;
        case 'B': vga_row += p1; if (vga_row >= VGA_ROWS) vga_row = VGA_ROWS - 1; break;
        case 'C': vga_col += p1; if (vga_col >= VGA_COLS) vga_col = VGA_COLS - 1; break;
        case 'D': vga_col -= p1; if (vga_col < 0) vga_col = 0; break;
        case 'H': case 'f':
            vga_row = (vga_csi_p1 ? vga_csi_p1 : 1) - 1;
            vga_col = (vga_csi_p2 ? vga_csi_p2 : 1) - 1;
            if (vga_row < 0) vga_row = 0;
            if (vga_row >= VGA_ROWS) vga_row = VGA_ROWS - 1;
            if (vga_col < 0) vga_col = 0;
            if (vga_col >= VGA_COLS) vga_col = VGA_COLS - 1;
            break;
        case 'J':
            if (vga_csi_p1 == 0 || vga_csi_p1 == 2) {
                int i;
                for (i = 0; i < VGA_COLS * VGA_ROWS; i++) VGA_BASE[i] = (u16)0x0700;
                vga_row = 0; vga_col = 0;
            }
            break;
        case 'K': {
            int cc;
            for (cc = vga_col; cc < VGA_COLS; cc++)
                VGA_BASE[vga_row * VGA_COLS + cc] = (u16)0x0700;
            break;
        }
        default: break;
    }
}

void vga_putc(char c) {
    vga_lazy_init();
    if (vga_csi_state == 1) {
        vga_csi_state = (c == '[') ? 2 : 0;
        if (vga_csi_state == 2) { vga_csi_p1 = vga_csi_p2 = 0; vga_csi_np = 0; }
        vga_sync_cursor();
        return;
    }
    if (vga_csi_state == 2) {
        if (c >= '0' && c <= '9') {
            if (vga_csi_np == 0) vga_csi_p1 = vga_csi_p1 * 10 + (c - '0');
            else if (vga_csi_np == 1) vga_csi_p2 = vga_csi_p2 * 10 + (c - '0');
        } else if (c == ';') {
            vga_csi_np = 1;
        } else {
            vga_csi_state = 0;
            vga_csi_apply(c);
        }
        vga_sync_cursor();
        return;
    }
    if (c == 0x1B) { vga_csi_state = 1; return; }
    if (c == '\r') {
        vga_col = 0;
    } else if (c == '\n') {
        vga_col = 0;
        vga_row++;
    } else if (c == '\b') {
        if (vga_col > 0) {
            vga_col--;
            VGA_BASE[vga_row * VGA_COLS + vga_col] = (u16)0x0700;
        }
    } else if ((u8)c >= 32) {
        VGA_BASE[vga_row * VGA_COLS + vga_col] = (u16)(0x0700 | (u8)c);
        vga_col++;
        if (vga_col >= VGA_COLS) {
            vga_col = 0;
            vga_row++;
        }
    }
    if (vga_row >= VGA_ROWS) vga_scroll();
    vga_sync_cursor();
}

void vga_puts(const char *s) {
    while (*s) vga_putc(*s++);
}

void vga_clear(void) {
    int i;
    for (i = 0; i < VGA_COLS * VGA_ROWS; i++)
        VGA_BASE[i] = (u16)0x0700;
    vga_row = 0;
    vga_col = 0;
    vga_sync_cursor();
}
