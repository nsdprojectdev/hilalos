#include "hda.h"
#include "io.h"
#include "pmm.h"

extern void ser_puts(const char *);
extern void ser_hex(u64);
extern void ser_putc(char);

#define PCI_ADDR(b,d,f,o) (0x80000000u|((b)<<16)|((d)<<11)|((f)<<8)|((o)&0xFC))

static u32 pci_rd(u8 b, u8 d, u8 f, u8 o) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    return inl(0xCFC);
}
static void pci_wr(u8 b, u8 d, u8 f, u8 o, u32 v) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    outl(0xCFC, v);
}

#define HDA_GCTL     0x08
#define HDA_GSTS     0x0C
#define HDA_IC       0x60
#define HDA_IR       0x64
#define HDA_ICS      0x68
#define HDA_ICS_BUSY  0x00000001
#define HDA_ICS_VALID 0x00000002
#define HDA_GCTL_CRST 1

#define VERB_GET_PARAM    0xF00
#define PARM_VENDOR_ID    0x00
#define VERB_SET_STREAM_FMT 0x200
#define VERB_SET_CHANNEL_STREAMID 0x706

#define FMT_44K16BIT_STEREO (1u<<14)|(1u<<4)|1u

#define HDA_STREAM_BASE(_n) (0x80 + (_n) * 0x20)
#define SD_CTL    0x00
#define SD_CBL    0x08
#define SD_LVI    0x0c
#define SD_FORMAT 0x12
#define SD_BDLPL  0x18
#define SD_BDLPU  0x1c
#define SD_LPIB    0x04
#define SD_CTL_RESET 0x01
#define SD_CTL_RUN   0x02

#define PCM_SECONDS 3
#define FRAMES      (44100 * PCM_SECONDS)
#define PCM_CHUNKS  132
#define BYTES_PER_CHUNK 4096

static u32 pcm_phys[PCM_CHUNKS];
static u32 bdl_phys;

typedef short s16;

static const s16 sine_tab[32] = {
    0,  2048, 3911, 5379, 6270, 6533, 6270, 5379,
    3911, 2048, 0,  -2048, -3911, -5379, -6270, -6533,
    -6270, -5379, -3911, -2048, 0,  2048, 3911, 5379,
    6270, 6533, 6270, 5379, 3911, 2048, 0, -2048
};

static int alloc_pcm(void) {
    for (int i = 0; i < PCM_CHUNKS; i++) {
        u32 p = (u32)(unsigned long)pmm_alloc();
        if (!p) return -1;
        pcm_phys[i] = p;
    }
    s16 *cur = NULL;
    int remain = 0;
    for (int i = 0; i < FRAMES; i++) {
        if (!remain) {
            cur = (s16 *)(unsigned long)pcm_phys[i / (BYTES_PER_CHUNK / 4)];
            remain = BYTES_PER_CHUNK / 4;
        }
        s16 v = sine_tab[(i * 32 / (44100 / 220)) % 32];
        cur[0] = v;
        cur[1] = v;
        cur += 2;
        remain--;
    }
    ser_puts("[hda] pcm: "); ser_hex(FRAMES * 4);
    ser_puts(" bytes / "); ser_hex(PCM_CHUNKS); ser_puts(" chunks\n");
    return 0;
}

static void build_bdl(void) {
    u32 *b = (u32 *)(unsigned long)bdl_phys;
    for (int i = 0; i < PCM_CHUNKS; i++) {
        b[i * 4 + 0] = pcm_phys[i];
        b[i * 4 + 1] = 0;
        b[i * 4 + 2] = BYTES_PER_CHUNK;
        b[i * 4 + 3] = 0x01;
    }
}

static u32 hda_verb(volatile u32 *r, u32 verb) {
    int t;
    r[HDA_IC / 4] = verb;
    r[HDA_ICS / 4] = 0x00000001;
    t = 100000;
    while (t-- && (r[HDA_ICS / 4] & HDA_ICS_BUSY));
    t = 100000;
    while (t-- && !(r[HDA_ICS / 4] & HDA_ICS_VALID));
    if (!t) return 0xFFFFFFFF;
    u32 resp = r[HDA_IR / 4];
    r[HDA_ICS / 4] = 0x00000002;
    return resp;
}

typedef struct {
    volatile u32 *mmio;
    u8 bus, dev, func;
} hda_t;

static hda_t hda_devs[4];
static int hda_count;
static u32 hda_statests = 0;

static int probar(u8 b, u8 d) {
    u32 v = pci_rd(b, d, 0, 0);
    if (v == 0 || v == 0xFFFFFFFF) return -1; /* no codec answering */
    if ((v & 0xFFFF) == 0) return -1;
    if (d == 0 && (v & 0x800000)) return 1;
    return 0;
}

