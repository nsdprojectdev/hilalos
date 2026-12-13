#include "nvme.h"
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

#define REG_CAP   0x00
#define REG_VS    0x08
#define REG_CC    0x14
#define REG_CSTS  0x1C
#define REG_AQA   0x24
#define REG_ASQ   0x28
#define REG_ACQ   0x30

#define CC_EN     1
#define CSTS_RDY  (1<<0)

/* Doorbell registers */
#define DB_SQ0    0x1000   /* admin SQ tail */
#define DB_CQ0    0x1004   /* admin CQ head */
#define DB_SQ1    0x1008   /* I/O SQ1 tail */
#define DB_CQ1    0x100C   /* I/O CQ1 head */

/* Admin command opcodes */
#define OP_DELETE_SQ  0x00
#define OP_CREATE_SQ  0x01
#define OP_CREATE_CQ  0x05
#define OP_IDENTIFY   0x06

/* I/O command opcodes */
#define OP_READ       0x02

#define ADM_QSIZE    64
#define IO_QSIZE     8

typedef struct {
    volatile u32 *mmio;
    u8 bus, dev;
    u64 phys;
    u32 asq_phys, acq_phys;        /* admin queues (phys) */
    u32 io_sq_phys, io_cq_phys;    /* I/O queues (phys) */
    u32 adm_tail, adm_head, adm_phase;
    u32 io_tail, io_head, io_phase;
    int io_created;
} nvme_dev_t;

static nvme_dev_t devs[4];
static int nvme_cnt;

static int probar(u8 b, u8 d) {
    u32 v = pci_rd(b, d, 0, 0);
    if (v == 0xFFFFFFFF) return -1;
    if ((v & 0xFFFF) == 0) return -1;
    if (d == 0 && (v & 0x800000)) return 1;
    return 0;
}

static void find_nvme(void) {
    nvme_cnt = 0;
    for (int b = 0; b < 256; b++)
        for (int d = 0; d < 32; d++) {
            int r = probar(b, d);
            if (r < 0) { if (d == 0) break; else continue; }
            u32 c = pci_rd(b, d, 0, 8) >> 8;
            if ((c & 0xFFFFFF) == 0x010802) {
                u32 lo = pci_rd(b, d, 0, 0x10);
                u32 hi = pci_rd(b, d, 0, 0x14);
                if (lo & 1) continue;
                u64 addr = lo | ((u64)hi << 32);
                if (addr >= 0x100000000ULL) {
                    /* 64-bit BAR placed above 4GB: kernel identity maps only 4GB.
                       Reprogram BAR0 to a free low window (below E0000000). */
                    pci_wr(b, d, 0, 0x10, 0xE0000000);
                    pci_wr(b, d, 0, 0x14, 0);
                    lo = pci_rd(b, d, 0, 0x10);
                    addr = lo;
                }
                pci_wr(b, d, 0, 4, pci_rd(b, d, 0, 4) | 2);
                if (nvme_cnt < 4) {
                    devs[nvme_cnt].mmio = (volatile u32*)(unsigned long long)(addr & ~0xF);
                    devs[nvme_cnt].bus = b;
                    devs[nvme_cnt].dev = d;
                    devs[nvme_cnt].phys = addr & ~0xF;
                    nvme_cnt++;
                }
            }
        }
}

