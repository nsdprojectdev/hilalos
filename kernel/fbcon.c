#include "hilalos.h"
#include "font.h"

static u8 *fb_base;
static int fb_w, fb_h, fb_pitch;
static int fb_cols, fb_rows;
static int fb_cx, fb_cy;
static int fb_on;
static u32 fb_fg = 0x00FFFFFF;
static u32 fb_bg = 0x001B1B1B;

void fbcon_init(u64 addr, int w, int h, int pitch) {
    if (!addr || w < 80 || h < 160) return;
    fb_base = (u8 *)(unsigned long long)addr;
    fb_w = w;
    fb_h = h;
    fb_pitch = pitch ? pitch : w * 4;
    fb_cols = w / 8;
    fb_rows = h / 16;
    fb_cx = 0;
    fb_cy = 0;
    fb_on = 1;
}

static void fbcon_cell(int cx, int cy, char ch) {
    int idx = font_idx((unsigned char)ch);
    for (int row = 0; row < 16; row++) {
        unsigned char bits = font8x16[idx][row];
        u32 *prow = (u32 *)(fb_base + (cy * 16 + row) * fb_pitch);
        for (int col = 0; col < 8; col++)
            prow[cx * 8 + col] = (bits & (0x80 >> col)) ? fb_fg : fb_bg;
    }
}

static void fbcon_scroll(void) {
    u32 linebytes = (u32)(fb_pitch * 16);
    u8 *dst = fb_base;
    u8 *src = fb_base + linebytes;
    u32 n = (u32)((fb_rows - 1) * linebytes);
    for (u32 i = 0; i < n; i++) dst[i] = src[i];
    u8 *last = fb_base + (fb_rows - 1) * linebytes;
    for (u32 i = 0; i < linebytes; i += 4) *(u32 *)(last + i) = fb_bg;
}

void fbcon_putc(char c) {
    if (!fb_on) return;
    if (c == '\r') { fb_cx = 0; return; }
    if (c == '\n') {
        fb_cx = 0;
        fb_cy++;
        if (fb_cy >= fb_rows) { fb_cy = fb_rows - 1; fbcon_scroll(); }
        return;
    }
    if (c == '\b') {
        if (fb_cx > 0) { fb_cx--; fbcon_cell(fb_cx, fb_cy, ' '); }
        return;
    }
    fbcon_cell(fb_cx, fb_cy, c);
    fb_cx++;
    if (fb_cx >= fb_cols) {
        fb_cx = 0;
        fb_cy++;
        if (fb_cy >= fb_rows) { fb_cy = fb_rows - 1; fbcon_scroll(); }
    }
}

void fbcon_clear(void) {
    int x, y;
    if (!fb_on) return;
    for (y = 0; y < fb_rows; y++)
        for (x = 0; x < fb_cols; x++)
            fbcon_cell(x, y, ' ');
    fb_cx = 0;
    fb_cy = 0;
}