static void find_hda(void) {
    hda_count = 0;
    for (int b = 0; b < 256; b++)
        for (int d = 0; d < 32; d++) {
            int r = probar(b, d);
            if (r < 0) { if (d == 0) break; else continue; }
            for (int f = 0; f < 8; f++) {
                u32 c = pci_rd(b, d, f, 8) >> 8;
                if ((c & 0xFFFFFF) == 0x040300) {
                    u32 bar0 = pci_rd(b, d, f, 0x10);
                    if (!(bar0 & 1) && hda_count < 4) {
                        hda_devs[hda_count].mmio = (volatile u32*)(unsigned long long)(bar0 & ~0xF);
                        hda_devs[hda_count].bus = b;
                        hda_devs[hda_count].dev = d;
                        hda_devs[hda_count].func = f;
                        hda_count++;
                    }
                }
                if (!(pci_rd(b, d, 0, 0) & 0x800000)) break;
            }
        }
}

static int probe_codec(volatile u32 *r) {
    u32 v = hda_verb(r, (0 << 20) | (VERB_GET_PARAM << 8) | PARM_VENDOR_ID);
    if (v == 0 || v == 0xFFFFFFFF) return -1; /* no codec answering */
    ser_puts("[hda] codec vendor="); ser_hex(v); ser_putc('\n');
    return 0;
}

static void play_pcm(volatile u32 *r) {
    u32 ctl = HDA_STREAM_BASE(4);
    volatile u16 *rw = (volatile u16 *)r;

    hda_verb(r, (2 << 20) | (VERB_SET_STREAM_FMT << 8) | FMT_44K16BIT_STEREO);
    hda_verb(r, (2 << 20) | (VERB_SET_CHANNEL_STREAMID << 8) | (1 << 4));

    r[(ctl + SD_CTL) / 4] = SD_CTL_RESET;
    int t = 100000;
    while (t-- && (r[(ctl + SD_CTL) / 4] & SD_CTL_RESET));
    r[(ctl + SD_CTL) / 4] = 0;

    rw[(ctl + SD_FORMAT) / 2] = FMT_44K16BIT_STEREO;
    r[(ctl + SD_CBL) / 4] = FRAMES * 4;
    r[(ctl + SD_LVI) / 4] = PCM_CHUNKS - 1;
    r[(ctl + SD_BDLPL) / 4] = bdl_phys;
    r[(ctl + SD_BDLPU) / 4] = 0;

    r[(ctl + SD_CTL) / 4] = (1 << 20) | SD_CTL_RUN;
    ser_puts("[hda] stream RUN\n");
}

static volatile int hda_off = 1;
void hda_set_off(int v) { hda_off = v; }
static void hda_delay(int n) { for (volatile int i = 0; i < n; i++) (void)inb(0x80); }
int hda_init(void) {
    if (hda_off) { ser_puts("[hda] disabled (TP)\n"); return -1; }
    find_hda();
    if (!hda_count) return -1;
    volatile u32 *r = hda_devs[0].mmio;
    ser_puts("hda statests=");
    ser_hex(hda_statests);
    ser_puts(" gsts=");
    ser_hex(r[HDA_GSTS / 4]);
    ser_putc(10);
    hda_t *h = &hda_devs[0];
    pci_wr(h->bus, h->dev, h->func, 4, pci_rd(h->bus, h->dev, h->func, 4) | 2);
    r[HDA_GCTL / 4] = HDA_GCTL_CRST;
    int t = 100000;
    while (t-- && (r[HDA_GCTL / 4] & HDA_GCTL_CRST));
    r[HDA_GCTL / 4] = 0;
    t = 100000;
    while (t-- && !(r[HDA_GSTS / 4] & 1));
    if (!t) return -1;
    /* wait for codec(s) ready via STATESTS */
    for (int wtry = 0; wtry < 60; wtry++) {
        if (r[0x0E / 4] & 0x0F) break;
        hda_delay(20000);
    }
    hda_statests = r[0x0E / 4] & 0x0F;
    if (!hda_statests) { ser_puts("[hda] no codec (statests=0), abort\n"); return -1; }

    if (probe_codec(r)) return 0;
    bdl_phys = (u32)(unsigned long)pmm_alloc();
    if (alloc_pcm()) return 0;
    build_bdl();
    play_pcm(r);
    return 0;
}

int hda_num(void) {
    return hda_count;
}

void hda_setup(void);

/* Re-run stream setup (audible beep test on demand). */
void hda_play(void) {
    if (!hda_count) { ser_puts("hda: none\n"); return; }
    volatile u32 *r = hda_devs[0].mmio;
    hda_setup();
    play_pcm(r);
    ser_puts("hda: playing\n");
}

