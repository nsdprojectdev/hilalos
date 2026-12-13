#include "nic.h"
#include "io.h"
#include "pmm.h"

#define PCI_ADDR(b,d,f,o) (0x80000000u|((b)<<16)|((d)<<11)|((f)<<8)|((o)&0xFC))

static u32 pci_rd(u8 b, u8 d, u8 f, u8 o) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    return inl(0xCFC);
}
static void pci_wr(u8 b, u8 d, u8 f, u8 o, u32 v) {
    outl(0xCF8, PCI_ADDR(b,d,f,o));
    outl(0xCFC, v);
}

#define REG_CTRL     0x0000
#define REG_STATUS   0x0008
#define REG_RCTL     0x0100
#define REG_TCTL     0x0400
#define REG_TIPG     0x0410
#define REG_ICR      0x00C0
#define REG_IMC      0x00D8
#define REG_RDBAL    0x2800
#define REG_RDBAH    0x2804
#define REG_RDLEN    0x2808
#define REG_RDH      0x2810
#define REG_RDT      0x2818
#define REG_RXDCTL   0x2828
#define REG_RAL      0x5400
#define REG_RAH      0x5404
#define REG_TDBAL    0x3800
#define REG_TDBAH    0x3804
#define REG_TDLEN    0x3808
#define REG_TDH      0x3810
#define REG_TDT      0x3818
#define REG_TXDCTL   0x3828
#define REG_CTRL_EXT 0x0018

#define REG_PBA      0x1000
// RTL8111 / 8168
#define RTL_ChipCmd 0x37
#define RTL_TxConfig 0x40
#define RTL_RxConfig 0x44
#define RTL_TxPoll 0x38
#define RTL_IntrMask 0x3C
#define RTL_IntrStatus 0x3E
#define RTL_TxDescLo 0x20
#define RTL_TxDescHi 0x24
#define RTL_RxDescLo 0xE4
#define RTL_RxDescHi 0xE8
#define RTL_CmdReset 0x10
#define RTL_CmdTxEnb 0x04
#define RTL_CmdRxEnb 0x08
#define RTL_RxOK 0x01
#define RTL_Cfg9346 0x50
#define RTL_Cfg9346_Unlock 0xC0
#define RTL_Cfg9346_Lock 0x00
#define RTL_EarlyTxThres 0xEC
#define RTL_FuncEvent 0xF0
#define RTL_RxMaxSize 0xDA
#define RTL_RMS RTL_RxMaxSize

#define RCTL_EN   (1<<1)
#define RCTL_UPE  (1<<2)
#define RCTL_MPE  (1<<3)
#define RCTL_BAM  (1<<15)
#define RCTL_BSIZE_2K (0<<16)
#define RCTL_SECRC (1<<26)
#define TCTL_EN   (1<<1)
#define TCTL_PSP  (1<<3)
#define CTRL_SLU  (1<<6)
#define CTRL_RST  (1<<26)
#define CTRL_ASDE (1<<5)

#define NUM_RX_DESC 16
#define NUM_TX_DESC 16
#define RX_BUF_SIZE 2048

typedef struct {
    volatile u32 *mmio;
    u8 bus, dev;
    u16 vendor, device;
    u32 rx_ring_phys;
    u32 tx_ring_phys;
    u32 rx_buffers_phys;
    volatile u32 *rx_ring;
    volatile u32 *tx_ring;
    u32 rx_buf[NUM_RX_DESC];
    u32 tx_next, rx_next;
    int is_rtl;
    u32 rx_pkts, tx_pkts;
} nic_dev_t;

static nic_dev_t devs[4];
static int nic_cnt;

