/* HilalED — a small fullscreen text editor for HilalOS.
 *
 * Runs on the VGA text / framebuffer console through a minimal
 * CSI subset understood by the kernel console drivers
 * (ESC[2J clear, ESC[r;cH position, ESC[K clear-to-EOL).
 * Every editing key triggers a full repaint of the 80x25 screen:
 *   row 1      status line (file, modified flag, cursor position)
 *   rows 2..24 text window (23 logical lines, tabs expanded)
 *   row 25     message line
 *
 * Keys:
 *   printable          insert    Enter       newline    Tab     tab
 *   Backspace          delete left          Delete     delete at cursor
 *   arrows             move (up/down keep the goal column)
 *   ESC h / ESC e      go to line start / end
 *   ESC s              save        ESC x     save + quit
 *   ESC q              quit (twice if modified)
 *
 * Usage: exec3 editor.elf <file>     (creates the file if missing)
 * Files are capped at 256 KiB (kernel whole-file rewrite limit).
 */
#include <unistd.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define MAX_FILE   (256 * 1024)
#define COLS       80
#define ROWS       25
#define TEXT_ROWS  23                 /* rows 2..24 */
#define KEY_UP     0x11
#define KEY_DOWN   0x12
#define KEY_LEFT   0x13
#define KEY_RIGHT  0x14
#define KEY_DEL    0x15
#define KEY_ESC    0x1B

static char  *g_buf;
static int    g_len;
static int    g_cap;
static int    g_pos;                  /* cursor byte index 0..g_len */
static int    g_goal_col;             /* remembered column for up/down */
static int    g_top_line;             /* first visible logical line */
static int    g_h_off;                /* horizontal scroll offset */
static int    g_modified;
static int    g_quit_confirm;
static char   g_msg[96];
static const char *g_name;

static void out_raw(const char *s, int n) {
    while (n > 0) {
        int w = (int)write(1, s, n);
        if (w <= 0) break;
        s += w; n -= w;
    }
}

static void out_str(const char *s) { out_raw(s, (int)strlen(s)); }
static void out_ch(char c) { out_raw(&c, 1); }

static void out_int(int v) {
    char tmp[16];
    int i = 0, neg = 0;
    if (v == 0) { out_ch('0'); return; }
    if (v < 0) { neg = 1; v = -v; }
    while (v > 0) { tmp[i++] = (char)('0' + v % 10); v /= 10; }
    if (neg) out_ch('-');
    while (i > 0) out_ch(tmp[--i]);
}

static void out_pos(int row, int col) {   /* 1-based */
    char b[20];
    int i = 0;
    b[i++] = 0x1B; b[i++] = '[';
    /* row */
    char t[8]; int ti = 0, v = row;
    if (v == 0) t[ti++] = '0';
    while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti > 0) b[i++] = t[--ti];
    b[i++] = ';';
    ti = 0; v = col;
    if (v == 0) t[ti++] = '0';
    while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti > 0) b[i++] = t[--ti];
    b[i++] = 'H';
    out_raw(b, i);
}

/* column (tab-expanded) of byte index p, and its logical line */
static void linecol(int p, int *line, int *col) {
    int l = 0, c = 0;
    for (int i = 0; i < p && i < g_len; i++) {
        char ch = g_buf[i];
        if (ch == '\n') { l++; c = 0; }
        else if (ch == '\t') c = (c + 8) & ~7;
        else c++;
    }
    if (line) *line = l;
    if (col) *col = c;
}

static int line_start_of(int p) {
    while (p > 0 && g_buf[p - 1] != '\n') p--;
    return p;
}

static int line_end_of(int p) {
    while (p < g_len && g_buf[p] != '\n') p++;
    return p;
}

/* byte index of (line, goal_col): walk lines to the target line */
static int pos_of_line_col(int line, int goal_col) {
    int l = 0, c = 0, p = 0;
    while (p < g_len && l < line) {
        if (g_buf[p] == '\n') l++;
        p++;
    }
    while (p < g_len && g_buf[p] != '\n') {
        int w = (g_buf[p] == '\t') ? (8 - (c & 7)) : 1;
        if (c + w > goal_col) break;
        c += w; p++;
    }
    return p;
}

