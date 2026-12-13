#include "usb.h"
#include "task.h"
#include "io.h"
#include "pmm.h"
#include "paging.h"
#include "mouse.h"

extern void ser_puts(const char *);
extern void ser_hex(u64);
extern void ser_putc(char);
extern void ser_dec(u64);
extern u64 isr_get_tick(void);
extern void mouse_usb_input(unsigned char buttons, int dx, int dy);

#define PCI_ADDR(b,d,f,o) (0x80000000u|((b)<<16)|((d)<<11)|((f)<<8)|((o)&0xFC))
static u32 pci_rd(u8 b, u8 d, u8 f, u8 o) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    return inl(0xCFC);
}
static void pci_wr(u8 b, u8 d, u8 f, u8 o, u32 v) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    outl(0xCFC, v);
}
static void pci_wr8(u8 b, u8 d, u8 f, u8 o, u8 v) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    outb(0xCFC + (o & 3), v);
}
static void io_delay(int us);
static void pci_mem_on(u8 b, u8 d, u8 f) {
    u32 cmd = pci_rd(b, d, f, 4);
    if (cmd == 0xFFFFFFFFu) return;
    if (!(cmd & 0x6)) pci_wr(b, d, f, 4, cmd | 0x6);
    ser_puts("[pm] cmd="); ser_hex(cmd);
    u32 pm = pci_rd(b, d, f, 0x34) & 0xFC;
    ser_puts(" ptr="); ser_hex(pm);
    for (int i = 0; pm >= 0x40 && i < 8; i++) {
        u32 cap = pci_rd(b, d, f, (u8)pm);
        if ((cap & 0xFF) == 1) {
            u32 csr = pci_rd(b, d, f, (u8)(pm + 4));
            ser_puts(" csr="); ser_hex(csr);
            if ((csr & 3) != 0) {
                pci_wr(b, d, f, (u8)(pm + 4), csr & ~3u);
                io_delay(10000);
                ser_puts(" d0="); ser_hex(pci_rd(b, d, f, (u8)(pm + 4)));
            }
            break;
        }
        pm = (cap >> 8) & 0xFC;
    }
    ser_putc('\n');
    io_delay(1000);
}

#define O_USBCMD    0x00
#define O_USBSTS    0x04
#define O_USBINTR   0x08
#define O_FRINDEX   0x0C
#define O_CTRLDSSEG 0x10
#define O_PERIODIC  0x14
#define O_ASYNC     0x18
#define O_CONFIG    0x40
#define O_PORTSC    0x44

#define C_RS       1
#define C_HCRESET  2
#define C_PSE      (1u << 4)
#define C_ASE      (1u << 5)

#define S_INT      (1u << 0)
#define S_ERRINT   (1u << 1)
#define S_PCD      (1u << 2)
#define S_HALT     (1u << 12)
#define S_ASS      (1u << 15)

#define P_CCS      (1u << 0)
#define P_CSC      (1u << 1)
#define P_PED      (1u << 2)
#define P_PEDC     (1u << 3)
#define P_OCC      (1u << 5)
#define P_PRESET   (1u << 8)
#define P_POWER    (1u << 12)
#define P_OWNER    (1u << 13)
#define P_RWC      (P_CSC | P_PEDC | P_OCC)

#define Q_ACTIVE   (1u << 7)
#define Q_HALT     (1u << 6)
#define Q_DBERR    (1u << 5)
#define Q_BABBLE   (1u << 4)
#define Q_XERR     (1u << 3)
#define Q_PID_OUT  0
#define Q_PID_IN   1
#define Q_PID_SETUP 2

static u32 mmio;
static u32 op;
static int nports;
static int ehci_ok;
static u32 fl_page;
static u32 ctrl_qh, ctrl_qtd, ctrl_setup, ctrl_data;
static u32 intr_qh, intr_qtd, intr_buf;
static int mouse_addr = -1, mouse_ep, mouse_max;
static u32 mouse_toggle, mouse_polls, mouse_pkts;
static int mouse_task_started;
static int naddr = 1;

