#include "keyboard.h"
#include "pic.h"
#include "task.h"

#define KBD_BUF_SIZE 256

static volatile u8 kbd_buf[KBD_BUF_SIZE];
static volatile int kbd_head, kbd_tail;

void keyboard_isr(u8 scancode) {
    int next = (kbd_head + 1) % KBD_BUF_SIZE;
    if (next != kbd_tail) {
        kbd_buf[kbd_head] = scancode;
        kbd_head = next;
    }
}

int keyboard_hasc(void) {
    return kbd_head != kbd_tail;
}

static u8 decode(u8 sc, int shf) {
    static const u8 lo[] = {
        0,0,'1','2','3','4','5','6','7','8','9','0','-','=',8,9,
        'q','w','e','r','t','y','u','i','o','p','[',']',10,0,
        'a','s','d','f','g','h','j','k','l',';','\'','`',0,'\\',
        'z','x','c','v','b','n','m',',','.','/',0,0,0,' ',0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,0,0,0,0
    };
    static const u8 hi[] = {
        0,0,'!','@','#','$','%','^','&','*','(',')','_','+',8,9,
        'Q','W','E','R','T','Y','U','I','O','P','{','}',10,0,
        'A','S','D','F','G','H','J','K','L',':','"','~',0,'|',
        'Z','X','C','V','B','N','M','<','>','?',0,0,0,' ',0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,0,0,0,0
    };
    if (sc >= 0x60) return 0;
    return shf ? hi[sc] : lo[sc];
}

char keyboard_getc(void) {
    static int shift;
    static int caps;
    while (1) {
        while (kbd_head == kbd_tail) task_yield();
        u8 sc = kbd_buf[kbd_tail];
        kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;
        if (sc == 0xE0) continue;
        u8 mk = sc & 0x7F;
        int pr = !(sc & 0x80);
        if (mk == 0x2A || mk == 0x36) { shift = pr; continue; }
        if (mk == 0x1D || mk == 0x38) continue;
        if (mk == 0x3A && pr) { caps = !caps; continue; }
        if (!pr) continue;
        u8 c = decode(mk, shift ^ caps);
        if (c) return c;
    }
}

int keyboard_init(void) {
    pic_unmask(1);
    return 0;
}
