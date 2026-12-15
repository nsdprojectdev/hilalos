#include "usb.h"
#include "task.h"
#include "io.h"
#include "pmm.h"
#include "mouse.h"

extern void ser_puts(const char *);
extern void ser_hex(u64);
extern void ser_putc(char);

#define PCI_ADDR(b,d,f,o) (0x80000000u|((b)<<16)|((d)<<11)|((f)<<8)|((o)&0xFC))

static u32 pci_rd(u8 b, u8 d, u8 f, u8 o) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    return inl(0xCFC);
}

#define UHCI_CMD     0
#define UHCI_STS     2
#define UHCI_INTR    4
#define UHCI_FRNUM   6
#define UHCI_FLBASE  8
#define UHCI_SOF     0x0C
#define UHCI_PORTSC1 0x10
#define UHCI_PORTSC2 0x12

#define CMD_HCRESET 2
#define CMD_RS      1
#define CMD_CF      0x40
#define CMD_MAXP    0x80
#define PORTSC_CCS  1

typedef struct {
    u16 io_base;
    u8 bus, dev, func;
    u32 fl_page;
} uhci_t;

static uhci_t uhcis[8];
static int uhci_count;

static int probar(u8 b, u8 d) {
    u32 v = pci_rd(b, d, 0, 0);
    if (v == 0xFFFFFFFF) return -1;
    if ((v & 0xFFFF) == 0) return -1;
    if (d == 0 && (v & 0x800000)) return 1;
    return 0;
}

static void find_uhci(void) {
    uhci_count = 0;
    for (int b = 0; b < 256; b++)
        for (int d = 0; d < 32; d++) {
            int r = probar(b, d);
            if (r < 0) { if (d == 0) break; else continue; }
            for (int f = 0; f < 8; f++) {
                u32 vidpid = pci_rd(b, d, f, 0);
                if (vidpid == 0xFFFFFFFF || (vidpid & 0xFFFF) == 0) {
                    if (f == 0) break;
                    else continue;
                }
                u32 c = pci_rd(b, d, f, 8) >> 8;
                if ((c & 0xFFFFFF) == 0x0C0300) {
                    u32 bar0 = pci_rd(b, d, f, 0x20);
                    if (uhci_count < 8 && (bar0 & 1)) {
                        uhcis[uhci_count].io_base = bar0 & ~1;
                        uhcis[uhci_count].bus = b;
                        uhcis[uhci_count].dev = d;
                        uhcis[uhci_count].func = f;
                        uhci_count++;
                    }
                }
            }
        }
}

static void uhci_busy_us(uhci_t *u, int us) {
    for (int i = 0; i < us; i++) (void)inb(u->io_base + UHCI_STS);
}

static void uhci_wait_ms(uhci_t *u, int ms) {
    /* UHCI frame register advances once per frame (~1ms) in QEMU under
       both TCG and KVM; use it as a real-time reference. Frame counter
       is 11-bit, wraps every ~2048 ms. */
    u16 io = u->io_base + UHCI_FRNUM;
    u16 f0 = inw(io);
    u16 target = (u16)(ms & 0x7FF);
    if (!target) target = 1;
    u16 elapsed;
    int bail = 300000;
    do {
        elapsed = (u16)(inw(io) - f0) & 0x7FF;
        asm volatile("pause");
    } while (elapsed < target && --bail > 0);
}

/* reset the port; on success returns 0 and sets *ls (low-speed attached) */
static int uhci_port_reset(uhci_t *u, int port, int *ls) {
    extern void net_telem(const char *s);
    u16 io = u->io_base + UHCI_PORTSC1 + port * 2;
    u16 ps = inw(io);
    if (!(ps & 1)) return -1;                  /* nothing connected */
    if (ps & 4) {                              /* already enabled (BIOS legacy) - do not disturb */
        if (ls) *ls = (ps & 0x100) ? 1 : 0;
        net_telem("R5");
        return 0;
    }
    ser_puts("[usb] prst io="); ser_dec((u64)u->io_base);
    ser_puts(" ps0="); ser_hex(ps); ser_putc('\n');
    net_telem("R0");
    outw(io, 0x020A);                          /* RD signal, clear CSC/PEDC (no real reset: SMM-safe) */
    ps = inw(io);
    ser_puts("[usb] RD on ps="); ser_hex(ps); ser_putc('\n');
    uhci_wait_ms(u, 50);
    outw(io, 0x000A);                          /* clear CSC/PEDC */
    uhci_wait_ms(u, 50);
    ps = inw(io);
    ser_puts("[usb] RD off ps="); ser_hex(ps); ser_putc('\n');
    net_telem("R1");
    int w = 100;
    while (w-- > 0) {
        ps = inw(io);
        if ((w % 25) == 0) { ser_puts("[usb] poll ps="); ser_hex(ps); ser_putc('\n'); }
        if (ps & 4) break;                     /* PED set by HC (FS) */
        uhci_wait_ms(u, 2);
    }
    if (!(ps & 4)) {                           /* SW-enable (LS proven; try FS too) */
        outw(io, (u16)((ps & ~0x020Au) | 4));
        uhci_wait_ms(u, 5);
        ps = inw(io);
    }
    uhci_wait_ms(u, 10);                       /* reset recovery */
    if (ls) *ls = (ps & 0x100) ? 1 : 0;
    net_telem(((ps & 1) && (ps & 4)) ? "R2" : "R9");
    return ((ps & 1) && (ps & 4)) ? 0 : -1;    /* CCS + PED */
}

