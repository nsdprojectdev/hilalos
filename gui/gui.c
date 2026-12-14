#include "gui.h"
#include "font.h"
#include "pmm.h"
#include "task.h"
#include "mouse.h"
#include "keyboard.h"
#include "vfs.h"
#include "net.h"
#include "resource.h"

extern bit_table *g_bit;

static gui_win_t g_wins[GUI_MAX_WINDOWS];
static int g_win_count;
static int g_fb_w, g_fb_h, g_fb_pitch;
static u32 *g_fb;

static void put_pixel(int x, int y, u32 c) {
    if (x >= 0 && x < g_fb_w && y >= 0 && y < g_fb_h)
        g_fb[y * (g_fb_pitch / 4) + x] = c;
}

static void fill_rect(int x, int y, int w, int h, u32 c) {
    if (w <= 0 || h <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x >= g_fb_w || y >= g_fb_h) return;
    if (x + w > g_fb_w) w = g_fb_w - x;
    if (y + h > g_fb_h) h = g_fb_h - y;
    int stride = g_fb_pitch / 4;
    u32 *rowp = g_fb + y * stride + x;
    for (int r = 0; r < h; r++) {
        u32 *p = rowp;
        for (int i = 0; i < w; i++) *p++ = c;
        rowp += stride;
    }
}

static void putchar(int x, int y, unsigned char c, u32 fg, u32 bg) {
    int idx = font_idx(c);
    for (int row = 0; row < 16; row++) {
        unsigned char bits = font8x16[idx][row];
        for (int col = 0; col < 8; col++)
            put_pixel(x + col, y + row, (bits & (0x80 >> col)) ? fg : bg);
    }
}

static void draw_str(int x, int y, const char *s, u32 fg, u32 bg) {
    while (*s) {
        if (*s == '\n') break;
        putchar(x, y, (unsigned char)*s, fg, bg);
        x += 10;
        s++;
    }
}

static int win_create(int x, int y, int w, int h, const char *title, u32 bg) {
    if (g_win_count >= GUI_MAX_WINDOWS) return -1;
    gui_win_t *win = &g_wins[g_win_count];
    win->x = x; win->y = y;
    win->w = w; win->h = h;
    win->title_h = GUI_TITLE_H;
    win->visible = 1;
    win->focused = 0;
    win->bg_color = bg;
    win->has_close = 1;
    win->moving = 0;
    int len = 0;
    while (title[len] && len < 63) { win->title[len] = title[len]; len++; }
    win->title[len] = 0;
    win->close_x = x + w - GUI_CLOSE_SIZE - 4;
    win->close_y = y + 4;
    win->min_x = x;
    win->min_y = y + win->title_h;
        for (int i = 0; i < 256; i++) win->text_buf[i] = 0;
    win->text_len = 0;
    return g_win_count++;
}


static int str_eq(const char *a, const char *b) {
    while (*a && *b) { if (*a++ != *b++) return 0; }
    return !*a && !*b;
}

static void draw_u32(int x, int y, u32 v, u32 fg, u32 bg) {
    char tmp[12];
    int len = 0;
    if (v == 0) { tmp[len++] = '0'; }
    else {
        char rev[12];
        int rlen = 0;
        while (v > 0 && rlen < 11) { rev[rlen++] = '0' + (v % 10); v /= 10; }
        while (rlen > 0) tmp[len++] = rev[--rlen];
    }
    tmp[len] = 0;
    draw_str(x, y, tmp, fg, bg);
}

/* ---- Explorer: selection, context menu, clipboard, rename ---- */
#define FM_ROW_H 18
#define MENU_W 120
#define MENU_H 22

static vfs_entry_t fm_entries[16];
static int fm_count = 0;
static int fm_cache_valid = 0;
static int g_fm_sel = -1;
static char g_fm_msg[64];
static int g_menu_open = 0;
static int g_menu_x, g_menu_y, g_menu_rx, g_menu_ry;
static int g_menu_is_file = 0;
static char g_clip[64];
static int g_clip_set = 0;
static int g_rename_mode = 0;
static char g_rename_buf[64];
static int g_rename_len = 0;
static char g_rename_old[64];
static u8 fm_paste_buf[8192];
static int g_dirty = 1;
static u64 g_last_draw_tick = 0;
extern u64 isr_get_tick(void);

static const char *fm_items[] = {"Delete", "Rename", "Copy", "Paste"};
#define FM_NITEMS 4
static const char *fm_paste_items[] = {"Paste"};

static void fm_set_msg(const char *s) {
    int i = 0;
    while (s[i] && i < 63) { g_fm_msg[i] = s[i]; i++; }
    g_fm_msg[i] = 0;
}

static gui_win_t *fm_win(void) {
    for (int i = 0; i < g_win_count; i++)
        if (g_wins[i].visible && str_eq(g_wins[i].title, "File Manager"))
            return &g_wins[i];
    return 0;
}

static int fm_row_at(gui_win_t *win, int mx, int my) {
    int ty = win->y + win->title_h + 8;
    int r = (my - ty) / FM_ROW_H;
    if (r < 0 || r >= fm_count) return -1;
    if (mx < win->x + 8 || mx >= win->x + win->w - 8) return -1;
    return r;
}

