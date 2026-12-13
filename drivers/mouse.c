#include "mouse.h"
#include "pic.h"
#include "io.h"

#define PS2_CMD  0x64
#define PS2_DATA 0x60

static volatile int m_x, m_y, m_btn;
static volatile u64 m_irqs;

static int wait_write(void) {
    int t = 100000;
    while (t-- && (inb(PS2_CMD) & 2));
    return t >= 0;
}
static int wait_read(void) {
    int t = 100000;
    while (t-- && !(inb(PS2_CMD) & 1));
    return t >= 0;
}
static u8 ps2_read(void) {
    wait_read();
    return inb(PS2_DATA);
}
static void ps2_write(u8 v) {
    wait_write();
    outb(PS2_DATA, v);
}
static void ps2_cmd(u8 c) {
    wait_write();
    outb(PS2_CMD, c);
}
static void mouse_cmd(u8 c) {
    wait_write();
    outb(PS2_CMD, 0xD4);
    wait_write();
    outb(PS2_DATA, c);
}

void mouse_isr(u8 data) {
    m_irqs++;
    static int st;
    static int p[3];
    p[st] = data;
    if (++st == 3) {
        st = 0;
        int f = p[0];
        if (f & 0x40) p[1] = 0;
        if (f & 0x80) p[2] = 0;
        int dx = f & 0x10 ? p[1] | 0xFFFFFF00 : p[1];
        int dy = f & 0x20 ? p[2] | 0xFFFFFF00 : p[2];
        m_x += dx;
        m_y -= dy;
        if (m_x < 0) { m_x = 0; } else if (m_x > 20000) { m_x = 20000; }
        if (m_y < 0) { m_y = 0; } else if (m_y > 20000) { m_y = 20000; }
        m_btn = f & 7;
    }
}

int mouse_init(void) {
    ps2_cmd(0xA8);
    ps2_cmd(0x20);
    u8 cfg = ps2_read();
    ps2_cmd(0x60);
    ps2_write(cfg | 3);
    mouse_cmd(0xF6);
    ps2_read();
    mouse_cmd(0xF4);
    ps2_read();
    pic_unmask(12);
    m_x = 640; m_y = 400; m_btn = 0;
    return 0;
}

u64 mouse_irq_count(void) {
    return m_irqs;
}

void mouse_usb_input(u8 buttons, int dx, int dy) {
    m_x += dx;
    m_y += dy;
    if (m_x < 0) { m_x = 0; } else if (m_x > 20000) { m_x = 20000; }
    if (m_y < 0) { m_y = 0; } else if (m_y > 20000) { m_y = 20000; }
    m_btn = buttons & 7;
    m_irqs++;
}

void mouse_get_state(int *x, int *y, int *buttons) {
    if (x) *x = m_x;
    if (y) *y = m_y;
    if (buttons) *buttons = m_btn;
}
