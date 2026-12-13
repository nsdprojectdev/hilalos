#include "watchdog.h"
#include "io.h"
#include "paging.h"
#include "ata.h"

/* Intel ICH7 (82801GB/GR) TCO watchdog.
 *
 * TCO v2 takes its timeout from TCOv2_TMR (+0x12); writing TCO_RLD (+0x00)
 * reloads the counter from that value.  The second expiration resets the
 * platform only when GCS.NO_REBOOT (RCBA + 0x3410, bit 5) is clear.
 *
 * The chipset can also raise SMI on the first expiration (SMI_EN bit 13).
 * A BIOS SMI handler may clear the timeout status and thereby defeat the
 * second expiration, so this build exposes a controlled SMI_EN on/off test.
 */

#define PCI_CFG_ADDR   0xCF8
#define PCI_CFG_DATA   0xCFC
#define LPC_DEV        0x1Fu

#define PMBASE_REG     0x40
#define RCBA_REG       0xF0

#define TCO_RLD        0x00
#define TCO1_STS       0x04
#define TCO2_STS       0x06
#define TCO1_CNT       0x08
#define TCO2_TMR       0x12
#define TCO2_CNT       0x0A

#define TCO_HALT       (1u << 11)
#define TCO_TICKS      0x1Eu          /* 30 ticks * 0.6 s = 18 s per stage */
#define TCO_TEST_TICKS 0x04u
#define TCO_RAPID_TICKS 12u    /* post-boot heartbeat (recovery ~14s) */          /* 2.4 s per stage, ~5 s to reset */
#define GCS_OFF        0x3410u
#define GCS_NO_REBOOT  (1u << 5)
#define SMI_TCO_EN     (1u << 13)

static u16 g_tco;
static u16 g_smi;
static u32 g_gcs;
static u32 g_n;
static int g_have_tco;
static int g_reset_armed;
static int g_autopet = 1;
extern volatile u64 tick;
#define FRZ_LBA 262144u /* clear of FAT32 partition (640..131072) */
static u16 g_b_sts1, g_b_sts2, g_b_tco2;
static u8 g_b_cf9;
static u16 g_b_tmr;
static u32 g_b_smi, g_b_gcs;
static u32 g_stage, g_frz_seq;
static int g_frz_ready, g_frz_dirty;
static u8 g_frz_buf[512];

static u32 pci_cfg_rd(u8 off) {
    outl(PCI_CFG_ADDR, 0x80000000u | (LPC_DEV << 11) | off);
    return inl(PCI_CFG_DATA);
}

/* Clear GCS.NO_REBOOT so the second TCO timeout actually resets the board. */
static int gcs_clear_no_reboot(void) {
    u32 rcba = pci_cfg_rd(RCBA_REG);
    if (rcba == 0xFFFFFFFFu || !(rcba & 1u)) return -1;
    u32 base = rcba & 0xFFFFC000u;
    if (!base || base > 0xFFFFC000u - GCS_OFF) return -1;
    g_gcs = base + GCS_OFF;
    paging_map_mmio_uc((u64)g_gcs);
    volatile u32 *g = (volatile u32 *)(u64)g_gcs;
    u32 v = *g;
    g_b_gcs = v;
    *g = v & ~GCS_NO_REBOOT;
    return (*g & GCS_NO_REBOOT) ? -1 : 0;
}

/* Clear stale status, program a new initial value and reload. */
int wd_arm_ticks(u16 ticks) {
    if (!g_have_tco || ticks < 4u || ticks > 0x3FFu) return -1;
    outw(g_tco + TCO1_STS, 0x0008);
    outw(g_tco + TCO2_STS, 0x0002); /* SECOND_TO_STS first (datasheet order) */
    outw(g_tco + TCO2_STS, 0x0004); /* then BOOT_STS: avoids BIOS watchdog-boot loop lockout */
    outw(g_tco + TCO2_CNT, (u16)(inw(g_tco + TCO2_CNT) & ~0x0030u)); /* OS_POLICY=00: boot normally after WDT reset */
    outb(0xCF9, (u8)(inb(0xCF9) | 0x08u)); /* FULL_RST: WDT reset = full power cycle (POST-safe on this BIOS) */
    u16 tmr = inw(g_tco + TCO2_TMR);
    outw(g_tco + TCO2_TMR, (u16)((tmr & 0xFC00u) | (ticks & 0x3FFu)));
    outw(g_tco + TCO_RLD, 0x0001);
    return 0;
}