static void menu_draw(void) {
    if (!g_menu_open) return;
    int n = g_menu_is_file ? FM_NITEMS : 1;
    int mh = n * MENU_H;
    int mx = g_menu_x, my = g_menu_y;
    if (mx + MENU_W > g_fb_w) mx = g_fb_w - MENU_W;
    if (my + mh > g_fb_h) my = g_fb_h - mh;
    if (mx < 0) mx = 0;
    if (my < 0) my = 0;
    g_menu_rx = mx;
    g_menu_ry = my;
    fill_rect(mx, my, MENU_W, mh, 0x00222222);
    for (int x = mx; x < mx + MENU_W; x++) {
        put_pixel(x, my, 0x00888888);
        put_pixel(x, my + mh - 1, 0x00888888);
    }
    for (int y = my; y < my + mh; y++) {
        put_pixel(mx, y, 0x00888888);
        put_pixel(mx + MENU_W - 1, y, 0x00888888);
    }
    for (int i = 0; i < n; i++) {
        const char *it = g_menu_is_file ? fm_items[i] : fm_paste_items[i];
        int dim = (i == 3 && g_menu_is_file && !g_clip_set) ||
                  (!g_menu_is_file && !g_clip_set);
        draw_str(mx + 8, my + i * MENU_H + 3, it,
                 dim ? 0x00666666 : 0x00FFFFFF, 0x00222222);
    }
}

static int menu_hit(int mx, int my) {
    if (!g_menu_open) return -1;
    int n = g_menu_is_file ? FM_NITEMS : 1;
    if (mx < g_menu_rx || mx >= g_menu_rx + MENU_W) return -1;
    int r = (my - g_menu_ry) / MENU_H;
    if (r < 0 || r >= n) return -1;
    return r;
}

static void fm_do_delete(void) {
    if (g_fm_sel < 0 || g_fm_sel >= fm_count) return;
    if (vfs_delete(fm_entries[g_fm_sel].name) == 0) fm_set_msg("Deleted");
    else fm_set_msg("Delete failed");
    g_fm_sel = -1;
    fm_cache_valid = 0;
}

static void fm_do_rename_start(void) {
    if (g_fm_sel < 0 || g_fm_sel >= fm_count) return;
    int i = 0;
    while (fm_entries[g_fm_sel].name[i] && i < 63) {
        g_rename_old[i] = fm_entries[g_fm_sel].name[i];
        g_rename_buf[i] = fm_entries[g_fm_sel].name[i];
        i++;
    }
    g_rename_old[i] = 0;
    g_rename_buf[i] = 0;
    g_rename_len = i;
    g_rename_mode = 1;
    fm_set_msg("Rename: type + Enter");
}

static void fm_do_copy(void) {
    if (g_fm_sel < 0 || g_fm_sel >= fm_count) return;
    int i = 0;
    while (fm_entries[g_fm_sel].name[i] && i < 63) {
        g_clip[i] = fm_entries[g_fm_sel].name[i];
        i++;
    }
    g_clip[i] = 0;
    g_clip_set = 1;
    fm_set_msg("Copied to clipboard");
}

static void fm_do_paste(void) {
    if (!g_clip_set) { fm_set_msg("Clipboard empty"); return; }
    u32 sz = vfs_size(g_clip);
    if (sz > sizeof(fm_paste_buf)) { fm_set_msg("File too big"); return; }
    char dst[64];
    int i = 0;
    while (g_clip[i] && i < 56) { dst[i] = g_clip[i]; i++; }
    dst[i++] = '_'; dst[i++] = 'c'; dst[i++] = 'o';
    dst[i++] = 'p'; dst[i++] = 'y'; dst[i] = 0;
    if (sz > 0 && vfs_read(g_clip, fm_paste_buf, 0, sz) <= 0) {
        fm_set_msg("Read failed");
        return;
    }
    if (!vfs_exists(dst) && vfs_create(dst, 0) != 0) {
        fm_set_msg("Create failed");
        return;
    }
    if (sz > 0 && vfs_write(dst, fm_paste_buf, 0, sz) < 0) {
        fm_set_msg("Write failed");
        return;
    }
    fm_set_msg("Pasted");
    fm_cache_valid = 0;
}

static void fm_menu_action(int idx) {
    if (g_menu_is_file) {
        if (idx == 0) fm_do_delete();
        else if (idx == 1) fm_do_rename_start();
        else if (idx == 2) fm_do_copy();
        else if (idx == 3) fm_do_paste();
    } else if (idx == 0) {
        fm_do_paste();
    }
    g_menu_open = 0;
    g_dirty = 1;
}

/* File Manager content: VFS listing in client area */
static void win_draw_files(gui_win_t *win) {
    if (!fm_cache_valid) {
        fm_count = vfs_list(fm_entries, 16);
        fm_cache_valid = 1;
    }
    int n = fm_count;
    if (g_fm_sel >= n) g_fm_sel = -1;
    int tx = win->x + 8;
    int ty = win->y + win->title_h + 8;
    int max_rows = (win->h - win->title_h - 34) / 18;
    if (max_rows > n) max_rows = n;
    if (max_rows > 16) max_rows = 16;
    int max_name = (win->w - 90) / 10;
    if (max_name < 4) max_name = 4;
    if (max_name > 40) max_name = 40;
    for (int i = 0; i < max_rows; i++) {
        int y = ty + i * FM_ROW_H;
        if (y + 16 > win->y + win->h - 24) break;
        u32 rowbg = (i == g_fm_sel) ? 0x00446688 : win->bg_color;
        if (i == g_fm_sel)
            fill_rect(win->x + 4, y - 1, win->w - 8, FM_ROW_H, rowbg);
        if (fm_entries[i].type == VFS_DIR)
            draw_str(tx, y, "[D]", 0x00FFCC66, rowbg);
        else
            draw_str(tx, y, "   ", 0x00FFFFFF, rowbg);
        /* name (truncated) */
        char nm[44];
        int k = 0;
        while (fm_entries[i].name[k] && k < max_name) { nm[k] = fm_entries[i].name[k]; k++; }
        nm[k] = 0;
        draw_str(tx + 34, y, nm, 0x00FFFFFF, rowbg);
        /* size */
        if (fm_entries[i].type != VFS_DIR)
            draw_u32(tx + 34 + max_name * 10 + 8, y, fm_entries[i].size,
                     0x0099CCFF, rowbg);
    }
    if (n <= 0)
        draw_str(tx, ty, "(empty)", 0x00888888, win->bg_color);
    /* status / rename line at bottom */
    {
        int sy = win->y + win->h - 20;
        if (g_rename_mode) {
            draw_str(tx, sy, "Rename: ", 0x00FFFF66, win->bg_color);
            draw_str(tx + 80, sy, g_rename_buf, 0x00FFFFFF, win->bg_color);
            int cx = tx + 80;
            for (int i = 0; g_rename_buf[i]; i++) cx += 10;
            draw_str(cx, sy, "_", 0x00FFFFFF, win->bg_color);
        } else if (g_fm_msg[0]) {
            draw_str(tx, sy, g_fm_msg, 0x0099FF99, win->bg_color);
        }
    }
}


