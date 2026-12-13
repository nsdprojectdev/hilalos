#ifndef GUI_H
#define GUI_H

#include "hilalos.h"

#define GUI_MAX_WINDOWS 16
#define GUI_TASKBAR_H 40
#define GUI_TITLE_H 24
#define GUI_CLOSE_SIZE 16

typedef struct {
    int x, y, w, h;
    int title_h;
    char title[64];
    int visible;
    int focused;
    u32 bg_color;
    int has_close;
    int close_x, close_y;
    int min_x, min_y;
    int moving;
    char text_buf[256];
    int text_len;
} gui_win_t;

void gui_start(void);
void gui_shot(void);
void gui_shot_net(void);
void fbshot_net(void);

#endif