int wd_init(void) {
    if (g_have_tco) return 0;

    u32 pm = pci_cfg_rd(PMBASE_REG);
    if (pm == 0xFFFFFFFFu) return -1;
    u16 pmb = (u16)(pm & 0xFF80u);
    if (!pmb) return -1;

    g_tco = (u16)(pmb + 0x60);
    g_smi = (u16)(pmb + 0x30);
    /* Capture reset-cause state BEFORE clearing anything (for frzlog). */
    g_b_sts1 = inw(g_tco + TCO1_STS);
    g_b_sts2 = inw(g_tco + TCO2_STS);
    g_b_tco2 = inw(g_tco + TCO2_CNT);
    g_b_smi = inl(g_smi);
    g_b_cf9 = inb(0xCF9);
    g_b_tmr = inw(g_tco + TCO2_TMR);

    /* Stop the timer while (re)programming it. */
    u16 cnt = inw(g_tco + TCO1_CNT);
    outw(g_tco + TCO1_CNT, (u16)(cnt | TCO_HALT));

    /* Write-1-to-clear any stale timeout status from the BIOS. */
    outw(g_tco + TCO1_STS, 0x0008);
    outw(g_tco + TCO2_STS, 0x0002); /* SECOND_TO_STS first (datasheet order) */
    outw(g_tco + TCO2_STS, 0x0004); /* then BOOT_STS: avoids BIOS watchdog-boot loop lockout */
    outw(g_tco + TCO2_CNT, (u16)(inw(g_tco + TCO2_CNT) & ~0x0030u)); /* OS_POLICY=00: boot normally after WDT reset */
    outb(0xCF9, (u8)(inb(0xCF9) | 0x08u)); /* FULL_RST: WDT reset = full power cycle (POST-safe on this BIOS) */

    /* Program the v2 initial value, preserving reserved upper bits. */
    u16 tmr = inw(g_tco + TCO2_TMR);
    outw(g_tco + TCO2_TMR, (u16)((tmr & 0xFC00u) | TCO_TICKS));

    /* NO_REBOOT must be clear or the second timeout will not reset. */
    g_reset_armed = (gcs_clear_no_reboot() == 0) ? 1 : 0;

    /* Reload from the initial value and start counting. */
    outw(g_tco + TCO_RLD, 0x0001);
    outw(g_tco + TCO1_CNT, (u16)(cnt & ~TCO_HALT));

    g_have_tco = 1;
    g_autopet = 1;
    g_stage = 0x01; /* wd_init done (deferred flush: ATA not up yet) */
    return 0;
}

/* CF9 FULL_RST (bit3): when set, a TCO timeout reset performs a full
 * power cycle (SLP_S3/4/5# low 3-5 s) instead of a plain PLTRST#. */
int wd_fullrst_set(int on) {
    u8 v = inb(0xCF9);
    u8 w = on ? (u8)(v | 0x08u) : (u8)(v & ~0x08u);
    outb(0xCF9, w);
    return (inb(0xCF9) & 0x08u) ? 1 : 0;
}

int wd_cf9(void) { return inb(0xCF9); }

/* Persistent freeze log on FRZ_LBA: survives reboot/power cycle. */
static void frz_flush(void) {
    if (!g_frz_ready) {
        u8 old[512];
        g_frz_seq = 1;
        if (ata_read_sectors(FRZ_LBA, 1, old) == 0 &&
            old[0] == 'F' && old[1] == 'R' && old[2] == 'Z' && old[3] == 'L') {
            g_frz_seq = (u32)old[4] | ((u32)old[5] << 8) |
                        ((u32)old[6] << 16) | ((u32)old[7] << 24);
            g_frz_seq++;
        }
        g_frz_ready = 1;
    }
    u8 *b = g_frz_buf;
    for (int i = 0; i < 512; i++) b[i] = 0;
    b[0] = 'F'; b[1] = 'R'; b[2] = 'Z'; b[3] = 'L';
    for (int i = 0; i < 4; i++) b[4 + i] = (u8)(g_frz_seq >> (8 * i));
    u64 t = tick;
    for (int i = 0; i < 8; i++) b[8 + i] = (u8)(t >> (8 * i));
    for (int i = 0; i < 4; i++) b[16 + i] = (u8)(g_stage >> (8 * i));
    u16 sts1 = g_tco ? inw(g_tco + TCO1_STS) : 0;
    u16 sts2 = g_tco ? inw(g_tco + TCO2_STS) : 0;
    u16 tc2 = g_tco ? inw(g_tco + TCO2_CNT) : 0;
    b[20] = (u8)sts1; b[21] = (u8)(sts1 >> 8);
    b[22] = (u8)sts2; b[23] = (u8)(sts2 >> 8);
    b[24] = (u8)tc2; b[25] = (u8)(tc2 >> 8);
    b[26] = (u8)g_b_sts1; b[27] = (u8)(g_b_sts1 >> 8);
    b[28] = (u8)g_b_sts2; b[29] = (u8)(g_b_sts2 >> 8);
    b[30] = (u8)g_b_tco2; b[31] = (u8)(g_b_tco2 >> 8);
    u32 smi = g_smi ? inl(g_smi) : 0;
    for (int i = 0; i < 4; i++) b[32 + i] = (u8)(smi >> (8 * i));
    u32 gcs = g_gcs ? *(volatile u32 *)(u64)g_gcs : 0;
    for (int i = 0; i < 4; i++) b[36 + i] = (u8)(gcs >> (8 * i));
    for (int i = 0; i < 4; i++) b[40 + i] = (u8)(g_b_smi >> (8 * i));
    for (int i = 0; i < 4; i++) b[44 + i] = (u8)(g_b_gcs >> (8 * i));
    u16 rld = g_tco ? inw(g_tco + TCO_RLD) : 0;
    b[48] = (u8)rld; b[49] = (u8)(rld >> 8);
    u16 tmr = g_tco ? inw(g_tco + TCO2_TMR) : 0;
    b[50] = (u8)tmr; b[51] = (u8)(tmr >> 8);
    b[52] = (u8)g_b_tmr; b[53] = (u8)(g_b_tmr >> 8);
    (void)ata_write_sectors(FRZ_LBA, 1, b);
    g_frz_seq++;
    g_frz_dirty = 0;
}