/* UHCI TD ctrl bits (QEMU hcd-uhci.c) */
#define TD_ACTIVE   (1u << 23)
#define TD_NAK      (1u << 19)
#define TD_STALL    (1u << 22)
#define TD_TIMEOUT  (1u << 18)
#define TD_CTRL_MASK 0x7FFu          /* actual length n-1 in ctrl */
#define TD_CTRL_CERR (3u << 27)      /* 3 retries before error */
#define TD_CTRL_LS   (1u << 26)      /* low-speed device */
#define TD_CTRL_SPD  (1u << 29)      /* short packet detect */

static void wait_td(volatile u32 *T, uhci_t *u, int *to, int ms) {
    u16 io = u->io_base + UHCI_FRNUM;
    u16 f0 = inw(io);
    u16 target = (u16)(ms & 0x7FF);
    int bail = 300000; /* bounded stall per transfer (dongle interrogate safety) */
    while (T[1] & TD_ACTIVE) {
        if (((u16)(inw(io) - f0) & 0x7FF) >= target) { *to = 1; break; }
        if (--bail <= 0) { *to = 1; break; }
        asm volatile("pause");
    }
}

static void uhci_schedule_rebuild(uhci_t *u);

static int uhci_ctrl(uhci_t *u, int addr, int ls, u8 bmrt, u8 breq, u16 wval, u16 widx,
                     u16 wlen, u8 *out_data) {
    {
        u16 cmd = inw(u->io_base + UHCI_CMD);
        u16 st = inw(u->io_base + UHCI_STS);
        if (!(cmd & CMD_RS) || (st & 0x40)) {
            outw(u->io_base + UHCI_STS, 0x3F);
            outw(u->io_base + UHCI_CMD, CMD_RS | CMD_CF | CMD_MAXP);
            uhci_busy_us(u, 1000);
        }
    }
    #define CTRL_MAXPKT   8
    #define CTRL_MAXDATA  16            /* 16 x 8 = 128 bytes max */
    if (wlen > CTRL_MAXPKT * CTRL_MAXDATA) wlen = CTRL_MAXPKT * CTRL_MAXDATA;
    int ndata = (wlen + CTRL_MAXPKT - 1) / CTRL_MAXPKT;

    u64 qh_page  = pmm_alloc();
    u64 td_page  = pmm_alloc();
    u64 buf_page = pmm_alloc();
    if (!qh_page || !td_page || !buf_page) return -1;
    volatile u32 *Q = (volatile u32*)(unsigned long long)qh_page;
    u8 *sp = (u8*)(unsigned long long)buf_page;          /* setup packet */
    u8 *dp = sp + 8;                                     /* OUT data */
    u8 *rp = sp + 8 + CTRL_MAXPKT * CTRL_MAXDATA;        /* IN data */

    u32 base = TD_ACTIVE | TD_CTRL_CERR | (ls ? TD_CTRL_LS : 0);

    sp[0] = bmrt; sp[1] = breq;
    sp[2] = wval & 0xFF; sp[3] = wval >> 8;
    sp[4] = widx & 0xFF; sp[5] = widx >> 8;
    sp[6] = wlen & 0xFF; sp[7] = wlen >> 8;
    if (!(bmrt & 0x80) && wlen && out_data)
        for (int i = 0; i < wlen; i++) dp[i] = out_data[i];

    Q[0] = 1;                       /* QH link: terminate */
    Q[1] = (u32)td_page;            /* QH element: first TD */
    Q[2] = Q[3] = Q[4] = Q[5] = 0;

    /* TD0: SETUP (DATA0), 8 bytes */
    {
        volatile u32 *t = (volatile u32*)(unsigned long long)td_page;
        t[0] = (u32)(td_page + 16);
        t[1] = base;
        t[2] = 0x2D | (addr << 8) | ((8 - 1) << 21);
        t[3] = (u32)buf_page;
    }
    /* data TDs: DATA1 first, alternate; short-packet detect for IN */
    for (int i = 0; i < ndata; i++) {
        int off = i * CTRL_MAXPKT;
        int len = wlen - off;
        if (len > CTRL_MAXPKT) len = CTRL_MAXPKT;
        volatile u32 *t = (volatile u32*)(unsigned long long)(td_page + 16 * (1 + i));
        t[0] = (u32)(td_page + 16 * (2 + i));
        t[1] = base | ((bmrt & 0x80) ? TD_CTRL_SPD : 0);
        t[2] = ((bmrt & 0x80) ? 0x69u : 0xE1u) | (addr << 8)
             | (((i & 1) ? 0u : 1u) << 19)
             | (((u32)(len - 1) & 0x7FF) << 21);
        t[3] = (u32)(bmrt & 0x80 ? (buf_page + 8 + CTRL_MAXPKT * CTRL_MAXDATA + off)
                                 : (buf_page + 8 + off));
    }
    /* status TD: opposite direction, DATA1, zero length = 0x7FF */
    {
        volatile u32 *t = (volatile u32*)(unsigned long long)(td_page + 16 * (1 + ndata));
        t[0] = 1;
        t[1] = base;
        t[2] = ((bmrt & 0x80) ? 0xE1u : 0x69u) | (addr << 8) | (1u << 19) | (0x7FFu << 21);
        t[3] = 0;
    }

    volatile u32 *flp = (volatile u32*)(unsigned long long)u->fl_page;
    for (int j = 0; j < 1024; j++) flp[j] = (u32)qh_page | 2;

    int fail = 0, got = 0;
    for (int i = 0; i < ndata && !fail; i++) {
        volatile u32 *t = (volatile u32*)(unsigned long long)(td_page + 16 * (1 + i));
        int retry = 3;
        while (retry-- > 0) {
            int to = 0;
            wait_td(t, u, &to, 500);
            if (to) { fail = 1; break; }
            u32 st = t[1];
            if (st & TD_NAK) { t[1] = (st & ~TD_NAK) | TD_ACTIVE; continue; }
            if (st & (TD_STALL | TD_TIMEOUT)) fail = 1;
            break;
        }
        if (fail) break;
        int explen = (int)(((t[2] >> 21) & 0x7FF) + 1);
        int act = (int)((t[1] & TD_CTRL_MASK) + 1);
        if (act > explen) act = explen;
        got += act;
        if (act < explen) {                     /* short packet: cancel rest */
            for (int j = i + 1; j < ndata; j++)
                *(volatile u32*)(unsigned long long)(td_page + 16 * (1 + j) + 4) = 0;
            break;
        }
    }
    if (!fail) {
        volatile u32 *s = (volatile u32*)(unsigned long long)(td_page + 16 * (1 + ndata));
        int retry = 3;
        while (retry-- > 0) {
            int to = 0;
            wait_td(s, u, &to, 500);
            if (to) { fail = 1; break; }
            u32 st = s[1];
            if (st & TD_NAK) { s[1] = (st & ~TD_NAK) | TD_ACTIVE; continue; }
            if (st & (TD_STALL | TD_TIMEOUT)) fail = 1;
            break;
        }
    }
    if (!fail && (bmrt & 0x80) && out_data)
        for (int i = 0; i < got && i < wlen; i++) out_data[i] = rp[i];

    uhci_schedule_rebuild(u);
    if (fail) {
        volatile u32 *t0 = (volatile u32*)(unsigned long long)td_page;
        u16 sts = inw(u->io_base + UHCI_STS);
        ser_puts("[usb] ctrl fail a="); ser_dec(addr);
        ser_puts(" req="); ser_hex(breq);
        ser_puts(" sts="); ser_hex(sts);
        ser_puts(" cmd="); ser_hex(inw(u->io_base + UHCI_CMD));
        ser_puts(" fl="); ser_hex(u->fl_page);
        ser_puts(" st="); ser_hex(t0[1]);
        for (int i = 0; i < ndata; i++) {
            volatile u32 *t = (volatile u32*)(unsigned long long)(td_page + 16 * (1 + i));
            ser_putc(' '); ser_hex(t[1]);
        }
        {
            volatile u32 *s = (volatile u32*)(unsigned long long)(td_page + 16 * (1 + ndata));
            ser_putc(' '); ser_hex(s[1]);
        }
        ser_putc('\n');
        if (sts & 0x04) outw(u->io_base + UHCI_STS, 0x04);   /* clear HCPERR */
        outw(u->io_base + UHCI_CMD, CMD_RS | CMD_CF);        /* keep HC running */
    }
    if (fail) return -1;
    return (bmrt & 0x80) ? got : (int)wlen;
}