static void render(void) {
    int cur_line, cur_col;
    linecol(g_pos, &cur_line, &cur_col);

    if (cur_line < g_top_line) g_top_line = cur_line;
    if (cur_line >= g_top_line + TEXT_ROWS) g_top_line = cur_line - TEXT_ROWS + 1;
    if (cur_col >= g_h_off + COLS) g_h_off = cur_col - COLS + 1;
    if (cur_col < g_h_off) g_h_off = cur_col;

    out_str("\x1b[2J");                    /* clear + home */
    /* status line */
    out_pos(1, 1);
    out_str("HilalED ");
    out_str(g_name);
    if (g_modified) out_str(" [+]");
    out_str("  Ln ");
    out_int(cur_line + 1);
    out_str(", Col ");
    out_int(cur_col + 1);
    out_str("   ESC-s save  ESC-x save+quit  ESC-q quit");
    out_str("\x1b[K");

    /* text window */
    int p = pos_of_line_col(g_top_line, 0);
    for (int row = 0; row < TEXT_ROWS; row++) {
        out_pos(row + 2, 1);
        int c = 0;
        while (p < g_len && g_buf[p] != '\n') {
            char ch = g_buf[p++];
            if (ch == '\t') {
                int w = 8 - (c & 7);
                for (int k = 0; k < w; k++) {
                    if (c >= g_h_off && c < g_h_off + COLS) out_ch(' ');
                    c++;
                }
            } else {
                if (c >= g_h_off && c < g_h_off + COLS)
                    out_ch((ch >= 32 && ch < 127) ? ch : '?');
                c++;
            }
        }
        if (p < g_len) p++;                /* skip '\n' */
        out_str("\x1b[K");
        if (p >= g_len && row > 0) {
            /* remaining rows already blank from ESC[2J */
            if (cur_line < g_top_line + row) break;
        }
    }

    /* message line */
    out_pos(ROWS, 1);
    out_str(g_msg);
    out_str("\x1b[K");

    /* cursor */
    int crow = 2 + (cur_line - g_top_line);
    int ccol = cur_col - g_h_off + 1;
    if (crow < 2) crow = 2;
    if (crow > ROWS - 1) crow = ROWS - 1;
    if (ccol < 1) ccol = 1;
    if (ccol > COLS) ccol = COLS;
    out_pos(crow, ccol);
}

static int ensure_cap(int need) {
    if (need <= g_cap) return 0;
    int nc = g_cap ? g_cap : 8192;
    while (nc < need) nc *= 2;
    if (nc > MAX_FILE) nc = MAX_FILE;
    if (need > nc) return -1;
    char *nb = (char *)realloc(g_buf, nc);
    if (!nb) return -1;
    g_buf = nb; g_cap = nc;
    return 0;
}

static void insert_bytes(const char *s, int n) {
    if (ensure_cap(g_len + n) < 0) { strcpy(g_msg, "out of memory / file too large"); return; }
    memmove(g_buf + g_pos + n, g_buf + g_pos, g_len - g_pos);
    memcpy(g_buf + g_pos, s, n);
    g_len += n;
    g_pos += n;
    g_modified = 1;
    g_quit_confirm = 0;
    g_msg[0] = 0;
}

static void delete_range(int at, int n) {
    if (at < 0 || n <= 0 || at >= g_len) return;
    if (at + n > g_len) n = g_len - at;
    memmove(g_buf + at, g_buf + at + n, g_len - at - n);
    g_len -= n;
    if (g_pos > at) {
        g_pos -= (g_pos - at < n) ? (g_pos - at) : n;
        if (g_pos < at) g_pos = at;
    }
    g_modified = 1;
    g_quit_confirm = 0;
    g_msg[0] = 0;
}

static int save_file(int fd) {
    if (lseek(fd, 0, 0) < 0) { strcpy(g_msg, "save: seek failed"); return -1; }
    int off = 0;
    while (off < g_len) {
        int chunk = g_len - off;
        if (chunk > 4096) chunk = 4096;    /* kernel write cap per call */
        int w = (int)write(fd, g_buf + off, chunk);
        if (w <= 0) { strcpy(g_msg, "save: write failed"); return -1; }
        off += w;
    }
    if (ftruncate(fd, g_len) < 0) { strcpy(g_msg, "save: truncate failed"); return -1; }
    g_modified = 0;
    sprintf(g_msg, "saved %d bytes to %s", g_len, g_name);
    return 0;
}