void frz_mark(u32 stage) {
    g_stage = stage;
    frz_flush();
}

void frz_flush_if_dirty(void) {
    if (g_frz_dirty) frz_flush();
}

void wd_stop(void) {
    if (!g_have_tco) return;
    u16 cnt = inw(g_tco + TCO1_CNT);
    outw(g_tco + TCO1_CNT, (u16)(cnt | TCO_HALT));
    if (g_gcs) {
        volatile u32 *g = (volatile u32 *)(u64)g_gcs;
        *g |= GCS_NO_REBOOT;
    }
    g_have_tco = 0;
    g_reset_armed = 0;
    g_autopet = 0;
}

void wd_pet(void) {
    if (g_have_tco) outw(g_tco + TCO_RLD, 0x0001);
}

/* Called from the timer IRQ: ~100 Hz, pet every ~0.32 s. */
void wd_tick(void) {
    if (!g_have_tco) return;
    u32 n = ++g_n;
    if ((n & 511u) == 0) g_frz_dirty = 1; /* flushed outside IRQ */
    if (!g_autopet) return;
    if ((n & 31u) != 0) return;
    wd_pet();
}

/* Arm a hang test: no more automatic pets, then a fresh full countdown. */
int wd_hang_arm(u16 ticks) {
    if (!g_have_tco || !g_reset_armed) return -1;
    g_autopet = 0;
    return wd_arm_ticks(ticks);
}

/* Controlled reset test: short timeout, stop auto-petting. */
int wd_test_reset(void) {
    return wd_hang_arm(TCO_TEST_TICKS);
}

/* Abort a reset test / resume normal heartbeat. */
int wd_rearm(void) {
    if (!g_have_tco) return -1;
    g_autopet = 1;
    return wd_arm_ticks(TCO_RAPID_TICKS);
}

/* Controlled SMI_EN bit 13 (TCO_EN) read-modify-write. */
int wd_smi_set(int on) {
    if (!g_smi) return -1;
    u32 v = inl(g_smi);
    u32 w = on ? (v | SMI_TCO_EN) : (v & ~SMI_TCO_EN);
    outl(g_smi, w);
    u32 r = inl(g_smi);
    int cur = (r & SMI_TCO_EN) ? 1 : 0;
    return cur == (on ? 1 : 0) ? 0 : -1;
}

int wd_status(u16 *tco, u16 *rld, u16 *cnt) {
    if (!g_tco) return -1;
    if (tco) *tco = g_tco;
    if (rld) *rld = inw(g_tco + TCO_RLD);
    if (cnt) *cnt = inw(g_tco + TCO1_CNT);
    return 0;
}

int wd_active(void) { return g_have_tco; }
int wd_reset_armed(void) { return g_reset_armed; }
u16 wd_tco_base(void) { return g_tco; }
u32 wd_gcs_base(void) { return g_gcs; }
u32 wd_gcs_value(void) { return g_gcs ? *(volatile u32 *)(u64)g_gcs : 0; }
u32 wd_smi_value(void) { return g_smi ? inl(g_smi) : 0; }
u16 wd_sts1(void) { return g_tco ? inw(g_tco + TCO1_STS) : 0; }
u16 wd_sts2(void) { return g_tco ? inw(g_tco + TCO2_STS) : 0; }
u16 wd_tmr_init(void) { return g_tco ? inw(g_tco + TCO2_TMR) : 0; }
u16 wd_tco2cnt(void) { return g_tco ? inw(g_tco + TCO2_CNT) : 0; }
u16 wd_boot_sts1(void) { return g_b_sts1; }
u16 wd_boot_sts2(void) { return g_b_sts2; }
u16 wd_boot_tco2(void) { return g_b_tco2; }
u32 wd_boot_smi(void) { return g_b_smi; }
u32 wd_boot_gcs(void) { return g_b_gcs; }
u8 wd_boot_cf9(void) { return g_b_cf9; }
u16 wd_boot_tmr(void) { return g_b_tmr; }