typedef struct {
    u64 qh_page, td_page, buf_page;
    int addr, ep_num, max_pkt;
    u32 toggle;
    u32 base;
    int ready;
} uhci_intr_t;

static uhci_intr_t intr_q[4];
static int intr_count;

static void uhci_schedule_rebuild(uhci_t *u) {
    volatile u32 *flp = (volatile u32*)(unsigned long long)u->fl_page;
    u32 next = 1;
    for (int i = intr_count - 1; i >= 0; i--) {
        volatile u32 *Q = (volatile u32*)(unsigned long long)intr_q[i].qh_page;
        Q[0] = next;
        next = (u32)intr_q[i].qh_page | 2;
    }
    for (int j = 0; j < 1024; j++) flp[j] = next;
}

static int uhci_intr_start(uhci_t *u, int addr, int ls, int ep_num, int max_pkt, u8 *buf) {
    for (int i = 0; i < intr_count; i++)
        if (intr_q[i].addr == addr && intr_q[i].ep_num == ep_num)
            return 0;                        /* already polling this ep */
    if (intr_count >= 4) return -1;
    u64 qh  = (u64)pmm_alloc();
    u64 td  = (u64)pmm_alloc();
    u64 bp  = (u64)pmm_alloc();
    if (!qh || !td || !bp) return -1;
    volatile u32 *Q = (volatile u32*)(unsigned long long)qh;
    volatile u32 *T = (volatile u32*)(unsigned long long)td;
    u32 base = TD_ACTIVE | TD_CTRL_CERR | TD_CTRL_SPD | (ls ? TD_CTRL_LS : 0);
    Q[0] = 1; Q[1] = (u32)td; Q[2] = Q[3] = Q[4] = Q[5] = 0;
    T[0] = 1;
    T[1] = base;
    T[2] = 0x69 | (addr << 8) | (ep_num << 15) | (0 << 19)
         | (((max_pkt - 1) & 0x7FF) << 21);            /* IN token, DATA0 */
    T[3] = (u32)bp;
    uhci_schedule_rebuild(u);   /* chain QH + point frames at head */
    intr_q[intr_count].qh_page = qh; intr_q[intr_count].td_page = td;
    intr_q[intr_count].buf_page = bp; intr_q[intr_count].addr = addr;
    intr_q[intr_count].ep_num = ep_num;
    intr_q[intr_count].max_pkt = max_pkt; intr_q[intr_count].toggle = 0;
    intr_q[intr_count].base = base;
    intr_q[intr_count].ready = 1;
    (void)buf;
    intr_count++;
    return 0;
}

