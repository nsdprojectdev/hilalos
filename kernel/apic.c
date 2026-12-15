#include "apic.h"
#include "io.h"
#include "pic.h"

#define MSR_APIC_BASE  0x1B

#define LAPIC_BASE      0xFEE00000UL
#define LAPIC_SVR_OFF   0xF0
#define LAPIC_TPR_OFF   0x80
#define LAPIC_EOI_OFF   0xB0
#define LAPIC_ID_OFF    0x20
#define LAPIC_ICR_LO    0x300
#define LAPIC_ICR_HI    0x310
#define LAPIC_TIMER_OFF 0x320
#define LAPIC_THERM_OFF 0x330
#define LAPIC_PERF_OFF  0x340
#define LAPIC_LINT0_OFF 0x350
#define LAPIC_LINT1_OFF 0x360
#define LAPIC_ERR_OFF   0x370
#define LAPIC_CMCI_OFF  0x2F0

#define IOAPIC_BASE    0xFEC00000UL
#define IOAPIC_REGSEL  0
#define IOAPIC_WIN     0x10

static int apic_ok = 0;

static inline u32 lapic_read(u32 reg) {
    return *(volatile u32 *)(LAPIC_BASE + reg);
}
static inline void lapic_write(u32 reg, u32 val) {
    *(volatile u32 *)(LAPIC_BASE + reg) = val;
}

static inline u32 ioapic_read(u32 reg) {
    *(volatile u32 *)(IOAPIC_BASE + IOAPIC_REGSEL) = reg;
    return *(volatile u32 *)(IOAPIC_BASE + IOAPIC_WIN);
}
static inline void ioapic_write(u32 reg, u32 val) {
    *(volatile u32 *)(IOAPIC_BASE + IOAPIC_REGSEL) = reg;
    *(volatile u32 *)(IOAPIC_BASE + IOAPIC_WIN) = val;
}

/* Per-CPU LAPIC bring-up shared by the BSP and APs. */
static void lapic_setup_local(void) {
    lapic_write(LAPIC_SVR_OFF, 0);
    lapic_write(LAPIC_SVR_OFF, 0x1FF);
    lapic_write(LAPIC_TPR_OFF, 0);
    lapic_write(LAPIC_TIMER_OFF, 0x10000);
    lapic_write(LAPIC_THERM_OFF, 0x10000);
    lapic_write(LAPIC_CMCI_OFF, 0x10000);
    lapic_write(LAPIC_PERF_OFF, 0x10000);
    lapic_write(LAPIC_LINT0_OFF, 0x10000);
    lapic_write(LAPIC_LINT1_OFF, 0x10000);
    lapic_write(LAPIC_ERR_OFF, 0x10000);
}

int apic_init(void) {
    u32 lo, hi;
    pic_mask_all();
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(MSR_APIC_BASE));
    if (!(lo & (1 << 11))) {
        lo |= (1 << 11);
        __asm__ volatile("wrmsr" : : "a"(lo), "d"(hi), "c"(MSR_APIC_BASE));
    }

    lapic_setup_local();

    if (ioapic_read(0) == 0xFFFFFFFF) {
        lapic_write(LAPIC_SVR_OFF, 0);
        lo &= ~(1 << 11);
        __asm__ volatile("wrmsr" : : "a"(lo), "d"(hi), "c"(MSR_APIC_BASE));
        return -1;
    }

    u32 ver = ioapic_read(1);
    int max_redir = (ver >> 16) & 0xFF;
    for (int i = 0; i <= max_redir; i++) {
        ioapic_write(0x10 + 2 * i, 0x00010000);
        ioapic_write(0x10 + 2 * i + 1, 0);
    }
ioapic_write(0x10 + 2 * 2, 0x00000020);
    ioapic_write(0x10 + 2 * 2 + 1, 0);
ioapic_write(0x10 + 2 * 1, 0x00000021);
    ioapic_write(0x10 + 2 * 1 + 1, 0);
ioapic_write(0x10 + 2 * 12, 0x0000002C);
    ioapic_write(0x10 + 2 * 12 + 1, 0);

    apic_ok = 1;
    return 0;
}

int apic_is_enabled(void) {
    return apic_ok;
}

void irq_eoi(int irq) {
    if (apic_ok)
        lapic_write(LAPIC_EOI_OFF, 0);
    else
        pic_eoi(irq);
}

u32 apic_local_id(void) {
    return lapic_read(LAPIC_ID_OFF) >> 24;
}

void apic_eoi(void) {
    lapic_write(LAPIC_EOI_OFF, 0);
}

void apic_local_enable(void) {
    lapic_setup_local();
}

static int icr_wait(void) {
    for (u32 i = 0; i < 1000000u; i++) {
        if (!(lapic_read(LAPIC_ICR_LO) & (1u << 12))) return 0;
        __asm__ volatile("pause");
    }
    return -1;
}

static void icr_send(u32 dest, u32 lo) {
    icr_wait();
    lapic_write(LAPIC_ICR_HI, dest << 24);
    lapic_write(LAPIC_ICR_LO, lo);
}

void apic_send_ipi(u32 dest, u8 vector) {
    icr_send(dest, (u32)vector);          /* fixed, physical, edge */
}

void apic_send_init(u32 dest) {
    icr_send(dest, 0x0000C500u);          /* INIT, assert (level-triggered) */
}

void apic_send_init_deassert(u32 dest) {
    icr_send(dest, 0x00008500u);          /* INIT, deassert (level-triggered) */
}

/* INIT/SIPI to all APICs except self (shorthand=2), dest ignored. */
void apic_send_init_short(void) {
    icr_send(0, 0x00084500u);             /* shorthand 2<<18 | INIT assert */
}

void apic_send_init_short_deassert(void) {
    icr_send(0, 0x00080500u);
}

void apic_send_sipi_short(u8 vector) {
    icr_send(0, 0x00084600u | vector);    /* shorthand 2<<18 | SIPI */
}

u32 apic_esr(void) {
    lapic_write(0x280, 0);                /* ESR: trigger update */
    return lapic_read(0x280);
}

void apic_send_sipi(u32 dest, u8 vector) {
    icr_send(dest, 0x00004600u | vector); /* startup IPI */
}