int nvme_init(void) {
    find_nvme();
    for (int i = 0; i < nvme_cnt; i++) {
        nvme_dev_t *d = &devs[i];
        volatile u32 *r = d->mmio;
        r[REG_CC / 4] = 0;
        int t = 10000000;
        while (t-- && (r[REG_CSTS / 4] & CSTS_RDY));
        if (!t) continue;
        u64 asq = (u64)pmm_alloc();
        u64 acq = (u64)pmm_alloc();
        if (!asq || !acq) continue;
        r[REG_AQA / 4] = (ADM_QSIZE - 1) | ((ADM_QSIZE - 1) << 16);
        r[REG_ASQ / 4] = (u32)asq;
        r[REG_ASQ / 4 + 1] = (u32)(asq >> 32);
        r[REG_ACQ / 4] = (u32)acq;
        r[REG_ACQ / 4 + 1] = (u32)(acq >> 32);
        r[REG_CC / 4] = CC_EN | (0 << 4) | (0 << 7) | (6 << 16) | (4 << 20);
        t = 10000000;
        while (t-- && !(r[REG_CSTS / 4] & CSTS_RDY));
        if (!t) continue;
        d->asq_phys = (u32)asq;
        d->acq_phys = (u32)acq;
        d->adm_tail = 0;
        d->adm_head = 0;
        d->adm_phase = 1;
        d->io_created = 0;
        d->io_tail = 0;
        d->io_head = 0;
        d->io_phase = 1;
        /* zero both queue memories (phase-tagged CQ entries must start clear) */
        volatile u32 *sq = (volatile u32*)(unsigned long long)d->asq_phys;
        volatile u32 *cq = (volatile u32*)(unsigned long long)d->acq_phys;
        for (int k = 0; k < ADM_QSIZE * 16; k++) sq[k] = 0;
        for (int k = 0; k < ADM_QSIZE * 4; k++) cq[k] = 0;
    }
    return 0;
}

int nvme_count(void) {
    return nvme_cnt;
}

/* Submit one 64-byte command on the admin queue and wait for its completion.
 * Returns 0 on success (status=0), negative on timeout, positive = NVMe
 * status code (shifted out of the phase bit). */
static int nvme_admin_cmd(nvme_dev_t *d, const u32 *cmd, u32 *result) {
    volatile u32 *r = d->mmio;
    volatile u32 *sq = (volatile u32*)(unsigned long long)d->asq_phys;
    volatile u32 *cq = (volatile u32*)(unsigned long long)d->acq_phys;
    u32 slot = d->adm_tail % ADM_QSIZE;
    u32 *dst = (u32*)&sq[slot * 16];
    for (int i = 0; i < 16; i++) dst[i] = cmd[i];
    __asm__ __volatile__("sfence");
    r[DB_SQ0 / 4] = d->adm_tail + 1;
    int t = 100000000;
    while (t--) {
        __asm__ __volatile__("mfence");
        u32 st = cq[(d->adm_head % ADM_QSIZE) * 4 + 3];
        if (((st >> 16) & 1) == d->adm_phase) {
            if (result) *result = cq[(d->adm_head % ADM_QSIZE) * 4 + 0];
            u32 status = st >> 17;
            u32 next = d->adm_head + 1;
            d->adm_head = next;
            if (next % ADM_QSIZE == 0) d->adm_phase ^= 1;
            r[DB_CQ0 / 4] = d->adm_head;
            d->adm_tail++;
            return status;
        }
    }
    return -1;
}

/* Build a generic 16-dword command in caller buffer */
static void cmd_build(u32 *cmd, u8 opcode, u32 nsid, u32 prp1,
                      u32 cdw10, u32 cdw11) {
    for (int i = 0; i < 16; i++) cmd[i] = 0;
    cmd[0] = opcode | (1 << 16);   /* CID = 1 */
    cmd[1] = nsid;
    cmd[6] = prp1;                 /* PRP1 low */
    cmd[7] = 0;                    /* PRP1 high (below 4GB) */
    cmd[8] = 0;                    /* PRP2 low */
    cmd[9] = 0;                    /* PRP2 high */
    cmd[10] = cdw10;
    cmd[11] = cdw11;
}

/* Identify Controller (CNS=1) into buf (4096B, page-aligned).
 * Returns 0 on success. */
int nvme_identify(int idx, void *buf) {
    if (idx < 0 || idx >= nvme_cnt) return -1;
    nvme_dev_t *d = &devs[idx];
    u32 cmd[16];
    cmd_build(cmd, OP_IDENTIFY, 0, (u32)(unsigned long long)buf,
              1, 0);               /* cdw10: CNS = 1 (controller) */
    u32 res = 0;
    int s = nvme_admin_cmd(d, cmd, &res);
    return s == 0 ? 0 : (s > 0 ? -2 : s);
}