int usb_intr_poll(u8 *out, int out_len) {
    for (int i = 0; i < intr_count; i++) {
        uhci_intr_t *q = &intr_q[i];
        volatile u32 *T = (volatile u32*)(unsigned long long)q->td_page;
        if (T[1] & TD_ACTIVE) continue;                      /* still active: no data */
        int err = T[1] & (TD_NAK | TD_STALL | TD_TIMEOUT);
        int len = (T[1] & TD_CTRL_MASK) + 1;
        if (len > out_len) len = out_len;
        u8 *src = (u8*)(unsigned long long)q->buf_page;
        if (!err && len) for (int j = 0; j < len; j++) out[j] = src[j];
        /* Hardware advanced QH element to TD link (terminate) on
         * completion: reset element to this TD before reactivating,
         * and update the token before setting ACTIVE. */
        { volatile u32 *Q = (volatile u32*)(unsigned long long)q->qh_page;
          Q[1] = (u32)q->td_page; }
        if (!err) q->toggle ^= 1; /* flip only on successful DATA */
        T[2] = 0x69 | (q->addr << 8) | (q->ep_num << 15) | (q->toggle << 19)
             | (((q->max_pkt - 1) & 0x7FF) << 21);
        T[1] = q->base;
        (void)err;
        return err ? -1 : len;
    }
    return 0;
}