static u32 rdm(u32 off) { return *(volatile u32*)(unsigned long long)(mmio + off); }
static void wrm(u32 off, u32 v) { *(volatile u32*)(unsigned long long)(mmio + off) = v; }
static u32 rdop(u32 off) { return rdm(op + off); }
static void wrop(u32 off, u32 v) { wrm(op + off, v); }

static void io_delay(int us) {
    for (int i = 0; i < us; i++) (void)inb(0x80);
}

static u32 qtok(int pid, int toggle, int cerr, int bytes, int active) {
    u32 t = ((u32)(bytes & 0x7FFF) << 16) | ((u32)(cerr & 3) << 10) | ((u32)(pid & 3) << 8);
    if (toggle) t |= 1u << 31;
    if (active) t |= Q_ACTIVE;
    return t;
}

static void qtd_set(u32 qd, u32 next, u32 alt, u32 tok, u32 buf) {
    volatile u32 *p = (volatile u32*)(unsigned long long)qd;
    p[0] = next;
    p[1] = alt;
    p[2] = tok;
    p[3] = buf;
    p[4] = 0;
    p[5] = 0;
    p[6] = 0;
    p[7] = 0;
}

static u32 qh_epchar(int addr, int ep, int hs, int mplen, int ctrl, int head) {
    u32 v = ((u32)(addr & 0x7F)) | ((u32)(ep & 0xF) << 8) |
            ((u32)(hs ? 2 : 0) << 12) | ((u32)(mplen & 0x7FF) << 16);
    if (head) v |= 1u << 15;
    if (ctrl) v |= 1u << 27;
    v |= (u32)8 << 28;
    return v;
}

static void qh_set(u32 qd, u32 next, u32 epchar, u32 epcap, u32 first_qtd) {
    volatile u32 *Q = (volatile u32*)(unsigned long long)qd;
    Q[0] = next;
    Q[1] = epchar;
    Q[2] = epcap;
    Q[3] = 0;
    Q[4] = first_qtd;
    Q[5] = 1;
    Q[6] = 0;
    Q[7] = 0;
    Q[8] = 0;
    Q[9] = 0;
    Q[10] = 0;
    Q[11] = 0;
}

static void ehci_async_point(u32 qh) {
    u32 cmd = rdop(O_USBCMD);
    wrop(O_USBCMD, cmd & ~C_ASE);
    for (int i = 0; i < 1000; i++) {
        if (!(rdop(O_USBSTS) & S_ASS)) break;
        io_delay(10);
    }
    wrop(O_ASYNC, qh & ~0x1Fu);
    wrop(O_USBSTS, 0x3F);
    wrop(O_USBCMD, (cmd & ~C_ASE) | C_ASE | C_RS);
}

static int wait_qtd(u32 qd, int ms) {
    u64 t0 = isr_get_tick();
    while (*(volatile u32*)(unsigned long long)(qd + 8) & Q_ACTIVE) {
        if (isr_get_tick() - t0 >= (u64)ms) return -1;
    }
    return 0;
}