static void find_nic(void) {
    nic_cnt = 0;
    for (int b = 0; b < 256; b++)
        for (int d = 0; d < 32; d++) {
            /* V1: vendor ID check BEFORE any class/BAR access. An absent
             * device returns 0xFFFFFFFF (or 0x0000) on config reads. */
            u32 cid = pci_rd(b, d, 0, 0);
            if (cid == 0xFFFFFFFF || (cid & 0xFFFF) == 0) continue;
            u32 cls = (pci_rd(b, d, 0, 8) >> 8) & 0xFFFFFF;
            if (cls != 0x020000) continue;
            int is_rtl = ((cid & 0xFFFF) == 0x10EC); // any Realtek -> RTL path (8111DL=8168, 8161 etc)
            u32 lo, hi = 0;
            if (is_rtl) {
                lo = pci_rd(b, d, 0, 0x18);
                hi = pci_rd(b, d, 0, 0x1C);
                if ((lo & ~0xF) == 0) {
                    ser_puts("RTLBAR2\n");
                    continue;
                }
            } else {
                lo = pci_rd(b, d, 0, 0x10);
                if ((lo & ~0xF) == 0) {
                    ser_puts("NIC: reject "); ser_hex(b); ser_puts(":"); ser_hex(d);
                    ser_puts(" vend="); ser_hex(cid & 0xFFFF);
                    ser_puts(" dev="); ser_hex((cid >> 16) & 0xFFFF);
                    ser_puts(" nobar\n");
                    continue;
                }
                if (lo & 1) {
                    ser_puts("NIC: reject "); ser_hex(b); ser_puts(":"); ser_hex(d);
                    ser_puts(" vend="); ser_hex(cid & 0xFFFF);
                    ser_puts(" dev="); ser_hex((cid >> 16) & 0xFFFF);
                    ser_puts(" io\n");
                    continue;
                }
                if (((lo >> 1) & 3) == 2)
                    hi = pci_rd(b, d, 0, 0x14);
            }
            u64 addr = (u64)(lo & ~0xF) | ((u64)hi << 32);
            /* V4: canonical address check (bits 47..63 all 0 or all 1). */
            if ((addr >> 47) != 0 && (addr >> 47) != 0x1FFFF) {
                ser_puts("NIC: reject "); ser_hex(b); ser_puts(":"); ser_hex(d);
                ser_puts(" vend="); ser_hex(cid & 0xFFFF);
                ser_puts(" dev="); ser_hex((cid >> 16) & 0xFFFF);
                ser_puts(" BAR="); ser_hex(addr);
                ser_puts(" nc\n");
                continue;
            }
            pci_wr(b, d, 0, 4, pci_rd(b, d, 0, 4) | 6);
            if (nic_cnt < 4) {
                devs[nic_cnt].mmio = (volatile u32*)(unsigned long long)addr;
                devs[nic_cnt].bus = b;
                devs[nic_cnt].dev = d;
                devs[nic_cnt].vendor = cid & 0xFFFF;
                devs[nic_cnt].device = (cid >> 16) & 0xFFFF;
                devs[nic_cnt].is_rtl = is_rtl;
                nic_cnt++;
                ser_puts("NIC: found "); ser_hex(b); ser_puts(":"); ser_hex(d);
                ser_puts(" v"); ser_hex(cid & 0xFFFF);
                ser_puts(" d"); ser_hex((cid >> 16) & 0xFFFF);
                ser_puts(" m"); ser_hex(addr); ser_putc('\n');
            }
        }
    if (!nic_cnt)
        ser_puts("NIC: none found\n");
}

#ifndef MINIMAL
#include "task.h"
#endif

static void nic_set_rx_ring(nic_dev_t *n) {
    /* Physically contiguous ring (16 desc * 16 B = 256 B) + per-desc 2KB buffers */
    u32 ring = pmm_alloc_n(NUM_RX_DESC * 16 / 4096 + 1);
    u32 bufs = pmm_alloc_n(NUM_RX_DESC * RX_BUF_SIZE / 4096);
    n->rx_ring_phys = ring;
    n->rx_buffers_phys = bufs;
    n->rx_ring = (volatile u32*)(unsigned long long)ring;
    n->rx_next = 0;
    for (int i = 0; i < NUM_RX_DESC; i++) {
        n->rx_buf[i] = bufs + i * RX_BUF_SIZE;
        n->rx_ring[i * 4 + 0] = n->rx_buf[i];
        n->rx_ring[i * 4 + 1] = 0;
        n->rx_ring[i * 4 + 2] = 0;      /* length: 0 = not owned by sw */
        n->rx_ring[i * 4 + 3] = 0;
    }
    volatile u32 *r = n->mmio;
    r[REG_RDBAL / 4] = ring;
    r[REG_RDBAH / 4] = 0;
    r[REG_RDLEN / 4] = NUM_RX_DESC * 16;
    r[REG_RDH   / 4] = 0;
    r[REG_RDT   / 4] = NUM_RX_DESC - 1;
    r[REG_RXDCTL / 4] = (1 << 25) | (0 << 16) | (0 << 8); /* enable + wthresh=0 (immediate) */
    r[REG_RCTL / 4] = RCTL_EN | RCTL_UPE | RCTL_MPE | RCTL_BAM |
                      RCTL_BSIZE_2K | RCTL_SECRC;
}