int usb_intr_poll_addr(int addr, int ep_num, u8 *out, int out_len) {
    for (int i = 0; i < intr_count; i++) {
        uhci_intr_t *q = &intr_q[i];
        if (q->addr != addr || q->ep_num != ep_num) continue;
        volatile u32 *T = (volatile u32*)(unsigned long long)q->td_page;
        if (T[1] & TD_ACTIVE) return 0;
        int err = T[1] & (TD_NAK | TD_STALL | TD_TIMEOUT);
        int len = (T[1] & TD_CTRL_MASK) + 1;
        if (len > out_len) len = out_len;
        u8 *src = (u8*)(unsigned long long)q->buf_page;
        if (!err && len) for (int j = 0; j < len; j++) out[j] = src[j];
        { volatile u32 *Q = (volatile u32*)(unsigned long long)q->qh_page;
          Q[1] = (u32)q->td_page; }
        if (!err) q->toggle ^= 1; /* flip only on successful DATA */
        T[2] = 0x69 | (q->addr << 8) | (q->ep_num << 15) | (q->toggle << 19)
             | (((q->max_pkt - 1) & 0x7FF) << 21);
        T[1] = q->base;
        return err ? -1 : len;
    }
    return 0;
}

int usb_intr_start_first(int addr, int ep_num, int max_pkt) {
    if (uhci_count == 0) return -1;
    return uhci_intr_start(&uhcis[0], addr, 0, ep_num, max_pkt, 0);
}

static int next_addr = 1;

static void walk_hub(uhci_t *u, int hubaddr, int max_addr);