static int ehci_ctrl(int addr, int bmrt, int breq, int wval, int widx, int wlen, u8 *data) {
    int in = (bmrt & 0x80) != 0;
    u8 *sp = (u8*)(unsigned long long)ctrl_setup;
    sp[0] = (u8)bmrt; sp[1] = (u8)breq;
    sp[2] = (u8)wval; sp[3] = (u8)(wval >> 8);
    sp[4] = (u8)widx; sp[5] = (u8)(widx >> 8);
    sp[6] = (u8)wlen; sp[7] = (u8)(wlen >> 8);
    if (!in && wlen && data) {
        u8 *dp = (u8*)(unsigned long long)ctrl_data;
        for (int i = 0; i < wlen; i++) dp[i] = data[i];
    }

    u32 t0 = ctrl_qtd;
    u32 t1 = ctrl_qtd + 0x20;
    u32 t2 = ctrl_qtd + 0x40;
    u32 dbuf = ctrl_data;

    if (wlen) {
        qtd_set(t0, t1, 1, qtok(Q_PID_SETUP, 0, 3, 8, 1), ctrl_setup);
        qtd_set(t1, t2, 1, qtok(in ? Q_PID_IN : Q_PID_OUT, 1, 3, wlen, 1), dbuf);
        qtd_set(t2, 1, 1, qtok(in ? Q_PID_OUT : Q_PID_IN, 1, 3, 0, 1), 0);
    } else {
        qtd_set(t0, t1, 1, qtok(Q_PID_SETUP, 0, 3, 8, 1), ctrl_setup);
        qtd_set(t1, 1, 1, qtok(in ? Q_PID_OUT : Q_PID_IN, 1, 3, 0, 1), 0);
    }

    qh_set(ctrl_qh, (ctrl_qh & ~0x1Fu) | 1, qh_epchar(addr, 0, 1, 64, 1, 1), 0, t0);
    asm volatile("mfence" ::: "memory");

    ehci_async_point(ctrl_qh);

    u32 last = wlen ? t2 : t1;
    int to = wait_qtd(last, 200);
    u32 tok = *(volatile u32*)(unsigned long long)(last + 8);
    wrop(O_USBCMD, rdop(O_USBCMD) & ~C_ASE);

    int err = 0;
    if (to || (tok & (Q_HALT | Q_XERR | Q_BABBLE | Q_DBERR))) err = 1;
    if (!wlen) return err ? -1 : 0;

    u32 dtok = *(volatile u32*)(unsigned long long)(t1 + 8);
    if (dtok & (Q_HALT | Q_XERR | Q_BABBLE | Q_DBERR)) err = 1;
    int rem = (int)((dtok >> 16) & 0x7FFF);
    int got = wlen - rem;
    if (got < 0) got = 0;
    if (got > wlen) got = wlen;
    if (err) return -1;
    if (in && data) {
        u8 *dp = (u8*)(unsigned long long)ctrl_data;
        for (int i = 0; i < got; i++) data[i] = dp[i];
    }
    return got;
}

static void ehci_intr_arm(void) {
    u32 cmd = rdop(O_USBCMD);
    wrop(O_USBCMD, cmd & ~C_PSE);
    for (int i = 0; i < 1000; i++) {
        if (!(rdop(O_USBSTS) & (1u << 14))) break;
        io_delay(10);
    }
    qtd_set(intr_qtd, 1, 1,
            qtok(Q_PID_IN, (int)(mouse_toggle & 1), 3, mouse_max, 1), intr_buf);
    qh_set(intr_qh, (intr_qh & ~0x1Fu) | 1,
           qh_epchar(mouse_addr, mouse_ep, 1, mouse_max, 0, 0), 0, intr_qtd);
    asm volatile("mfence" ::: "memory");
    wrop(O_PERIODIC, fl_page);
    wrop(O_USBSTS, 0x3F);
    wrop(O_USBCMD, (cmd & ~C_PSE) | C_PSE | C_RS);
}

int ehci_mouse_present(void) { return ehci_ok && mouse_addr >= 0; }

int ehci_mouse_poll(u8 *out, int out_len) {
    if (!ehci_mouse_present()) return 0;
    mouse_polls++;
    volatile u32 *t = (volatile u32*)(unsigned long long)intr_qtd;
    if (t[2] & Q_ACTIVE) return 0;
    u32 tok = t[2];
    int err = (tok & (Q_HALT | Q_XERR | Q_BABBLE | Q_DBERR)) != 0;
    int rem = (int)((tok >> 16) & 0x7FFF);
    int len = mouse_max - rem;
    if (len < 0) len = 0;
    if (len > out_len) len = out_len;
    if (!err && len) {
        u8 *src = (u8*)(unsigned long long)intr_buf;
        for (int i = 0; i < len; i++) out[i] = src[i];
    }
    mouse_toggle ^= 1;
    ehci_intr_arm();
    return err ? -1 : len;
}

static void ehci_mouse_task(void) {
    u8 rep[16];
    for (;;) {
        int n = ehci_mouse_poll(rep, sizeof(rep));
        if (n >= 3) {
            int dx = (rep[1] & 0x80) ? (int)rep[1] - 256 : (int)rep[1];
            int dy = (rep[2] & 0x80) ? (int)rep[2] - 256 : (int)rep[2];
            mouse_usb_input(rep[0], dx, dy);
            mouse_pkts++;
        }
        task_yield();
    }
}