static void nic_set_tx_ring(nic_dev_t *n) {
    u32 ring = pmm_alloc_n(NUM_TX_DESC * 16 / 4096 + 1);
    n->tx_ring_phys = ring;
    n->tx_ring = (volatile u32*)(unsigned long long)ring;
    n->tx_next = 0;
    for (int i = 0; i < NUM_TX_DESC; i++) {
        n->tx_ring[i * 4 + 0] = 0;
        n->tx_ring[i * 4 + 1] = 0;
        n->tx_ring[i * 4 + 2] = 0;
        n->tx_ring[i * 4 + 3] = 0;
    }
    volatile u32 *r = n->mmio;
    r[REG_TDBAL / 4] = ring;
    r[REG_TDBAH / 4] = 0;
    r[REG_TDLEN / 4] = NUM_TX_DESC * 16;
    r[REG_TDH   / 4] = 0;
    r[REG_TDT   / 4] = 0;
    r[REG_TXDCTL / 4] = (1 << 11) | (0x18 << 8) | (0x18 << 0);
    r[REG_TIPG  / 4] = 0x0060200A;
    r[REG_TCTL / 4] = TCTL_EN | TCTL_PSP | (0x40 << 12);
}

// ---- RTL8111DL helpers (min port of U-Boot rtl8169) ----
static void rtl_set_rings(nic_dev_t *n) {
    volatile u32 *r = n->mmio;
    // Allocate TX/RX rings (RTL uses same 16B desc)
    u32 tx_ring = pmm_alloc_n(2);
    u32 rx_ring = pmm_alloc_n(2);
    // tx_bufs unused
    u32 rx_bufs = pmm_alloc_n(8);
    n->tx_ring_phys = tx_ring;
    n->rx_ring_phys = rx_ring;
    n->rx_buffers_phys = rx_bufs;
    n->tx_ring = (volatile u32*)(unsigned long long)tx_ring;
    n->rx_ring = (volatile u32*)(unsigned long long)rx_ring;
    // TX ring: 4 descs, each 16B
    for (int i=0;i<4;i++) {
        n->tx_ring[i*4+0]=0; n->tx_ring[i*4+1]=0; n->tx_ring[i*4+2]=0; n->tx_ring[i*4+3]=0;
    }
    // RX ring: NUM_RX_DESC descs, each owns 2K buffer
    for (int i=0;i<NUM_RX_DESC;i++) {
        u32 buf = rx_bufs + i*2048;
        n->rx_buf[i]=buf;
        n->rx_ring[i*4+0]= 0x80000000 | (i==NUM_RX_DESC-1?0x40000000:0) | 2048;
        n->rx_ring[i*4+1]=0;
        n->rx_ring[i*4+2]=buf;
        n->rx_ring[i*4+3]=0;
    }
    n->tx_next=0; n->rx_next=0;
    // Program RTL registers
    r[RTL_Cfg9346/4] = (r[RTL_Cfg9346/4] & ~0xC0) | 0xC0; // unlock (byte access via 32b: need byte write)
    // Use byte access for Cfg9346
    volatile u8 *rb = (volatile u8*)r;
    rb[RTL_Cfg9346] = RTL_Cfg9346_Unlock;
    rb[RTL_ChipCmd] = RTL_CmdReset;
    for (int t=0;t<1000;t++) if ((rb[RTL_ChipCmd] & RTL_CmdReset)==0) break;
    for (volatile u32 t=0;t<200000;t++) ; /* settle after reset */
    r[RTL_FuncEvent/4] &= ~(u32)0x80000;
    rb[RTL_EarlyTxThres] = 0x3F;
    // RxMaxSize
    *((volatile u16*)((u8*)r + RTL_RxMaxSize)) = 1536;
    // TxConfig: DMA burst 6, IFG 0x03
    r[RTL_TxConfig/4] = (6 << 8) | (0x03 << 24);
    // RxConfig: FIFO 7, DMA 6
    r[RTL_RxConfig/4] = (7 << 13) | (6 << 8) | 0x0E; // accept broadcast+multicast+myphys
    // Ring addresses
    r[RTL_TxDescLo/4] = tx_ring;
    r[RTL_TxDescHi/4] = 0;
    r[RTL_RxDescLo/4] = rx_ring;
    r[RTL_RxDescHi/4] = 0;
    rb[RTL_ChipCmd] = RTL_CmdTxEnb | RTL_CmdRxEnb;
    rb[RTL_Cfg9346] = RTL_Cfg9346_Lock;
    r[0x4C/4]=0; // RxMissed
    ser_puts("RTLok "); ser_hex(tx_ring); ser_putc(10);
}
static int rtl_tx(nic_dev_t *n, const void *data, u32 len) {
    volatile u32 *r = n->mmio;
    volatile u32 *d = &n->tx_ring[n->tx_next*4];
    if (d[0] & 0x80000000) return -2;
    u32 buf = pmm_alloc_n((len+4095)/4096);
    if (!buf) return -3;
    const u8 *s=(const u8*)data; u8 *dd=(u8*)(unsigned long long)buf;
    for (u32 i=0;i<len;i++) dd[i]=s[i];
    // Pad to 60?
    d[2]=buf; d[3]=0; d[1]=0;
    d[0]= 0x80000000 | (n->tx_next==3?0x40000000:0) | 0x30000000 | (len<60?60:len); // OWN+EOR+FS+LS
    __asm__ __volatile__("sfence");
    // Poll TX
    volatile u8 *rb=(volatile u8*)r;
    rb[RTL_TxPoll]=0x40;
    int to=10000;
    while (to-- && (d[0] & 0x80000000));
    pmm_free(buf);
    n->tx_next = (n->tx_next+1)%4;
    return to<=0 ? -4 : 0;
}
static int rtl_rx(nic_dev_t *n, void *out, u32 *olen) {
    volatile u32 *d = &n->rx_ring[n->rx_next*4];
    {   /* clear chip status flags (incl RxDescUnavail RDU) so RX never wedges */
        volatile u8 *rr = (volatile u8*)n->mmio;
        u16 isr = *((volatile u16*)(rr + 0x3E));
        if (isr) *((volatile u16*)(rr + 0x3E)) = isr;
    }
    u32 st = d[0];
    if (st & 0x80000000) return -1;
    u32 len = st & 0x1FFF;
    if (len < 4) { d[0]=0x80000000 | (n->rx_next==NUM_RX_DESC-1?0x40000000:0) | 2048; n->rx_next=(n->rx_next+1)%NUM_RX_DESC; return -1; }
    len-=4;
    u32 buf = d[2];
    u8 *s=(u8*)(unsigned long long)buf; u8 *dd=(u8*)out;
    u32 cpy = len < *olen ? len : *olen;
    for (u32 i=0;i<cpy;i++) dd[i]=s[i];
    *olen=cpy;
    d[0]=0x80000000 | (n->rx_next==NUM_RX_DESC-1?0x40000000:0) | 2048;
    n->rx_next=(n->rx_next+1)%NUM_RX_DESC;
    return (int)cpy;
}