/* ---- USB HID boot keyboard ---- */
static int hid_kbd_addr = -1, hid_kbd_ep = 1, hid_kbd_max = 8;
#define HID_KBD_MAX 4
struct hid_kbd_entry { int addr; int ep; int max; u8 prev[8]; u8 prevmod; };
static struct hid_kbd_entry hid_kbds[HID_KBD_MAX];
static int hid_kbd_count;
static int hid_mouse_addr = -1, hid_mouse_ep = 2, hid_mouse_max = 4;
static u32 hid_mouse_pkts;
static u32 hid_mouse_polls;
u32 usb_mouse_dbg(u32 *pkts, u32 *polls) {
    if (pkts) *pkts = hid_mouse_pkts;
    if (polls) *polls = hid_mouse_polls;
    return (u32)hid_mouse_addr;
}
volatile u32 kbd_usb_puts;
volatile u32 hid_kbd_reports;
u8 hid_kbd_lastrep[8];
static void kbd_put(u8 sc) {
    extern void keyboard_isr(u8 scancode);
    kbd_usb_puts++;
    keyboard_isr(sc);
}
static u8 hid_map(u8 u) {
    if (u >= 0x04 && u <= 0x1D) {
        static const u8 m[] = {
            0x1E,0x30,0x2E,0x20,0x12,0x21,0x22,0x23,0x17,0x24,
            0x25,0x26,0x32,0x31,0x18,0x19,0x10,0x13,0x1F,0x14,
            0x16,0x2F,0x11,0x2D,0x15,0x2C
        };
        return m[u - 0x04];
    }
    switch (u) {
        case 0x1E: return 0x02; case 0x1F: return 0x03;
        case 0x20: return 0x04; case 0x21: return 0x05;
        case 0x22: return 0x06; case 0x23: return 0x07;
        case 0x24: return 0x08; case 0x25: return 0x09;
        case 0x26: return 0x0A; case 0x27: return 0x0B;
        case 0x28: return 0x1C; case 0x29: return 0x01;
        case 0x2A: return 0x0E; case 0x2B: return 0x0F;
        case 0x2C: return 0x39; case 0x2D: return 0x0C;
        case 0x2E: return 0x0D; case 0x2F: return 0x1A;
        case 0x30: return 0x1B; case 0x31: return 0x2B;
        case 0x33: return 0x27; case 0x34: return 0x28;
        case 0x35: return 0x29; case 0x36: return 0x33;
        case 0x37: return 0x34; case 0x38: return 0x35;
        case 0x39: return 0x3A;
        case 0x3A: return 0x3B; case 0x3B: return 0x3C;
        case 0x3C: return 0x3D; case 0x3D: return 0x3E;
        case 0x3E: return 0x3F; case 0x3F: return 0x40;
        case 0x40: return 0x41; case 0x41: return 0x42;
        case 0x42: return 0x43; case 0x43: return 0x44;
        case 0x44: return 0x57; case 0x45: return 0x58;
        default: return 0;
    }
}
static void hid_handle_kbd(int idx, const u8 *r) {
    struct hid_kbd_entry *kb = &hid_kbds[idx];
    static const u8 modsc[6] = {0x1D, 0x2A, 0x38, 0x1D, 0x2A, 0x38};
    static const u8 modbit[6] = {0, 1, 2, 4, 5, 6};
    int i, k, j;
    for (i = 0; i < 6; i++) {
        int was = (kb->prevmod >> modbit[i]) & 1;
        int is = (r[0] >> modbit[i]) & 1;
        if (is && !was) kbd_put(modsc[i]);
        if (!is && was) kbd_put(modsc[i] | 0x80);
    }
    kb->prevmod = r[0];
    for (k = 2; k < 8; k++) {
        u8 cur = r[k];
        int was = 0;
        for (j = 2; j < 8; j++)
            if (kb->prev[j] == cur && cur) { was = 1; break; }
        if (cur && !was) {
            if (cur == 0x4F || cur == 0x50 || cur == 0x51 || cur == 0x52) {
                u8 ps2 = (cur == 0x4F) ? 0x4D : (cur == 0x50) ? 0x4B :
                          (cur == 0x51) ? 0x50 : 0x48;
                kbd_put(0xE0); kbd_put(ps2);
            } else if (cur == 0x4C) {
                kbd_put(0xE0); kbd_put(0x53);
            } else {
                u8 sc = hid_map(cur);
                if (sc) kbd_put(sc);
            }
        }
    }
    for (k = 2; k < 8; k++) {
        u8 old = kb->prev[k];
        int still;
        if (!old) continue;
        still = 0;
        for (j = 2; j < 8; j++)
            if (r[j] == old) { still = 1; break; }
        if (!still) {
            if (old == 0x4F || old == 0x50 || old == 0x51 || old == 0x52) {
                u8 ps2 = (old == 0x4F) ? 0x4D : (old == 0x50) ? 0x4B :
                          (old == 0x51) ? 0x50 : 0x48;
                kbd_put(0xE0); kbd_put(ps2 | 0x80);
            } else if (old == 0x4C) {
                kbd_put(0xE0); kbd_put(0x53 | 0x80);
            } else {
                u8 sc = hid_map(old);
                if (sc) kbd_put(sc | 0x80);
            }
        }
    }
    for (k = 0; k < 8; k++) kb->prev[k] = r[k];
}
static void usb_kbd_task(void) {
    u8 rep[16];
    { static int once; if (!once) { once = 1; ser_puts("[usb] kbd task alive\n"); } }
    for (;;) {
        for (int i = 0; i < hid_kbd_count; i++) {
            int n = usb_intr_poll_addr(hid_kbds[i].addr, hid_kbds[i].ep, rep, sizeof(rep));
            if (n >= 8) {
                hid_kbd_reports++;
                for (int b = 0; b < 8; b++) hid_kbd_lastrep[b] = rep[b];
                hid_handle_kbd(i, rep);
            }
        }
        task_yield();
    }
}
static void usb_mouse_task(void) {
    u8 rep[8];
    for (;;) {
        if (hid_mouse_addr >= 0) {
            hid_mouse_polls++;
            int n = usb_intr_poll_addr(hid_mouse_addr, hid_mouse_ep, rep, sizeof(rep));
            if (n >= 3) {
                int dx = (rep[1] & 0x80) ? (int)rep[1] - 256 : (int)rep[1];
                int dy = (rep[2] & 0x80) ? (int)rep[2] - 256 : (int)rep[2];
                mouse_usb_input(rep[0], dx, dy);
                hid_mouse_pkts++;
            }
        }
        task_yield();
    }
}