static void draw_hex8(int x, int y, u8 v, u32 fg, u32 bg) {
    char tmp[3];
    u8 hi = (v >> 4) & 0xF, lo = v & 0xF;
    tmp[0] = hi < 10 ? '0' + hi : 'a' + hi - 10;
    tmp[1] = lo < 10 ? '0' + lo : 'a' + lo - 10;
    tmp[2] = 0;
    draw_str(x, y, tmp, fg, bg);
}

/* Settings content: system information lines */
static void win_draw_settings(gui_win_t *win) {
    int tx = win->x + 8;
    int ty = win->y + win->title_h + 8;
    u32 fg = 0x00FFFFFF, bg = win->bg_color;
    int row = 0;
#define SROW(s) do { draw_str(tx, ty + row * 18, s, fg, bg); row++; } while (0)
    SROW("OS: HilalOS v0.1");
    SROW("Arch: x86_64");
    draw_str(tx, ty + row * 18, "RAM free: ", fg, bg);
    draw_u32(tx + 110, ty + row * 18,
             (u32)(resource_mem_free() / (1024 * 1024)), fg, bg);
    draw_str(tx + 160, ty + row * 18, "MB", fg, bg);
    row++;
    {
        u32 ip = net_ip();
        u8 mac[6];
        char ipb[20];
        int p = 0;
        for (int o = 3; o >= 0; o--) {
            u32 v = (ip >> (o * 8)) & 0xFF;
            if (v >= 100) ipb[p++] = '0' + v / 100;
            if (v >= 10) ipb[p++] = '0' + (v / 10) % 10;
            ipb[p++] = '0' + v % 10;
            if (o > 0) ipb[p++] = '.';
        }
        ipb[p] = 0;
        draw_str(tx, ty + row * 18, "IP: ", fg, bg);
        draw_str(tx + 40, ty + row * 18, ipb, fg, bg);
        row++;
        net_get_mac(mac);
        draw_str(tx, ty + row * 18, "MAC: ", fg, bg);
        for (int i = 0; i < 6; i++) {
            draw_hex8(tx + 50 + i * 26, ty + row * 18, mac[i], fg, bg);
            if (i < 5) draw_str(tx + 50 + i * 26 + 20, ty + row * 18, ":",
                               fg, bg);
        }
        row++;
    }
#undef SROW
}


/* ---- Calculator app ---- */
static long calc_acc = 0, calc_cur = 0;
static int calc_op = 0, calc_fresh = 1, calc_err = 0;
#define CALC_COLS 4
static const char calc_keys[20] = {
    '7','8','9','/',
    '4','5','6','*',
    '1','2','3','-',
    '0','C','=','+',
    0,0,0,0
};
static void calc_itoa(long v, char *out) {
    char tmp[24];
    int n = 0, neg = 0;
    if (v < 0) { neg = 1; v = -v; }
    if (v == 0) tmp[n++] = '0';
    while (v > 0 && n < 20) { tmp[n++] = '0' + (v % 10); v /= 10; }
    int k = 0;
    if (neg) out[k++] = '-';
    while (n > 0) out[k++] = tmp[--n];
    out[k] = 0;
}
static void calc_press(char k) {
    if (calc_err && k != 'C') return;
    if (k >= '0' && k <= '9') {
        if (calc_fresh) { calc_cur = 0; calc_fresh = 0; }
        calc_cur = calc_cur * 10 + (k - '0');
    } else if (k == 'C') {
        calc_acc = 0; calc_cur = 0; calc_op = 0; calc_fresh = 1; calc_err = 0;
    } else if (k == '+' || k == '-' || k == '*' || k == '/') {
        calc_acc = calc_cur; calc_cur = 0;
        calc_op = (k == '+') ? 0 : (k == '-') ? 1 : (k == '*') ? 2 : 3;
        calc_fresh = 1;
    } else if (k == '=') {
        long r = 0;
        if (calc_op == 0) r = calc_acc + calc_cur;
        else if (calc_op == 1) r = calc_acc - calc_cur;
        else if (calc_op == 2) r = calc_acc * calc_cur;
        else { if (calc_cur == 0) { calc_err = 1; return; } r = calc_acc / calc_cur; }
        calc_cur = r; calc_acc = 0; calc_op = 0; calc_fresh = 1;
    }
}
static void win_draw_calc(gui_win_t *win) {
    char disp[24];
    if (calc_err) { disp[0] = 'E'; disp[1] = 'r'; disp[2] = 'r'; disp[3] = 0; }
    else calc_itoa(calc_fresh && calc_op == 0 && calc_acc == 0 ? calc_cur : (calc_fresh ? calc_acc : calc_cur), disp);
    int dx = win->x + 8, dy = win->y + win->title_h + 8;
    fill_rect(dx, dy, win->w - 16, 36, 0x00000000);
    draw_str(dx + 6, dy + 10, disp, 0x0000FF00, 0x00000000);
    int gx = win->x + 8, gy = dy + 48;
    int cw = (win->w - 16) / CALC_COLS, chh = 44;
    for (int i = 0; i < 16; i++) {
        int cx = gx + (i % CALC_COLS) * cw;
        int cy = gy + (i / CALC_COLS) * (chh + 6);
        fill_rect(cx, cy, cw - 4, chh, 0x00334D66);
        char s[2] = {calc_keys[i], 0};
        draw_str(cx + cw / 2 - 8, cy + 12, s, 0x00FFFFFF, 0x00334D66);
    }
}
static gui_win_t *calc_win(void) {
    for (int i = g_win_count - 1; i >= 0; i--)
        if (g_wins[i].visible && str_eq(g_wins[i].title, "Calculator"))
            return &g_wins[i];
    return 0;
}
/* returns 1 if click consumed by calculator */
static int calc_click(int mx, int my) {
    gui_win_t *w = calc_win();
    if (!w) return 0;
    int gx = w->x + 8, gy = w->y + w->title_h + 8 + 48;
    int cw = (w->w - 16) / CALC_COLS, chh = 44;
    int lx = mx - gx, ly = my - gy;
    if (lx < 0 || ly < 0) return 0;
    int col = lx / cw, row = ly / (chh + 6);
    if (col < 0 || col >= CALC_COLS || row < 0 || row >= 4) return 0;
    int ox = lx - col * cw, oy = ly - row * (chh + 6);
    if (ox > cw - 4 || oy > chh) return 0;
    calc_press(calc_keys[row * CALC_COLS + col]);
    g_dirty = 1;
    return 1;
}