int nic_init(void) {
    find_nic();
    for (int i = 0; i < nic_cnt; i++) {
        nic_dev_t *n = &devs[i];
        volatile u32 *r = n->mmio;
        if (n->is_rtl) {
            ser_puts("RTLp "); ser_hex((u64)(unsigned long long)r); ser_putc(10);
            rtl_set_rings(n);
            // MAC via IDR0 already visible
            continue;
        }
        r[REG_IMC / 4] = 0xFFFFFFFF;       /* mask all interrupts (polling) */
        r[REG_PBA / 4]  = 0x00000020;       /* RX packet buffer allocation 32KB */
        r[REG_CTRL / 4] = (r[REG_CTRL / 4] | CTRL_SLU | CTRL_ASDE) & ~CTRL_RST;
        int t = 10000;
        while (t-- && (r[REG_CTRL / 4] & CTRL_RST));
        r[0x5400/4] = 0x12345678;
        r[0x5404/4] = 0x8000ABCD;
        nic_set_tx_ring(n);
        nic_set_rx_ring(n);
        ser_puts("NICring ");
        ser_hex(n->rx_ring_phys);
        ser_putc('\n');
    }
    return 0;
}

int nic_count(void) {
    return nic_cnt;
}
// Add to nic.c after nic_init

int nic_get_mac(int idx, u8 *mac_out) {
    if (idx < 0 || idx >= nic_cnt) return -1;
    nic_dev_t *n = &devs[idx];
    volatile u32 *r = n->mmio;
    if (n->is_rtl) {
        volatile u8 *rb=(volatile u8*)r;
        for(int i=0;i<6;i++) mac_out[i]=rb[i];
        return 0;
    }
    u32 ral = r[0x5400/4];  // RAL
    u32 rah = r[0x5404/4];  // RAH
    
    mac_out[0] = ral & 0xFF;
    mac_out[1] = (ral >> 8) & 0xFF;
    mac_out[2] = (ral >> 16) & 0xFF;
    mac_out[3] = (ral >> 24) & 0xFF;
    mac_out[4] = rah & 0xFF;
    mac_out[5] = (rah >> 8) & 0xFF;
    return 0;
}