static int port_reset(int p) {
    u32 off = O_PORTSC + 4u * (u32)p;
    u32 ps = rdop(off);
    if (!(ps & P_CCS)) return -1;
    wrop(off, (ps & ~P_RWC) | P_PRESET);
    io_delay(50000);
    ps = rdop(off);
    wrop(off, (ps & ~(P_RWC | P_PRESET)) | P_CSC | P_PEDC);
    for (int i = 0; i < 20; i++) {
        io_delay(1000);
        if (!(rdop(off) & P_PRESET)) break;
    }
    for (int i = 0; i < 20; i++) {
        ps = rdop(off);
        if (ps & P_PED) return 0;
        if (ps & P_OWNER) return -1;
        io_delay(1000);
    }
    return -1;
}

static void interrogate(int addr, int max_addr) {
    u8 desc[136];
    int len = ehci_ctrl(addr, 0x80, 0x06, 0x0100, 0, 18, desc);
    if (len < 8) {
        ser_puts("[ehci] ef\n");
        return;
    }
    int devclass = desc[4];
    ser_puts("[ehci] dev\n");
    u8 hdr[16];
    int hl = ehci_ctrl(addr, 0x80, 0x06, 0x0200, 0, 9, hdr);
    if (hl < 9) {
        ser_puts("[ehci] cf\n");
        return;
    }
    int tot = hdr[2] | (hdr[3] << 8);
    if (tot > (int)sizeof(desc)) tot = sizeof(desc);
    int clen = ehci_ctrl(addr, 0x80, 0x06, 0x0200, 0, (u16)tot, desc);
    if (clen < 9) {
        ser_puts("[ehci] cf\n");
        return;
    }
    ser_puts("[ehci] cfg ok\n");
    ehci_ctrl(addr, 0x00, 0x09, 1, 0, 0, 0);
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
                if (ifclass == 3 && ifproto != 1 && mouse_addr < 0) {
                    ehci_ctrl(addr, 0x21, 0x0B, 0, ifnum, 0, 0);
                    ehci_ctrl(addr, 0x21, 0x0A, 0, ifnum, 0, 0);
                    mouse_addr = addr;
                    mouse_ep = epaddr & 0x0F;
                    mouse_max = mps & 0x7FF;
                    if (mouse_max < 3) mouse_max = 8;
                    if (mouse_max > 16) mouse_max = 16;
                    ser_puts("[ehci] HID mouse ep=");
                    ser_dec(mouse_ep);
                    ser_puts(" max=");
                    ser_dec(mouse_max);
                    ser_putc('\n');
                }
            }
        }
        j += bl;
    }
    (void)devclass; (void)max_addr;
}