/* ---- Text Editor app (file: note.txt, buffer 4KB) ---- */
#define ED_MAX 4096
static char ed_buf[ED_MAX];
static int ed_len = 0, ed_cur = 0, ed_top = 0;
static void ed_load(void) {
    extern int vfs_exists(const char *name);
    extern u32 vfs_size(const char *name);
    extern int vfs_read(const char *name, u8 *buf, u32 offset, u32 size);
    ed_len = 0; ed_cur = 0; ed_top = 0;
    if (!vfs_exists("note.txt")) return;
    u32 sz = vfs_size("note.txt");
    if (sz > ED_MAX) sz = ED_MAX;
    int r = vfs_read("note.txt", (u8 *)ed_buf, 0, sz);
    if (r > 0) { ed_len = r; ed_cur = 0; }
}
static void ed_save(void) {
    extern int vfs_exists(const char *name);
    extern int vfs_delete(const char *name);
    extern int vfs_create(const char *name, u8 is_dir);
    extern int vfs_write(const char *name, const u8 *buf, u32 offset, u32 size);
    if (vfs_exists("note.txt")) vfs_delete("note.txt");
    if (vfs_create("note.txt", 0) != 0) return;
    u32 off = 0;
    while (off < (u32)ed_len) {
        u32 n = (u32)ed_len - off;
        if (n > 512) n = 512;
        if (vfs_write("note.txt", (const u8 *)ed_buf + off, off, n) < 0) return;
        off += n;
    }
}
static void ed_insert(char ch) {
    if (ed_len >= ED_MAX - 1) return;
    if (ed_cur < 0) ed_cur = 0;
    if (ed_cur > ed_len) ed_cur = ed_len;
    for (int i = ed_len; i > ed_cur; i--) ed_buf[i] = ed_buf[i - 1];
    ed_buf[ed_cur++] = ch;
    ed_len++;
}
static void ed_backspace(void) {
    if (ed_cur <= 0) return;
    for (int i = ed_cur - 1; i < ed_len - 1; i++) ed_buf[i] = ed_buf[i + 1];
    ed_cur--;
    ed_len--;
}
static void ed_delete_at(void) {
    if (ed_cur < 0 || ed_cur >= ed_len) return;
    for (int i = ed_cur; i < ed_len - 1; i++) ed_buf[i] = ed_buf[i + 1];
    ed_len--;
}
static gui_win_t *ed_win(void) {
    for (int i = g_win_count - 1; i >= 0; i--)
        if (g_wins[i].visible && str_eq(g_wins[i].title, "Editor"))
            return &g_wins[i];
    return 0;
}
static void win_draw_ed(gui_win_t *win) {
    int tx = win->x + 8, ty = win->y + win->title_h + 30;
    int maxw = (win->w - 16) / 10;
    if (maxw < 8) maxw = 8;
    int maxrows = (win->y + win->h - 8 - ty) / 18;
    if (maxrows < 1) maxrows = 1;
    /* SAVE button */
    fill_rect(win->x + win->w - 70, win->y + win->title_h + 4, 58, 20, 0x002E7D32);
    draw_str(win->x + win->w - 62, win->y + win->title_h + 8, "SAVE", 0x00FFFFFF, 0x002E7D32);
    /* find cursor row for scroll */
    int crow = 0;
    {
        int cx = 0;
        for (int i = 0; i < ed_cur && i < ed_len; i++) {
            if (ed_buf[i] == '\n') { crow++; cx = 0; }
            else { cx++; if (cx >= maxw) { cx = 0; crow++; } }
        }
    }
    if (crow < ed_top) ed_top = crow;
    if (crow >= ed_top + maxrows) ed_top = crow - maxrows + 1;
    int row = 0, col = 0, i = 0;
    /* advance to ed_top */
    while (i < ed_len && row < ed_top) {
        if (ed_buf[i] == '\n') { row++; col = 0; }
        else { col++; if (col >= maxw) { col = 0; row++; } }
        i++;
    }
    if (row < ed_top) { i = ed_len; }
    int y = ty;
    if (ed_cur == 0 && ed_top == 0) { /* cursor at origin drawn below */ }
    while (i <= ed_len && y + 18 <= win->y + win->h - 4) {
        int iscur = (i == ed_cur);
        char ch = (i < ed_len) ? ed_buf[i] : ' ';
        int px = tx + col * 10;
        if (ch == '\n') { col = 0; y += 18; }
        else {
            /* draw char (bg highlight if cursor) */
            for (int rr = 0; rr < 16; rr++) {
                unsigned char bits = font8x16[font_idx((unsigned char)ch)][rr];
                for (int cc2 = 0; cc2 < 8; cc2++) {
                    int on = (bits & (0x80 >> cc2)) != 0;
                    if (iscur) on = !on;
                    put_pixel(px + cc2, y + rr, on ? 0x00FFFFFF : win->bg_color);
                }
            }
            col++;
            if (col >= maxw) { col = 0; y += 18; }
        }
        if (i == ed_len) break;
        i++;
    }
}
static int ed_save_hit(int mx, int my) {
    gui_win_t *w = ed_win();
    if (!w) return 0;
    int bx = w->x + w->w - 70, by = w->y + w->title_h + 4;
    return (mx >= bx && mx < bx + 58 && my >= by && my < by + 20);
}