static const char *wtype(u32 t) {
    switch (t) {
        case 0: return "OUT";
        case 1: return "IN";
        case 2: return "MIX";
        case 3: return "SEL";
        case 4: return "PIN";
        case 5: return "PWR";
        case 6: return "VOL";
        case 7: return "BEEP";
        default: return "VEND";
    }
}

u32 hda_cmd(u32 nid, u32 verb, u32 param) {
    if (!hda_count) return 0xFFFFFFFF;
    volatile u32 *r = hda_devs[0].mmio;
    return hda_verb(r, (nid << 20) | (verb << 8) | (param & 0xFFFF));
}

void hda_conns(u32 nid) {
    if (!hda_count) { ser_puts("hda: none\n"); return; }
    volatile u32 *r = hda_devs[0].mmio;
    u32 len = hda_verb(r, (nid << 20) | (0xF00 << 8) | 0x0E);
    u32 n = len & 0x7F;
    int lng = (len >> 7) & 1;
    ser_puts("conn nid ");
    ser_dec((u64)nid);
    ser_puts(" n=");
    ser_dec((u64)n);
    ser_putc('\n');
    u32 per = lng ? 4 : 8;
    for (u32 i = 0; i < n; i += per) {
        u32 e = hda_verb(r, (nid << 20) | (0xF02 << 8) | i);
        for (u32 k = 0; k < per && i + k < n; k++) {
            u32 id = lng ? ((e >> (k * 8)) & 0xFF) : ((e >> (k * 4)) & 0x0F);
            ser_puts("  [");
            ser_dec((u64)(i + k));
            ser_puts("]=");
            ser_dec((u64)id);
        }
        ser_putc('\n');
    }
}

/* Standard ALC888 front-out path: DAC2 -> MIX12 -> PIN20.
 * Unmutes amps, enables pin OUT + EAPD. Audible check needs ears. */
void hda_setup(void) {
    if (!hda_count) { ser_puts("hda: none\n"); return; }
    volatile u32 *r = hda_devs[0].mmio;
    (void)r;
    /* AFG power D0 */
    hda_cmd(1, 0x705, 0x00);
    /* DAC2 output amp unmute */
    hda_cmd(2, 0x300, 0x00);
    hda_cmd(2, 0x300, 0x8000);
    /* MIX12: unmute output + all input amps */
    hda_cmd(12, 0x300, 0x00);
    for (u32 i = 0; i < 8; i++) {
        hda_cmd(12, 0x300, 0x8000 | (i << 8));
        hda_cmd(12, 0x300, (i << 8));
    }
    /* PIN20: OUT enable + EAPD high + unmute */
    hda_cmd(20, 0x707, 0x40);
    hda_cmd(20, 0x70C, 0x02);
    hda_cmd(20, 0x300, 0x00);
    ser_puts("hda: output path set (DAC2->MIX12->PIN20)\n");
}

void hda_diag(void) {
    if (!hda_count) { ser_puts("hda: none\n"); return; }
    volatile u32 *r = hda_devs[0].mmio;
    u32 root = hda_verb(r, (0 << 20) | (0xF00 << 8) | 0x04);
    ser_puts("hda root sub=");
    ser_hex(root);
    ser_putc('\n');
    int start = (root >> 16) & 0xFF, cnt = root & 0xFF;
    if (cnt > 4) cnt = 4;
    for (int af = start; af < start + cnt; af++) {
        u32 ftype = hda_verb(r, (af << 20) | (0xF00 << 8) | 0x05);
        u32 sub = hda_verb(r, (af << 20) | (0xF00 << 8) | 0x04);
        ser_puts("afg ");
        ser_dec((u64)af);
        ser_puts(" ftype=");
        ser_hex(ftype);
        ser_puts(" sub=");
        ser_hex(sub);
        ser_putc('\n');
        int ws = (sub >> 16) & 0xFF, wc = sub & 0xFF;
        if (wc > 40) wc = 40;
        for (int w = ws; w < ws + wc; w++) {
            u32 caps = hda_verb(r, (w << 20) | (0xF00 << 8) | 0x09);
            if (caps == 0xFFFFFFFF) continue;
            u32 wt = (caps >> 20) & 0xF;
            ser_puts(" nid ");
            ser_dec((u64)w);
            ser_puts(" ");
            ser_puts(wtype(wt));
            ser_puts(" caps=");
            ser_hex(caps);
            if (wt == 4) {
                u32 pc = hda_verb(r, (w << 20) | (0xF00 << 8) | 0x0C);
                ser_puts(" pincap=");
                ser_hex(pc);
            }
            ser_putc('\n');
        }
    }
    {
        u32 ctl = HDA_STREAM_BASE(4);
        ser_puts("sd4 ctl=");
        ser_hex(r[(ctl + 0x00) / 4]);
        ser_puts(" lpib=");
        ser_hex(r[(ctl + 0x04) / 4]);
        ser_putc('\n');
    }
}
