#include "keyboard.h"
#include "pic.h"
#include "io.h"
#include "task.h"

#define KBD_BUF_SIZE 256

static volatile u8 kbd_buf[KBD_BUF_SIZE];
static volatile int kbd_head, kbd_tail;

volatile u32 kbd_isr_total;
volatile u32 kbd_getc_calls;
volatile u32 kbd_getc_caps;

/* Queue push must be atomic: IRQ1 (isr_keyboard), USB HID task
 * (kbd_put) and formerly port polling could all enqueue at once;
 * a torn head update loses/duplicates scancodes. */
void keyboard_isr(u8 scancode) {
    kbd_isr_total++;
    __asm__ volatile("pushfq; cli" ::: "memory");
    int next = (kbd_head + 1) % KBD_BUF_SIZE;
    if (next != kbd_tail) {
        kbd_buf[kbd_head] = scancode;
        kbd_head = next;
    }
    __asm__ volatile("popfq" ::: "memory");
}

/* The 8042 data port is read ONLY by the IRQ1 handler
 * (isr_keyboard).  Polling it here too raced the IRQ: the same
 * byte could be read twice (duplicate keys) and torn queue
 * updates lost bytes.  Queue-only check now. */
int keyboard_hasc(void) {
    return kbd_head != kbd_tail;
}

static u8 decode(u8 sc, int shf) {
    static const u8 lo[] = {
        0,0x1B,'1','2','3','4','5','6','7','8','9','0','-','=',8,9,
        'q','w','e','r','t','y','u','i','o','p','[',']',10,0,
        'a','s','d','f','g','h','j','k','l',';','\'','`',0,'\\',
        'z','x','c','v','b','n','m',',','.','/',0,0,0,' ',0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,0,0,0,0
    };
    static const u8 hi[] = {
        0,0x1B,'!','@','#','$','%','^','&','*','(',')','_','+',8,9,
        'Q','W','E','R','T','Y','U','I','O','P','{','}',10,0,
        'A','S','D','F','G','H','J','K','L',':','"','~',0,'|',
        'Z','X','C','V','B','N','M','<','>','?',0,0,0,' ',0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,0,0,0,0
    };
    if (sc >= 0x60) return 0;
    return shf ? hi[sc] : lo[sc];
}

/* Non-blocking decode of ONE key event.  Returns the character
 * (0..255) when a complete make sequence is decoded, or -1 when
 * no complete key is available yet.  Prefix state (E0/F0/shift/
 * caps) persists across calls, so incomplete sequences (e.g. a
 * lone E0 byte) are resumed by the next call instead of spinning
 * inside a blocking getc and swallowing later keys. */
int keyboard_try_getc(void) {
    static int shift;
    static int caps;
    static int e0;
    static int brk;
    static int altgr;
    /* Cap scancodes consumed per call: a flooding source (e.g. a
     * USB HID dongle toggling modifiers) must not starve callers
     * forever inside the prefix machine.  Legit sequences are at
     * most 3 bytes per key event. */
    int eaten = 0;
    kbd_getc_calls++;
    while (1) {
        if (kbd_head == kbd_tail) return -1;   /* IRQ1-fed queue only */
        u8 sc = kbd_buf[kbd_tail];
        kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;
        if (++eaten > 32) { kbd_getc_caps++; return -1; }
        { static int pdbg=0; if(!pdbg){pdbg=1;ser_puts("[P]");} }
        /* Prefix machine: E0 = extended, F0 = break. */
        if (sc == 0xE0) { e0 = 1; continue; }
        if (sc == 0xF0) { brk = 1; continue; }
        if (e0 && !brk && sc == 0x38) { altgr = 1; e0 = 0; continue; }
        if (e0 && brk && sc == 0x38) { altgr = 0; e0 = 0; brk = 0; continue; }
        if (e0) {
            e0 = 0;
            if (brk) { brk = 0; continue; }
            u8 emk = sc & 0x7F;
            if (sc & 0x80) continue;
            if (emk == 0x48) return 0x11; /* up */
            if (emk == 0x50) return 0x12; /* down */
            if (emk == 0x4B) return 0x13; /* left */
            if (emk == 0x4D) return 0x14; /* right */
            if (emk == 0x53) return 0x15; /* delete */
            continue;
        }
        if (brk) {
            brk = 0;
            u8 mkb = sc & 0x7F;
            if (mkb == 0x2A || mkb == 0x36) shift = 0;
            continue;
        }
        u8 mk = sc & 0x7F;
        int pr = !(sc & 0x80);
        if (mk == 0x2A || mk == 0x36) { shift = pr; continue; }
        if (mk == 0x1D || mk == 0x38) continue;
        if (mk == 0x3A && pr) { caps = !caps; continue; }
        if (!pr) continue;
        if (altgr) {
            int upper = (shift ^ caps) ? 1 : 0;
            char t = 0;
            if (mk == 0x22) t = upper ? 0xD0 : 0xF0;
            else if (mk == 0x1F) t = upper ? 0xDE : 0xFE;
            else if (mk == 0x2E) t = upper ? 0xC7 : 0xE7;
            else if (mk == 0x18) t = upper ? 0xD6 : 0xF6;
            else if (mk == 0x16) t = upper ? 0xDC : 0xFC;
            else if (mk == 0x17) t = upper ? 0xDD : 0xFD;
            if (t) return t;
            continue;
        }
        u8 c = decode(mk, shift ^ caps);
        if (c) return c;
    }
}

/* Blocking getc (CLI console input): retries the non-blocking
 * decoder, yielding between attempts. */
char keyboard_getc(void) {
    for (;;) {
        int c = keyboard_try_getc();
        if (c >= 0) return (char)c;
        task_yield();
    }
}

int keyboard_init(void) {
    pic_unmask(1);
    return 0;
}

void keyboard_stats(u32 *fill, u32 *isr_total, u32 *calls, u32 *caps) {
    if (fill) *fill = (u32)((kbd_head - kbd_tail + (int)KBD_BUF_SIZE) % (int)KBD_BUF_SIZE);
    if (isr_total) *isr_total = kbd_isr_total;
    if (calls) *calls = kbd_getc_calls;
    if (caps) *caps = kbd_getc_caps;
}