static void win_draw(gui_win_t *win) {
    if (!win->visible) return;
    fill_rect(win->x, win->y, win->w, win->title_h, 0x00336699);
    fill_rect(win->x, win->y + win->title_h, win->w, win->h - win->title_h, win->bg_color);
    draw_str(win->x + 4, win->y + 4, win->title, 0x00FFFFFF, 0x00336699);
    if (win->has_close) {
        int cx = win->x + win->w - GUI_CLOSE_SIZE - 4;
        int cy = win->y + 4;
        fill_rect(cx, cy, GUI_CLOSE_SIZE, GUI_CLOSE_SIZE, 0x00CC3333);
        int midx = cx + GUI_CLOSE_SIZE / 2;
        int midy = cy + GUI_CLOSE_SIZE / 2;
        for (int i = -3; i <= 3; i++) {
            put_pixel(midx + i, midy - i, 0x00FFFFFF);
            put_pixel(midx + i, midy + i, 0x00FFFFFF);
    int tx = win->x + 4;    int ty = win->y + win->title_h + 4;    for (int i = 0; i < win->text_len && i < 256; i++) {        putchar(tx, ty, (unsigned char)win->text_buf[i], 0x00FFFFFF, win->bg_color);        tx += 10;        if (tx + 10 > win->x + win->w - 4) { tx = win->x + 4; ty += 18; }    }
        }
    }
    if (str_eq(win->title, "File Manager"))
        win_draw_files(win);
    else if (str_eq(win->title, "Settings"))
        win_draw_settings(win);
    else if (str_eq(win->title, "Calculator"))
        win_draw_calc(win);
    else if (str_eq(win->title, "Editor"))
        win_draw_ed(win);
}

static void draw_desktop(void) {
    fill_rect(0, 0, g_fb_w, g_fb_h - GUI_TASKBAR_H, 0x00224466);
    fill_rect(0, g_fb_h - GUI_TASKBAR_H, g_fb_w, GUI_TASKBAR_H, 0x00112233);
    draw_str(8, g_fb_h - GUI_TASKBAR_H + 12, "HilalOS Desktop", 0x00CCCCCC, 0x00112233);
    int mx, my, mb;
    mouse_get_state(&mx, &my, &mb);
    for (int i = -2; i <= 2; i++)
        for (int j = -2; j <= 2; j++) {
            if (i*i + j*j <= 4)
                put_pixel(mx + i, my + j, 0x00FFFFFF);
        }
    put_pixel(mx, my, 0x00FFFFFF);
}

static int hit_close(int mx, int my, gui_win_t *win) {
    if (!win->has_close || !win->visible) return 0;
    int cx = win->x + win->w - GUI_CLOSE_SIZE - 4;
    int cy = win->y + 4;
    return mx >= cx && mx < cx + GUI_CLOSE_SIZE &&
           my >= cy && my < cy + GUI_CLOSE_SIZE;
}

static int gui_fb_setup(void) {
    if (!g_bit || !g_bit->fb.addr) {
        extern void ser_puts(const char *);
        ser_puts("[gui] no framebuffer\n");
        return -1;
    }
    g_fb = (u32*)(unsigned long long)g_bit->fb.addr;
    g_fb_w = (int)g_bit->fb.width;
    g_fb_h = (int)g_bit->fb.height;
    g_fb_pitch = (int)g_bit->fb.pitch;
    if (g_fb_pitch == 0) g_fb_pitch = g_fb_w * 4;
    return 0;
}

/* Single static frame (for screenshots / testing). No input loop. */
void gui_shot(void) {
    extern void ser_puts(const char *);
    if (gui_fb_setup() < 0) return;
    if (g_win_count == 0) {
        win_create(50, 50, 400, 300, "Terminal", 0x001B1B1B);
        win_create(500, 100, 320, 240, "File Manager", 0x002B2B2B);
        win_create(200, 200, 280, 200, "Settings", 0x00333344);
    win_create(560, 180, 240, 300, "Calculator", 0x00222A33);
    win_create(80, 420, 480, 260, "Editor", 0x001A1A1A);
    ed_load();
    }
    draw_desktop();
    for (int i = 0; i < g_win_count; i++)
        win_draw(&g_wins[i]);
    menu_draw();
    ser_puts("[gui] frame rendered\n");
}