int ehci_init(void) {
    if (ehci_ok) return 0;
    mmio = 0;
    int fb = -1, fd = -1, ff = -1;
    for (int b = 0; b < 256 && !mmio; b++) {
        for (int d = 0; d < 32 && !mmio; d++) {
            for (int f = 0; f < 8 && !mmio; f++) {
                u32 vidpid = pci_rd(b, d, f, 0);
                if (vidpid == 0xFFFFFFFF || (vidpid & 0xFFFF) == 0) {
                    if (f == 0) break;
                    continue;
                }
                u32 c = pci_rd(b, d, f, 8) >> 8;
                if ((c & 0xFFFFFF) != 0x0C0320) continue;
                u32 bar = pci_rd(b, d, f, 0x10);
                if (bar & 1) continue;
                mmio = bar & ~0xFu;
                fb = b; fd = d; ff = f;
                pci_mem_on((u8)b, (u8)d, (u8)f);
                /* Wake from D3cold/D3hot if present: walk caps to PM (id 01),
                   clear powerstate bits (D0). MMIO reads FF while powered down. */
                {
                    u32 capptr = pci_rd(b, d, f, 0x34) & 0xFFu;
                    for (int g = 0; capptr >= 0x40 && g < 48; g++) {
                        u32 cap = pci_rd(b, d, f, (u8)capptr);
                        if ((cap & 0xFFu) == 0x01u) {
                            u32 pmcsr = pci_rd(b, d, f, (u8)(capptr + 4));
                            pci_wr(b, d, f, (u8)(capptr + 4), pmcsr & ~3u);
                            io_delay(20000);
                            break;
                        }
                        capptr = (cap >> 8) & 0xFFu;
                    }
                }
                break;
            }
        }
    }
    if (!mmio) { ser_puts("[ehci] no controller\n"); return -1; }
    paging_map_mmio_uc(mmio);
    op = mmio + (rdm(0x00) & 0xFF);
    u32 hcs = rdm(0x04);
    nports = (int)(hcs & 0xF);
    if (nports < 1 || nports > 15) nports = 8;
    ser_puts("[ehci] mmio="); ser_hex(mmio);
    ser_puts(" op="); ser_hex(op);
    ser_puts(" ports="); ser_dec(nports);
    ser_putc('\n');
    ser_puts("[ehci] pre cmd="); ser_hex(rdop(O_USBCMD));
    ser_puts(" sts="); ser_hex(rdop(O_USBSTS)); ser_putc('\n');

    {
        u32 hcc = rdm(0x08);
        u32 eecp = (hcc >> 8) & 0xFF;
        ser_puts("[ehci] hcc="); ser_hex(hcc);
        ser_puts(" eecp="); ser_dec(eecp); ser_putc('\n');
        if (eecp >= 0x40 && fb >= 0) {
            u8 cb = (u8)fb, cd = (u8)fd, cf = (u8)ff;
            u32 leg = pci_rd(cb, cd, cf, (u8)eecp);
            ser_puts("[ehci] legsup="); ser_hex(leg); ser_putc('\n');
            if (leg & 0x00010000u) {
                pci_wr(cb, cd, cf, (u8)(eecp + 4), 1u << 13);
                io_delay(1000);
                pci_wr8(cb, cd, cf, (u8)(eecp + 3), 1);
                int cleared = 0;
                for (int i = 0; i < 2000; i++) {
                    io_delay(1000);
                    if (!(pci_rd(cb, cd, cf, (u8)eecp) & 0x00010000u)) { cleared = 1; break; }
                }
                ser_puts("[ehci] bcleared="); ser_dec(cleared); ser_putc('\n');
                if (!cleared)
                    pci_wr8(cb, cd, cf, (u8)(eecp + 2), 0);
                ser_puts("[ehci] legctl="); ser_hex(pci_rd(cb, cd, cf, (u8)(eecp + 4))); ser_putc('\n');
                wrop(O_CONFIG, 0);
            }
            pci_wr(cb, cd, cf, (u8)(eecp + 4), 0);
            ser_puts("[ehci] handoff sup="); ser_hex(pci_rd(cb, cd, cf, (u8)eecp)); ser_putc('\n');
            pci_mem_on(cb, cd, cf);
            io_delay(10000);
        }
    }

    if (!(rdop(O_USBSTS) & S_HALT)) {
        wrop(O_USBCMD, rdop(O_USBCMD) & ~C_RS);
        for (int i = 0; i < 20; i++) {
            wrop(O_USBSTS, 0x3F);
            if (rdop(O_USBSTS) & S_HALT) break;
            io_delay(1000);
        }
    }
    wrop(O_USBINTR, 0);
    wrop(O_USBSTS, 0x3F);
    wrop(O_USBCMD, rdop(O_USBCMD) | C_HCRESET);
    io_delay(20000);
    for (int i = 0; i < 250; i++) {
        if (!(rdop(O_USBCMD) & C_HCRESET)) break;
        io_delay(1000);
    }
    wrop(O_USBSTS, 0x3F);
    wrop(O_USBINTR, 0);
    wrop(O_CTRLDSSEG, 0);
    if (rdop(O_USBCMD) & C_HCRESET) ser_puts("[ehci] reset slow\n");
    ser_puts("[ehci] rstdone cmd="); ser_hex(rdop(O_USBCMD));
    ser_puts(" sts="); ser_hex(rdop(O_USBSTS)); ser_putc('\n');

    fl_page = (u32)pmm_alloc();
    ctrl_qh = (u32)pmm_alloc();
    ctrl_qtd = (u32)pmm_alloc();
    ctrl_setup = (u32)pmm_alloc();
    ctrl_data = (u32)pmm_alloc();
    intr_qh = (u32)pmm_alloc();
    intr_qtd = (u32)pmm_alloc();
    intr_buf = (u32)pmm_alloc();
    if (!fl_page || !ctrl_qh || !ctrl_qtd || !ctrl_setup || !ctrl_data ||
        !intr_qh || !intr_qtd || !intr_buf) {
        ser_puts("[ehci] no mem\n");
        return -1;
    }
    for (int j = 0; j < 1024; j++)
        *(u32*)(unsigned long long)(fl_page + j * 4) = 1;

    wrop(O_PERIODIC, fl_page);
    {
        u32 cmd = rdop(O_USBCMD);
        cmd &= ~(C_HCRESET | C_PSE | C_ASE);
        cmd |= C_RS;
        wrop(O_USBCMD, cmd);
    }
    wrop(O_CONFIG, 0x1);
    (void)rdop(O_USBCMD);
    io_delay(5000);
    int hwait = 0;
    for (hwait = 0; hwait < 100; hwait++) {
        if (!(rdop(O_USBSTS) & S_HALT)) break;
        io_delay(1000);
    }
    ser_puts("[ehci] start cmd="); ser_hex(rdop(O_USBCMD));
    ser_puts(" sts="); ser_hex(rdop(O_USBSTS));
    ser_puts(" wait="); ser_dec(hwait); ser_putc('\n');
    if (rdop(O_USBSTS) & S_HALT) {
        ser_puts("[ehci] HALT\n");
        return -1;
    }
    ser_puts("[ehci] run\n");

    for (int p = 0; p < nports; p++) {
        u32 off = O_PORTSC + 4u * (u32)p;
        if (!(rdop(off) & P_POWER)) {
            wrop(off, P_POWER);
            io_delay(2000);
        }
    }
    for (int p = 0; p < nports; p++) {
        u32 off = O_PORTSC + 4u * (u32)p;
        u32 ps = rdop(off);
        if (!(ps & P_CCS)) continue;
        if (!(ps & P_POWER)) {
            wrop(off, (ps & 0x000E0000u) | P_POWER);
            io_delay(20000);
        }
        if (port_reset(p)) {
            wrop(off, rdop(off) | P_CSC | P_PEDC);
            continue;
        }
        {
            u32 q = rdop(off);
            wrop(off, (q & ~P_RWC) | P_CSC | P_PEDC);
        }
        ser_puts("[ehci] HS dev port "); ser_dec(p); ser_putc('\n');
        int addr = naddr++;
        interrogate(addr, 8);
        if (mouse_addr >= 0) break;
    }
    wrop(O_USBSTS, 0x3F);
    wrop(O_USBCMD, C_RS);

    ehci_ok = 1;
    if (mouse_addr >= 0) {
        mouse_toggle = 0;
        ehci_intr_arm();
        for (int j = 0; j < 1024; j++)
            *(u32*)(unsigned long long)(fl_page + j * 4) = (intr_qh & ~0x1Fu) | 1;
        wrop(O_PERIODIC, fl_page);
        wrop(O_USBCMD, C_RS | C_PSE);
        if (!mouse_task_started) {
            mouse_task_started = 1;
            task_create(ehci_mouse_task);
        }
        ser_puts("[ehci] mouse ready addr="); ser_dec(mouse_addr); ser_putc('\n');
    }
    return mouse_addr >= 0 ? 0 : -1;
}

void ehci_report(void) {
    if (!mmio) { ser_puts("[ehci] none\n"); return; }
    ser_puts("[ehci] ctrl=");
    ser_hex(mmio);
    ser_puts(" ports="); ser_dec(nports);
    ser_puts(" mouse addr="); ser_dec(mouse_addr >= 0 ? (u64)mouse_addr : 0xFFFFFFFFFFFFFFFFull);
    ser_puts(" ep="); ser_dec(mouse_ep);
    ser_puts(" polls="); ser_dec(mouse_polls);
    ser_puts(" pkts="); ser_dec(mouse_pkts);
    ser_putc('\n');
}