static int key_poll(void) {
    int k = getkey();
    if (k < 0) usleep(2000);
    return k;
}

/* Wait for the next key indefinitely (ESC prefix commands are
 * modeless: ESC always takes the following key as its command). */
static int key_wait(void) {
    for (;;) {
        int k = getkey();
        if (k >= 0) return k;
        usleep(5000);
    }
}

int main(int argc, char **argv) {
    if (argc < 2 || !argv[1] || !argv[1][0]) {
        printf("usage: editor <file>\n");
        return 1;
    }
    g_name = argv[1];
    if (strlen(g_name) > 63) {
        printf("editor: path too long (max 63 chars)\n");
        return 1;
    }
    int fd = open(g_name, O_CREAT);
    if (fd < 0) {
        printf("editor: cannot open %s\n", g_name);
        return 1;
    }
    g_buf = (char *)malloc(8192);
    if (!g_buf) { printf("editor: out of memory\n"); return 1; }
    g_cap = 8192;
    g_len = 0;
    for (;;) {
        if (g_len >= MAX_FILE) break;
        int want = MAX_FILE - g_len;
        if (want > 4096) want = 4096;
        if (ensure_cap(g_len + want) < 0) break;
        int r = (int)read(fd, g_buf + g_len, want);
        if (r < 0) { printf("editor: read failed\n"); return 1; }
        if (r == 0) break;
        g_len += r;
    }
    g_pos = 0;
    linecol(0, NULL, &g_goal_col);
    strcpy(g_msg, "arrows move, ESC commands; ESC-s save, ESC-x save+quit");

    int done = 0;
    render();
    while (!done) {
        int k = key_poll();
        if (k < 0) continue;
        if (k == KEY_ESC) {
            int c = key_wait();             /* command key follows */
            if (c == 's') {
                save_file(fd);
            } else if (c == 'x') {
                if (save_file(fd) == 0) done = 1;
            } else if (c == 'q') {
                if (!g_modified) done = 1;
                else if (g_quit_confirm) done = 1;
                else {
                    g_quit_confirm = 1;
                    strcpy(g_msg, "modified: ESC-q again to discard, ESC-x to save+quit");
                }
            } else if (c == 'h') {
                g_pos = line_start_of(g_pos);
                linecol(g_pos, NULL, &g_goal_col);
            } else if (c == 'e') {
                g_pos = line_end_of(g_pos);
                linecol(g_pos, NULL, &g_goal_col);
            } else {
                sprintf(g_msg, "unknown ESC command '%c'", (c >= 32 && c < 127) ? c : '?');
            }
            render();
            continue;
        }
        int cl, cc;
        linecol(g_pos, &cl, &cc);
        if (k == KEY_LEFT) {
            if (g_pos > 0) g_pos--;
            linecol(g_pos, NULL, &g_goal_col);
        } else if (k == KEY_RIGHT) {
            if (g_pos < g_len) g_pos++;
            linecol(g_pos, NULL, &g_goal_col);
        } else if (k == KEY_UP) {
            if (cl > 0) g_pos = pos_of_line_col(cl - 1, g_goal_col);
        } else if (k == KEY_DOWN) {
            g_pos = pos_of_line_col(cl + 1, g_goal_col);
        } else if (k == 8) {                /* Backspace */
            if (g_pos > 0) { delete_range(g_pos - 1, 1); linecol(g_pos, NULL, &g_goal_col); }
        } else if (k == KEY_DEL) {
            delete_range(g_pos, 1);
            linecol(g_pos, NULL, &g_goal_col);
        } else if (k == 10 || k == 13) {
            char nl = '\n';
            insert_bytes(&nl, 1);
            linecol(g_pos, NULL, &g_goal_col);
        } else if (k == 9) {
            char tb = '\t';
            insert_bytes(&tb, 1);
            linecol(g_pos, NULL, &g_goal_col);
        } else if (k >= 32 && k < 127) {
            char ch = (char)k;
            insert_bytes(&ch, 1);
            linecol(g_pos, NULL, &g_goal_col);
        }
        render();
    }

    close(fd);
    out_str("\x1b[2J");
    printf("editor: done (%s%s)\n", g_name, g_modified ? ", unsaved changes discarded" : "");
    return 0;
}