/* TX descriptor: [0]=buf_lo [1]=buf_hi [2]=len|cso<<16|cmd<<24 [3]=status
   cmd = EOP(0x1)|RS(0x8) = 0x9, status low */
int nic_tx_packet(int idx, const void *data, u32 len) {
    if (idx < 0 || idx >= nic_cnt) return -1;
    nic_dev_t *n = &devs[idx];
    if (n->is_rtl) return rtl_tx(n, data, len);
    if (len > RX_BUF_SIZE) len = RX_BUF_SIZE;
    volatile u32 *r = n->mmio;
    u32 tail = r[REG_TDT / 4];
    u32 head = r[REG_TDH / 4];
    u32 slot = tail;
/* wait for a free TX descriptor (ring must not be full) */
    u32 guard = 200000;
    while (guard--) {
        head = r[REG_TDH / 4];
        if ((head + 1) % NUM_TX_DESC != tail) break;
        if (guard == 0) return -2;
    }
    volatile u32 *d = &n->tx_ring[slot * 4];
    u32 buf = pmm_alloc_n((len + 4095) / 4096);
    if (!buf) {
        ser_puts("TX:-3\n");
        return -3;
    }

    /* copy via identity map */
    const u8 *src = (const u8*)data;
    u8 *dst = (u8*)(unsigned long long)buf;
    for (u32 i2 = 0; i2 < len; i2++) dst[i2] = src[i2];
    d[0] = buf;
    d[1] = 0;
    d[2] = (0x0B << 24) | len;
    d[3] = 0;
    __asm__ __volatile__("sfence");
    r[REG_TDT / 4] = (slot + 1) % NUM_TX_DESC;

    n->tx_pkts++;
    return 0;
}

/* RX: returns length, or -1 if no packet */
int nic_rx_packet(int idx, void *out, u32 *olen) {
    if (idx < 0 || idx >= nic_cnt) return -1;
    nic_dev_t *n = &devs[idx];
    if (n->is_rtl) return rtl_rx(n, out, olen);
    volatile u32 *r = n->mmio;
    u32 i = n->rx_next;
    volatile u32 *d = &n->rx_ring[i * 4];
    volatile u32 status;
    __asm__ __volatile__("mfence");
    status = d[3] & 0xFF;
    if (!(status & 1)) {
//         // ser_puts("RX-p: no pkt (RDH="); ser_dec(r[REG_RDH / 4]);
//         ser_puts(" RDT="); ser_dec(r[REG_RDT / 4]); ser_puts(" st="); ser_dec(status); ser_putc('\n');
        return -1;
    }
    u32 len = d[2] & 0xFFFF;        /* packet length, mask errors */
    u32 buf = d[0];
    u8 *src = (u8*)(unsigned long long)buf;
    u8 *dst = (u8*)out;
    if (out && *olen) {
        u32 cpy = len < *olen ? len : *olen;
        for (u32 k = 0; k < cpy; k++) dst[k] = src[k];
        *olen = cpy;
    } else {
        *olen = len;
    }
    /* clear status, give descriptor back to NIC (buffer addr unchanged) */
    d[3] = 0;
    __asm__ __volatile__("mfence");
    n->rx_next = (i + 1) % NUM_RX_DESC;
    r[REG_RDT / 4] = (r[REG_RDT / 4] + 1) % NUM_RX_DESC;
    n->rx_pkts++;
    return (int)*olen;
}


/* Temporary debug: MAC loopback self-test.
   Returns 1 if a TX frame is received back via loopback, 0 otherwise. */