static void interrogate(uhci_t *u, int addr, int ls, int max_addr) {
    extern void net_telem(const char *s);
    u8 desc[132];
    net_telem("Q0");
    int r = uhci_ctrl(u, 0, ls, 0x00, 0x05, addr, 0, 0, 0);       /* SET_ADDRESS */
    uhci_wait_ms(u, 5);                                          /* 2ms+ recovery */
    net_telem("Q1");
    int len = uhci_ctrl(u, addr, ls, 0x80, 0x06, 0x0100, 0, 18, desc);
    net_telem("Q2");
    if (r != 0 || len < 8) {
        ser_puts("[usb] ef\n");
        return;
    }
    int devclass = desc[4];
    ser_puts("[usb] dev\n"); (void)devclass;
    u8 hdr[16];
    int hl = uhci_ctrl(u, addr, ls, 0x80, 0x06, 0x0200, 0, 9, hdr);
    if (hl < 9) {
        ser_puts("[usb] cf\n");
        return;
    }
    int tot = hdr[2] | (hdr[3] << 8);
    if (tot > (int)sizeof(desc)) tot = sizeof(desc);
    int clen = uhci_ctrl(u, addr, ls, 0x80, 0x06, 0x0200, 0, (u16)tot, desc);
    if (clen < 9) {
        ser_puts("[usb] cf\n");
        return;
    }
    ser_puts("[usb] cfg ok\n"); (void)clen;
    net_telem("Q4");
    uhci_ctrl(u, addr, ls, 0x00, 0x09, 1, 0, 0, 0);   /* SET_CONFIGURATION 1 */
    net_telem("Q5");
    int ifclass = -1, ifproto = -1, ifnum = 0;
    for (int j = 0; j + 1 < clen; ) {
        u8 bl = desc[j];
        u8 bt = desc[j + 1];
        if (bl < 2 || j + bl > clen) break;
        if (bt == 4 && bl >= 9) {
            ifnum = desc[j + 2];
            ifclass = desc[j + 5];
            ifproto = desc[j + 7];
        }
        if (bt == 5 && bl >= 7) {
            u8 epaddr = desc[j + 2];
            u8 bmAttr = desc[j + 3];
            u16 mps = desc[j + 4] | (desc[j + 5] << 8);
            if ((bmAttr & 0x03) == 3 && (epaddr & 0x80)) {
                uhci_intr_start(u, addr, ls, epaddr & 0x0F, mps, 0);
                if (ifclass == 3 && ifproto == 2) {
                    uhci_ctrl(u, addr, ls, 0x21, 0x0B, 0, ifnum, 0, 0);
                    uhci_ctrl(u, addr, ls, 0x21, 0x0A, 0, ifnum, 0, 0);
                    hid_mouse_addr = addr;
                    hid_mouse_ep = epaddr & 0x0F;
                    hid_mouse_max = mps;
                    ser_puts("[usb] HID mouse\n");
                }
                if (ifclass == 3 && ifproto == 1) {
                    uhci_ctrl(u, addr, ls, 0x21, 0x0B, 0, ifnum, 0, 0);
                    uhci_ctrl(u, addr, ls, 0x21, 0x0A, 0, ifnum, 0, 0);
                    {
                        int dup = 0;
                        for (int i = 0; i < hid_kbd_count; i++)
                            if (hid_kbds[i].addr == addr && hid_kbds[i].ep == (epaddr & 0x0F)) dup = 1;
                        if (!dup && hid_kbd_count < HID_KBD_MAX) {
                            hid_kbds[hid_kbd_count].addr = addr;
                            hid_kbds[hid_kbd_count].ep = epaddr & 0x0F;
                            hid_kbds[hid_kbd_count].max = mps;
                            hid_kbd_count++;
                        }
                        if (hid_kbd_count > 0) {
                            hid_kbd_addr = hid_kbds[0].addr;
                            hid_kbd_ep = hid_kbds[0].ep;
                            hid_kbd_max = hid_kbds[0].max;
                        }
                    }
                    ser_puts("[usb] HID keyboard\n");
                }
            }
        }
        j += bl;
    }
    if (devclass == 9) walk_hub(u, addr, max_addr);
}

/* set/clear a port feature on hub port p (1-based) */
static void hub_feature(uhci_t *u, int hubaddr, int clear, int feat, int port) {
    uhci_ctrl(u, hubaddr, 0, 0x23, clear ? 0x01 : 0x03, feat, port, 0, 0);
}

static u16 hub_port_status(uhci_t *u, int hubaddr, int port) {
    u16 st = 0;
    uhci_ctrl(u, hubaddr, 0, 0xA3, 0x00, 0, port, 2, (u8*)&st);
    return st;
}

static void walk_hub(uhci_t *u, int hubaddr, int max_addr) {
    u8 hd[8];
    if (uhci_ctrl(u, hubaddr, 0, 0xA0, 0x06, 0x2900, 0, 8, hd) < 7) {
        ser_puts("[hub] df\n");
        return;
    }
    int nports = hd[2];
    for (int p = 1; p <= nports && next_addr <= max_addr; p++) {
        hub_feature(u, hubaddr, 0, 8, p);             /* PORT_POWER */
        uhci_wait_ms(u, 20);
        u16 s = hub_port_status(u, hubaddr, p);
        if (!(s & 1)) continue;                       /* not connected */
        hub_feature(u, hubaddr, 0, 4, p);             /* PORT_RESET */
        uhci_wait_ms(u, 50);
        s = hub_port_status(u, hubaddr, p);
        int ls = (s & 0x200) ? 1 : 0;                 /* low-speed attached */
        int addr = next_addr++;
        if (addr > max_addr) break;
        ser_puts("[hub] dev\n");
        interrogate(u, addr, ls, max_addr);
    }
}