/* --- Text-mode GUI fallback (no framebuffer): VGA text windows + mouse cursor --- */
static volatile u16 *g_tga;
static void tgui_put(int x, int y, char c, u8 attr) {
    if (x < 0 || x >= 80 || y < 0 || y >= 25) return;
    g_tga[y * 80 + x] = (u16)(((u16)attr << 8) | (u8)c);
}
static void tgui_text(int x, int y, const char *t, u8 attr) {
    for (int i = 0; t[i] && x + i < 80; i++) tgui_put(x + i, y, t[i], attr);
}
struct tgui_win { int x0, y0, x1, y1; const char *title; };
static const struct tgui_win g_tgwins[] = {
    {2, 1, 38, 11, "Terminal"},
    {42, 1, 77, 11, "Files"},
    {2, 13, 38, 22, "Settings"},
    {42, 13, 77, 22, "Calculator"},
};
static int g_tg_sel;
static void tgui_draw_all(void) {
    for (int i = 0; i < 80 * 25; i++) g_tga[i] = (u16)((0x17u << 8) | ' ');
    for (unsigned w = 0; w < sizeof(g_tgwins) / sizeof(g_tgwins[0]); w++) {
        const struct tgui_win *wn = &g_tgwins[w];
        u8 attr = ((int)w == g_tg_sel) ? 0x70 : 0x1F;
        for (int x = wn->x0; x <= wn->x1; x++) { tgui_put(x, wn->y0, '-', attr); tgui_put(x, wn->y1, '-', attr); }
        for (int y = wn->y0; y <= wn->y1; y++) { tgui_put(wn->x0, y, '|', attr); tgui_put(wn->x1, y, '|', attr); }
        tgui_put(wn->x0, wn->y0, '+', attr); tgui_put(wn->x1, wn->y0, '+', attr);
        tgui_put(wn->x0, wn->y1, '+', attr); tgui_put(wn->x1, wn->y1, '+', attr);
        tgui_text(wn->x0 + 2, wn->y0, wn->title, attr);
    }
    tgui_text(3, 3, "> hilalOS text gui", 0x1F);
    tgui_text(3, 4, "mouse + keyboard", 0x1F);
    tgui_text(43, 3, "hello.elf / README", 0x1F);
    tgui_text(43, 4, "NOTE.TXT / BIG.BIN", 0x1F);
    for (int x = 0; x < 80; x++) tgui_put(x, 24, ' ', 0x70);
    tgui_text(1, 24, "HilalOS | ESC exit | click select", 0x70);
}
static void text_gui_start(void) {
    extern void ser_puts(const char *);
    extern void ser_dec(u64);
    extern void mouse_get_state(int *x, int *y, int *b);
    extern int keyboard_hasc(void);
    extern char keyboard_getc(void);
    extern void task_yield(void);
    g_tga = (volatile u16 *)(unsigned long long)0xB8000;
    g_tg_sel = 0;
    ser_puts("[gui] text mode\n");
    tgui_draw_all();
    int last_cx = -1, last_cy = -1, last_mb = 0;
    u16 saved = 0;
    while (1) {
        int mx, my, mb;
        mouse_get_state(&mx, &my, &mb);
        /* Mouse reports are relative deltas accumulated from an
         * initial (640,400); clamp to the 1280x800 space before
         * scaling so the cursor stays on screen. */
        if (mx < 0) mx = 0;
        if (mx > 1279) mx = 1279;
        if (my < 0) my = 0;
        if (my > 799) my = 799;
        int cx = mx * 80 / 1280;
        int cy = my * 25 / 800;
        if (cx < 0) cx = 0;
        if (cx > 79) cx = 79;
        if (cy < 0) cy = 0;
        if (cy > 24) cy = 24;
        if (cx != last_cx || cy != last_cy) {
            if (last_cx >= 0) g_tga[last_cy * 80 + last_cx] = saved;
            /* status bar mouse readout */
            for (int x = 34; x < 79; x++) tgui_put(x, 24, ' ', 0x70);
            tgui_text(34, 24, "x=", 0x70);
            /* small int to text at fixed cols via digits */
            {
                char nb[16]; int ni = 0; int v = mx;
                if (v == 0) nb[ni++] = '0';
                char rev[12]; int ri = 0;
                while (v > 0 && ri < 11) { rev[ri++] = (char)('0' + (v % 10)); v /= 10; }
                while (ri > 0) nb[ni++] = rev[--ri];
                tgui_text(36, 24, nb, 0x70);
            }
            /* draw cursor last so the status bar cannot erase it */
            saved = g_tga[cy * 80 + cx];
            g_tga[cy * 80 + cx] = (u16)((0x70u << 8) | 0xDB);
            last_cx = cx; last_cy = cy;
        }
        int lmb = mb & 1;
        if (lmb && !last_mb) {
            for (unsigned w = 0; w < sizeof(g_tgwins) / sizeof(g_tgwins[0]); w++) {
                const struct tgui_win *wn = &g_tgwins[w];
                if (cx >= wn->x0 && cx <= wn->x1 && cy >= wn->y0 && cy <= wn->y1) {
                    g_tg_sel = (int)w;
                    tgui_draw_all();
                    if (last_cx >= 0) { saved = g_tga[last_cy * 80 + last_cx]; g_tga[last_cy * 80 + last_cx] = (u16)((0x70u << 8) | 0xDB); }
                    break;
                }
            }
        }
        last_mb = lmb;
        if (keyboard_hasc()) {
            char c = keyboard_getc();
            if (c == 0x1B) break;
        }
        task_yield();
    }
    if (last_cx >= 0) g_tga[last_cy * 80 + last_cx] = saved;
    for (int i = 0; i < 80 * 25; i++) g_tga[i] = (u16)((0x07u << 8) | ' ');
    ser_puts("[gui] text mode exited\n");
}