int nic_loopback_test(int idx) {
    if (idx < 0 || idx >= nic_cnt) return -1;
    nic_dev_t *n = &devs[idx];
    volatile u32 *r = n->mmio;
    u32 saved_rctl = r[REG_RCTL / 4];
    /* Enable MAC loopback (LBM=01b) */
    r[REG_RCTL / 4] = saved_rctl | (1 << 6);
    __asm__ __volatile__("mfence");
    /* Build a 60-byte test frame (broadcast ARP-like) */
    static u8 frame[60];
    for (int i = 0; i < 6; i++) frame[i] = 0xFF;
    u32 ral = r[0x5400/4], rah = r[0x5404/4];
    frame[6] = ral & 0xFF; frame[7] = (ral >> 8) & 0xFF;
    frame[8] = (ral >> 16) & 0xFF; frame[9] = (ral >> 24) & 0xFF;
    frame[10] = rah & 0xFF; frame[11] = (rah >> 8) & 0xFF;
    frame[12] = 0x08; frame[13] = 0x06;
    for (int i = 14; i < 60; i++) frame[i] = (u8)i;
    /* Drain RX ring first */
    {
        u32 l = 2048;
        u8 tmp[2048];
        for (int i = 0; i < 32; i++) {
            l = 2048;
            if (nic_rx_packet(idx, tmp, &l) <= 0) break;
        }
    }
    int rc = nic_tx_packet(idx, frame, 60);
    ser_puts("LB: tx rc="); ser_dec(rc); ser_putc(10);
    int got = 0;
    for (int i = 0; i < 5000; i++) {
        u32 l = 2048;
        static u8 rxb[2048];
        int rr = nic_rx_packet(idx, rxb, &l);
        if (rr > 0) {
            ser_puts("LB: got "); ser_dec(rr); ser_puts(" bytes, match=");
            int ok = (rr == 60);
            for (int k = 0; ok && k < 60; k++) if (rxb[k] != frame[k]) ok = 0;
            ser_puts(ok ? "YES" : "NO"); ser_putc(10);
            got = 1;
            break;
        }
    }
    if (!got) {
        ser_puts("LB: NO PACKET (RDH="); ser_dec(r[REG_RDH / 4]);
        ser_puts(" RDT="); ser_dec(r[REG_RDT / 4]);
        ser_puts(" GORCL="); ser_dec(r[0x4088 / 4]); ser_putc(')'); ser_putc(10);
    }
    r[REG_RCTL / 4] = saved_rctl;
    __asm__ __volatile__("mfence");
    /* Drain again to leave ring clean */
    {
        u32 l = 2048;
        u8 tmp[2048];
        for (int i = 0; i < 32; i++) {
            l = 2048;
            if (nic_rx_packet(idx, tmp, &l) <= 0) break;
        }
    }
    return got;
}

int nic_stats(int idx, u32 *tx, u32 *rx) {
    if (idx < 0 || idx >= nic_cnt) return -1;
    if (tx) *tx = devs[idx].tx_pkts;
    if (rx) *rx = devs[idx].rx_pkts;
    return 0;
}

int nic_dump(int idx) {
    if (idx < 0 || idx >= nic_cnt) return -1;
    nic_dev_t *n = &devs[idx];
    volatile u32 *r = n->mmio;
    ser_puts("CTRL="); ser_hex(r[0x0000/4]);
    ser_puts(" RCTL="); ser_hex(r[0x0100/4]);
    ser_puts(" RDH="); ser_hex(r[0x2810/4]);
    ser_puts(" RDT="); ser_hex(r[0x2818/4]);
    ser_puts(" RDTR="); ser_hex(r[0x2820/4]);
    ser_puts(" RXDCTL="); ser_hex(r[0x2828/4]);
    ser_puts(" TDH="); ser_hex(r[0x3810/4]);
    ser_puts(" TDT="); ser_hex(r[0x3818/4]);
    ser_puts(" STATUS="); ser_hex(r[0x0008/4]);
    ser_puts(" GORCL="); ser_hex(r[0x4088/4]);
    ser_puts(" MPC="); ser_hex(r[0x4064/4]);
    ser_puts(" RDBAL="); ser_hex(r[0x2800/4]);
    ser_puts(" RDLEN="); ser_hex(r[0x2808/4]);
    ser_puts(" desc0: "); ser_hex(n->rx_ring[0]); ser_puts(" "); ser_hex(n->rx_ring[1]);
    ser_puts(" "); ser_hex(n->rx_ring[2]); ser_puts(" "); ser_hex(n->rx_ring[3]);
    ser_putc('\n');
    return 0;
}