static volatile int usb_off = 1; /* boot-time init exceeds WDT boot margin; enable via usbtest cmd */
int usb_init(void) {
    if (usb_off) { ser_puts("[usb] disabled (TP)\n"); return -1; }
    ser_puts("[usb] init (UHCI + HID)\n");
    find_uhci();
    for (int i = 0; i < uhci_count; i++) {
        uhci_t *u = &uhcis[i];
        outw(u->io_base + UHCI_CMD, CMD_HCRESET);
        int t = 100000;
        while (t-- && (inw(u->io_base + UHCI_CMD) & CMD_HCRESET))
            (void)inb(u->io_base + UHCI_STS);
        uhci_busy_us(u, 2000);
        u64 fl = (u64)pmm_alloc();
        if (!fl) continue;
        u->fl_page = (u32)fl;
        for (int j = 0; j < 1024; j++)
            *(u32*)(unsigned long long)(fl + j*4) = 1;
        outl(u->io_base + UHCI_FLBASE, u->fl_page);
        outw(u->io_base + UHCI_SOF, 0x40);
        outw(u->io_base + UHCI_STS, 0x3F);
        outw(u->io_base + UHCI_CMD, CMD_RS | CMD_CF | CMD_MAXP);
        int run = 0;
        for (int i = 0; i < 50; i++) {
            if (!(inw(u->io_base + UHCI_STS) & 0x40)) { run = 1; break; }
            outw(u->io_base + UHCI_STS, 0x3F);
            outw(u->io_base + UHCI_CMD, CMD_RS | CMD_CF | CMD_MAXP);
            uhci_busy_us(u, 1000);
        }
        ser_puts("[usb] hc ok fl="); ser_hex(u->fl_page);
        ser_puts(run ? " run\n" : " HALT\n");
        for (int p = 0; p < 2; p++) {
            u16 ps = inw(u->io_base + UHCI_PORTSC1 + p * 2);
            (void)p; (void)ps;
        }
        for (int p = 0; p < 2; p++) {
            int ls = 0;
            if (uhci_port_reset(u, p, &ls)) {
                ser_puts("[usb] rf\n");
                continue;
            }
            int addr = next_addr++;
            interrogate(u, addr, ls, 8);
        }
    }
    /* EHCI skipped: BAR reads FF on TP and ownership handoff disrupts BIOS KB emulation. */
    usb_hid_start();
    return 0;
}

int usb_count(void) {
    return uhci_count;
}

void usb_set_off(int v) {
    usb_off = v;
}

void usb_report(void) {
    ser_puts("[usb] controllers: "); ser_dec(uhci_count); ser_putc('\n');
    for (int i = 0; i < uhci_count; i++) {
        for (int p = 0; p < 2; p++) {
            u16 ps = inw(uhcis[i].io_base + UHCI_PORTSC1 + p * 2);
            ser_puts("  hc"); ser_dec(i);
            ser_puts(" p"); ser_dec(p); ser_puts(": ");
            ser_hex(ps);
            if (!(ps & 1)) ser_puts(" -");
            else if ((ps & 4) && (ps & 0x100)) ser_puts(" LS up");
            else if (ps & 4) ser_puts(" FS up");
            else ser_puts(" conn (no ped)");
            ser_putc('\n');
        }
    }
    ser_puts("  kbd addr="); ser_dec(hid_kbd_addr);
    ser_puts(" mouse addr="); ser_dec(hid_mouse_addr);
    {
        u32 pk = 0, po = 0;
        u32 a = usb_mouse_dbg(&pk, &po);
        ser_puts(" mpolls="); ser_dec(po);
        ser_puts(" mpkts="); ser_dec(pk);
        (void)a;
    }
    ser_putc('\n');
    ehci_report();
}

void usb_hid_start(void) {
    static int kbd_started, mouse_started;
    if (hid_kbd_count > 0 && !kbd_started) {
        kbd_started = 1;
        void *t = (void *)task_create(usb_kbd_task);
        ser_puts("[usb] kbd task=");
        ser_hex((u64)t);
        ser_putc('\n');
    }
    if (hid_mouse_addr >= 0 && !mouse_started) {
        mouse_started = 1;
        void *t = (void *)task_create(usb_mouse_task);
        ser_puts("[usb] mouse task=");
        ser_hex((u64)t);
        ser_putc('\n');
    }
}