void gui_start(void) {
    extern int ser_no_vga;
    ser_no_vga = 1; /* keep background serial chatter off the GUI screen */
    if (gui_fb_setup() < 0) { text_gui_start(); ser_no_vga = 0; return; }
    {
        extern void ser_puts(const char *);
        extern void ser_hex(u64);
        extern void ser_putc(char);
        ser_puts("[gui] fb="); ser_hex((u64)g_bit->fb.addr);
        ser_puts(" w="); ser_hex(g_fb_w); ser_puts(" h="); ser_hex(g_fb_h);
        ser_puts(" pitch="); ser_hex(g_fb_pitch); ser_putc('\n');
    }

    win_create(50, 50, 400, 300, "Terminal", 0x001B1B1B);
    win_create(500, 100, 320, 240, "File Manager", 0x002B2B2B);
    win_create(200, 200, 280, 200, "Settings", 0x00333344);
    win_create(560, 180, 240, 300, "Calculator", 0x00222A33);
    win_create(80, 420, 480, 260, "Editor", 0x001A1A1A);
    ed_load();

    int last_lmb = 0;
    int last_rmb = 0;
    int dragging = -1;

    while (1) {
        {
            u64 now_tick = isr_get_tick();
            if (g_dirty || (now_tick - g_last_draw_tick > 200)) {
                draw_desktop();
                for (int i = 0; i < g_win_count; i++)
                    win_draw(&g_wins[i]);
                menu_draw();
                g_last_draw_tick = now_tick;
                g_dirty = 0;
            }
        }

        int mx, my, mb;
        mouse_get_state(&mx, &my, &mb);
        {
            static int last_mx = -1, last_my = -1;
            if (mx != last_mx || my != last_my) {
                g_dirty = 1;
                last_mx = mx;
                last_my = my;
            }
        }
        int lmb = mb & 1;
        int rmb = (mb >> 1) & 1;
        if (!last_lmb && lmb) {
            g_dirty = 1;
            if (g_menu_open) {
                int hit = menu_hit(mx, my);
                if (hit >= 0) fm_menu_action(hit);
                else g_menu_open = 0;
            } else
            {
            if (dragging < 0) {
                if (my < g_fb_h - GUI_TASKBAR_H) {
                    for (int i = g_win_count - 1; i >= 0; i--) {
                        if (!g_wins[i].visible) continue;
                        if (mx >= g_wins[i].x && mx < g_wins[i].x + g_wins[i].w &&
                            my >= g_wins[i].y && my < g_wins[i].y + g_wins[i].h) {
                            if (hit_close(mx, my, &g_wins[i]))
                                g_wins[i].visible = 0;
                            else if (my < g_wins[i].y + g_wins[i].title_h) {
                                dragging = i;
                                g_wins[i].moving = 1;
                            }
                            if (i != g_win_count - 1) {
                                gui_win_t tmp = g_wins[i];
                                for (int j = i; j < g_win_count - 1; j++)
                                    g_wins[j] = g_wins[j+1];
                                g_wins[g_win_count-1] = tmp;
                            }
                            break;
                        }
                    }
                    if (ed_save_hit(mx, my)) { ed_save(); }
                    calc_click(mx, my);
                    /* left-click file row select */
                    {
                        gui_win_t *fm = fm_win();
                        if (fm) {
                            int r = fm_row_at(fm, mx, my);
                            g_fm_sel = r;
                            if (g_rename_mode) g_rename_mode = 0;
                        }
                    }
                }
            }
            }
        }
        if (!last_rmb && rmb) {
            g_dirty = 1;
            gui_win_t *fm = fm_win();
            if (fm && mx >= fm->x && mx < fm->x + fm->w &&
                my >= fm->y && my < fm->y + fm->h &&
                my < g_fb_h - GUI_TASKBAR_H) {
                int r = fm_row_at(fm, mx, my);
                if (r >= 0) {
                    g_fm_sel = r;
                    g_menu_is_file = 1;
                } else {
                    g_menu_is_file = 0;
                }
                g_menu_x = mx;
                g_menu_y = my;
                g_menu_open = 1;
            } else {
                g_menu_open = 0;
            }
        }
        if (lmb && dragging >= 0) {
            g_dirty = 1;
            g_wins[dragging].x = mx - g_wins[dragging].min_x;
            g_wins[dragging].y = my - g_wins[dragging].min_y;
            g_wins[dragging].close_x = g_wins[dragging].x + g_wins[dragging].w - GUI_CLOSE_SIZE - 4;
            g_wins[dragging].close_y = g_wins[dragging].y + 4;
        }
        if (last_lmb && !lmb && dragging >= 0) {
            g_wins[dragging].moving = 0;
            dragging = -1;
        }
        last_lmb = lmb;
        last_rmb = rmb;
        if (keyboard_hasc()) {
            g_dirty = 1;
            char c = keyboard_getc();
            if (g_rename_mode) {
                if (c == '\n' || c == '\r') {
                    g_rename_buf[g_rename_len] = 0;
                    if (vfs_rename(g_rename_old, g_rename_buf) == 0) fm_set_msg("Renamed");
                    else fm_set_msg("Rename failed");
                    g_rename_mode = 0;
                    g_fm_sel = -1;
                    fm_cache_valid = 0;
                } else if (c == 0x1B) {
                    g_rename_mode = 0;
                    fm_set_msg("Rename cancelled");
                } else if (c >= 0x20 && c <= 0x7E && g_rename_len < 63) {
                    g_rename_buf[g_rename_len++] = c;
                    g_rename_buf[g_rename_len] = 0;
                }
            } else if (c == 0x1B) {
                g_menu_open = 0;
            } else {            int focus = g_win_count - 1;            while (focus >= 0 && !g_wins[focus].visible) focus--;            if (focus >= 0 && str_eq(g_wins[focus].title, "Editor")) {
                gui_win_t *ew = &g_wins[focus];
                (void)ew;
                if (c == 0x11) { int n = (ew->w - 16) / 10; if (n < 8) n = 8; ed_cur -= n; if (ed_cur < 0) ed_cur = 0; }
                else if (c == 0x12) { int n = (ew->w - 16) / 10; if (n < 8) n = 8; ed_cur += n; if (ed_cur > ed_len) ed_cur = ed_len; }
                else if (c == 0x13) { if (ed_cur > 0) ed_cur--; }
                else if (c == 0x14) { if (ed_cur < ed_len) ed_cur++; }
                else if (c == 0x15) { ed_delete_at(); }
                else if (c == '\b' || c == 0x7F) { ed_backspace(); }
                else if (c == '\n' || c == '\r') { ed_insert('\n'); }
                else if (c >= 0x20 && c <= 0x7E) { ed_insert(c); }
            } else if (focus >= 0 && str_eq(g_wins[focus].title, "Calculator")) {                if ((c >= '0' && c <= '9') || c=='+' || c=='-' || c=='*' || c=='/' || c=='=' || c=='C' || c=='c') { calc_press(c=='c'?'C':c); } else if (c=='\n' || c=='\r') { calc_press('='); }            } else if (focus >= 0 && g_wins[focus].text_len < 255) {                if (c >= 0x20 && c <= 0x7E) g_wins[focus].text_buf[g_wins[focus].text_len++] = c;            }        }        }        
        task_yield();
    }
    ser_no_vga = 0;
}