/* Identify Namespace (CNS=0) into buf (4096B, page-aligned).
 * Returns 0 on success. */
int nvme_identify_ns(int idx, u32 nsid, void *buf) {
    if (idx < 0 || idx >= nvme_cnt) return -1;
    nvme_dev_t *d = &devs[idx];
    u32 cmd[16];
    cmd_build(cmd, OP_IDENTIFY, nsid, (u32)(unsigned long long)buf,
              0, 0);               /* cdw10: CNS = 0 (namespace) */
    u32 res = 0;
    int s = nvme_admin_cmd(d, cmd, &res);
    return s == 0 ? 0 : (s > 0 ? -2 : s);
}

/* Create I/O completion+submission queue pair (QID 1, 8 entries). */
static int nvme_create_ioq(nvme_dev_t *d) {
    if (d->io_created) return 0;
    u32 cq_phys = (u32)pmm_alloc();
    u32 sq_phys = (u32)pmm_alloc();
    if (!cq_phys || !sq_phys) return -3;
    volatile u32 *cq = (volatile u32*)(unsigned long long)cq_phys;
    volatile u32 *sq = (volatile u32*)(unsigned long long)sq_phys;
    for (int k = 0; k < IO_QSIZE * 4; k++) cq[k] = 0;
    for (int k = 0; k < IO_QSIZE * 16; k++) sq[k] = 0;

    u32 cmd[16];
    int s;
    /* Create I/O CQ: cdw10 = cqid(1) | qsize(8)<<16; cdw11 = PC(bit0) */
    cmd_build(cmd, OP_CREATE_CQ, 0, cq_phys, 1 | (IO_QSIZE << 16), 1);
    s = nvme_admin_cmd(d, cmd, 0);
    if (s != 0) return s ? -4 : 0;
    /* Create I/O SQ: cdw10 = sqid(1) | qsize(8)<<16; cdw11 = PC(bit0) | CQID(1)<<16 */
    cmd_build(cmd, OP_CREATE_SQ, 0, sq_phys, 1 | (IO_QSIZE << 16), 1 | (1 << 16));
    s = nvme_admin_cmd(d, cmd, 0);
    if (s != 0) return s ? -5 : 0;
    d->io_sq_phys = sq_phys;
    d->io_cq_phys = cq_phys;
    d->io_created = 1;
    return 0;
}

/* READ nlb+1 logical blocks starting at lba into buf (page-aligned).
 * Returns 0 on success. */
int nvme_read(int idx, u32 lba, void *buf, u32 nlb) {
    if (idx < 0 || idx >= nvme_cnt) return -1;
    nvme_dev_t *d = &devs[idx];
    int s = nvme_create_ioq(d);
    if (s != 0) return s;
    volatile u32 *r = d->mmio;
    volatile u32 *sq = (volatile u32*)(unsigned long long)d->io_sq_phys;
    volatile u32 *cq = (volatile u32*)(unsigned long long)d->io_cq_phys;
    u32 slot = d->io_tail % IO_QSIZE;
    u32 *dst = (u32*)&sq[slot * 16];
    u32 cmd[16];
    cmd_build(cmd, OP_READ, 1, (u32)(unsigned long long)buf, lba, 0);
    cmd[12] = nlb;                 /* cdw12: NLB (0 = 1 block) */
    for (int i = 0; i < 16; i++) dst[i] = cmd[i];
    __asm__ __volatile__("sfence");
    r[DB_SQ1 / 4] = d->io_tail + 1;
    int t = 100000000;
    while (t--) {
        __asm__ __volatile__("mfence");
        u32 st = cq[(d->io_head % IO_QSIZE) * 4 + 3];
        if (((st >> 16) & 1) == d->io_phase) {
            u32 status = st >> 17;
            u32 next = d->io_head + 1;
            d->io_head = next;
            if (next % IO_QSIZE == 0) d->io_phase ^= 1;
            r[DB_CQ1 / 4] = d->io_head;
            d->io_tail++;
            return status;
        }
    }
    return -1;
}
