#include "gui.h"
#include "font.h"
#include "pmm.h"
#include "task.h"
#include "mouse.h"
#include "keyboard.h"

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
    for (int row = y; row < y + h && row < g_fb_h; row++)
        for (int col = x; col < x + w && col < g_fb_w; col++)
            put_pixel(col, row, c);
}

static void putchar(int x, int y, unsigned char c, u32 fg, u32 bg) {
    if (c < 0x20 || c > 0x7E) c = '.';
    int idx = c - 0x20;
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

void gui_start(void) {
    if (!g_bit || !g_bit->fb.addr) return;
    g_fb = (u32*)(unsigned long long)g_bit->fb.addr;
    g_fb_w = (int)g_bit->fb.width;
    g_fb_h = (int)g_bit->fb.height;
    g_fb_pitch = (int)g_bit->fb.pitch;

    win_create(50, 50, 400, 300, "Terminal", 0x001B1B1B);
    win_create(500, 100, 320, 240, "File Manager", 0x002B2B2B);
    win_create(200, 200, 280, 200, "Settings", 0x00333344);

    int last_mb = 0;
    int dragging = -1;

    while (1) {
        draw_desktop();
        for (int i = 0; i < g_win_count; i++)
            win_draw(&g_wins[i]);

        int mx, my, mb;
        mouse_get_state(&mx, &my, &mb);
        if (!last_mb && mb) {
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
                }
            }
        }
        if (mb && dragging >= 0) {
            g_wins[dragging].x = mx - g_wins[dragging].min_x;
            g_wins[dragging].y = my - g_wins[dragging].min_y;
            g_wins[dragging].close_x = g_wins[dragging].x + g_wins[dragging].w - GUI_CLOSE_SIZE - 4;
            g_wins[dragging].close_y = g_wins[dragging].y + 4;
        }
        if (last_mb && !mb && dragging >= 0) {
            g_wins[dragging].moving = 0;
            dragging = -1;
        }
        last_mb = mb;
        if (keyboard_hasc()) {            int focus = g_win_count - 1;            while (focus >= 0 && !g_wins[focus].visible) focus--;            if (focus >= 0 && g_wins[focus].text_len < 255) {                char c = keyboard_getc();                if (c >= 0x20 && c <= 0x7E) g_wins[focus].text_buf[g_wins[focus].text_len++] = c;            }        }        task_yield();
    }
}