/* Render one frame, stream downscaled RGB to nb (10.0.2.1:50003) for remoteshot. */
void gui_shot_net(void) {
    extern void ser_puts(const char *);
    extern void ser_dec(u64);
    extern void ser_putc(char);
    gui_shot();
    if (!g_bit || !g_bit->fb.addr || g_fb_w <= 0 || g_fb_h <= 0) {
        ser_puts("[guishot] no framebuffer\n");
        return;
    }
    ser_puts("[guishot] fb ");
    ser_dec((u64)g_fb_w); ser_putc('x'); ser_dec((u64)g_fb_h); ser_putc('\n');
    u8 *fb = (u8 *)(unsigned long long)g_bit->fb.addr;
    int W = g_fb_w, H = g_fb_h, P = g_fb_pitch;
    int DW = 320, DH = 200;
    if (W < DW) DW = W;
    if (H < DH) DH = H;
    u32 sip = ip4(192, 168, 1, 106);
    u8 hdr[8];
    hdr[0] = 'S'; hdr[1] = 'H'; hdr[2] = 'O'; hdr[3] = 'T';
    hdr[4] = (DW >> 8) & 0xFF; hdr[5] = DW & 0xFF;
    hdr[6] = (DH >> 8) & 0xFF; hdr[7] = DH & 0xFF;
    udp_tx(sip, 50003, 50003, hdr, 8);
    u8 pkt[1024];
    int off = 0;
    for (int y = 0; y < DH; y++) {
        for (int x = 0; x < DW; x++) {
            int sx = x * W / DW, sy = y * H / DH;
            u32 v = *(volatile u32 *)(fb + sy * P + sx * 4);
            pkt[off++] = (v >> 16) & 0xFF;
            pkt[off++] = (v >> 8) & 0xFF;
            pkt[off++] = v & 0xFF;
            if (off > 990) { udp_tx(sip, 50003, 50003, pkt, off); off = 0; }
        }
    }
    if (off) udp_tx(sip, 50003, 50003, pkt, off);
    udp_tx(sip, 50003, 50003, (const u8 *)"END!", 4);
    ser_puts("[guishot] sent\n");
}

/* Stream current framebuffer as-is (no render) for shell screenshots. */
void fbshot_net(void) {
    extern void ser_puts(const char *);
    extern void ser_dec(u64);
    extern void ser_putc(char);
    if (!g_bit || !g_bit->fb.addr || g_fb_w <= 0 || g_fb_h <= 0) {
        ser_puts("[fbshot] no framebuffer\n");
        return;
    }
    u8 *fb = (u8 *)(unsigned long long)g_bit->fb.addr;
    int W = g_fb_w, H = g_fb_h, P = g_fb_pitch;
    int DW = 320, DH = 200;
    if (W < DW) DW = W;
    if (H < DH) DH = H;
    u32 sip = ip4(192, 168, 1, 106);
    u8 hdr[8];
    hdr[0] = 'S'; hdr[1] = 'H'; hdr[2] = 'O'; hdr[3] = 'T';
    hdr[4] = (DW >> 8) & 0xFF; hdr[5] = DW & 0xFF;
    hdr[6] = (DH >> 8) & 0xFF; hdr[7] = DH & 0xFF;
    udp_tx(sip, 50003, 50003, hdr, 8);
    u8 pkt[1024];
    int off = 0;
    for (int y = 0; y < DH; y++) {
        for (int x = 0; x < DW; x++) {
            int sx = x * W / DW, sy = y * H / DH;
            u32 v = *(volatile u32 *)(fb + sy * P + sx * 4);
            pkt[off++] = (v >> 16) & 0xFF;
            pkt[off++] = (v >> 8) & 0xFF;
            pkt[off++] = v & 0xFF;
            if (off > 990) { udp_tx(sip, 50003, 50003, pkt, off); off = 0; }
        }
    }
    if (off) udp_tx(sip, 50003, 50003, pkt, off);
    udp_tx(sip, 50003, 50003, (const u8 *)"\x04" "END", 4);
    ser_puts("[fbshot] sent\n");
}
