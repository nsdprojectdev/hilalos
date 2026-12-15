#include "smp.h"
#include "acpi.h"
#include "lowmem.h"
#include "apic.h"
#include "idt.h"
#include "paging.h"
#include "task.h"

#define SMP_MAX_CPUS   8
#define AP_TRAMP_BASE  LOWMEM_SMP_TRAMPOLINE_ADDR
#define AP_TRAMP_VEC   LOWMEM_SMP_TRAMPOLINE_VEC
#define SMP_IPI_VEC    0x40
#define AP_TIMER_VEC   0xE1

extern void isr_ap_timer_preempt(void);
static u32 ap_timer_count;   /* LAPIC initial count for ~10 ms, 0 = off */

/* C globals read by ap_tramp.S after the mode switches.  The BSP sets
 * them before each SIPI and waits for the AP to come online. */
volatile u64 smp_ap_cr3;
volatile u64 smp_ap_stack;
volatile u64 smp_ap_cpu;
volatile u64 smp_ap_stagep;      /* &ap_stage[i], written by the trampoline */

extern volatile u64 tick;
extern u8 ap_tramp_start[], ap_tramp_end[];
extern u64 gdt[];

static u32 cpu_apic_ids[SMP_MAX_CPUS];
/* Raw MADT entries for diagnostics. */
static u8 madt_type[24], madt_len[24], madt_b2[24], madt_b3[24];
static u32 madt_flags[24];
static int madt_n;
static int ap_probe_id[SMP_MAX_CPUS];
static int cpu_count;
static int probed;
static int started;
static volatile int online[SMP_MAX_CPUS];
static volatile u64 ipi_count[SMP_MAX_CPUS];
/* Bring-up stage per CPU: 0=never entered, 2=PM32 reached,
 * 3=long mode reached, 4=C entry (ap_seen_id valid). */
static volatile u8 ap_stage[SMP_MAX_CPUS];
static volatile u32 ap_seen_id[SMP_MAX_CPUS];
static volatile u32 ap_esr_init;
static volatile u32 ap_esr_sipi1;
static volatile u32 ap_esr_sipi2;

static u8 ap_stacks[SMP_MAX_CPUS][16384] __attribute__((aligned(16)));

extern void ser_puts(const char *s);
extern void ser_putc(char c);
extern void ser_dec(u64 v);
extern void ser_hex(u64 v);

static int sum_ok(const u8 *p, u32 len) {
    u8 sum = 0;
    for (u32 i = 0; i < len; i++) sum = (u8)(sum + p[i]);
    return sum == 0;
}

static void delay_ticks(u32 n) {
    u64 t0 = tick;
    u64 guard = 0;
    while (tick - t0 < n) {
        __asm__ volatile("pause");
        if (++guard > 500000000ULL) break;
    }
}

/* Parse the ACPI MADT into the CPU APIC-ID list. */
static int smp_probe(void) {
    if (probed) return cpu_count;
    probed = 1;
    cpu_count = 0;
    u64 madt = acpi_find_table("APIC");
    if (!madt || madt >= 0x100000000ULL) return 0;
    const u8 *p = (const u8 *)(unsigned long long)madt;
    u32 len = *(const u32 *)(p + 4);
    if (len < 44 || len > (1u << 20) || !sum_ok(p, len)) return 0;

    for (u32 off = 44; off + 2 <= len; ) {
        u8 type = p[off];
        u8 elen = p[off + 1];
        if (elen < 2 || off + elen > len) break;
        if (madt_n < 24) {
            madt_type[madt_n] = type;
            madt_len[madt_n] = elen;
            madt_b2[madt_n] = elen >= 3 ? p[off + 2] : 0;
            madt_b3[madt_n] = elen >= 4 ? p[off + 3] : 0;
            madt_flags[madt_n] = elen >= 8 ? *(const u32 *)(p + off + 4) : 0;
            madt_n++;
        }
        if (type == 0 && elen >= 8) {          /* processor local APIC */
            u32 flags = *(const u32 *)(p + off + 4);
            if ((flags & 1u) && cpu_count < SMP_MAX_CPUS)
                /* entry+2 = processor id, entry+3 = local APIC id */
                cpu_apic_ids[cpu_count++] = p[off + 3];
        }
        off += elen;
    }
    return cpu_count;
}

__attribute__((interrupt)) static void smp_ipi_isr(void *frame) {
    (void)frame;
    u32 id = apic_local_id();
    for (int i = 0; i < cpu_count; i++)
        if (cpu_apic_ids[i] == id) ipi_count[i]++;
    apic_eoi();
}

__attribute__((interrupt)) static void smp_spurious_isr(void *frame) {
    (void)frame;
}

/* First C code on an AP.  Runs on its private 16 KB stack. */
void ap_entry64(u64 cpu) {
    idt_init();
    apic_local_enable();
    u32 id = apic_local_id();
    int idx = (int)cpu;
    if (idx < 0 || idx >= SMP_MAX_CPUS) idx = -1;
    if (idx >= 0) { ap_stage[idx] = 4; ap_seen_id[idx] = id; }
    for (int i = 0; i < cpu_count; i++)
        if (i == idx || cpu_apic_ids[i] == id) online[i] = 1;
    if (ap_timer_count)
        apic_timer_start(AP_TIMER_VEC, ap_timer_count);
    /* Stage 2: run homed tasks on this AP.  Dispatch picks under
     * the scheduler spinlock; idle polls back off by 2 ticks so
     * the AP does not hammer the lock against the BSP. */
    for (;;) {
        task_t *t = task_pick_for_cpu((int)id);
        if (t) {
            task_ap_resume(t);
            continue;
        }
        u64 t0 = tick;
        while (tick - t0 < 2) __asm__ volatile("pause" ::: "memory");
    }
}

int smp_start(void) {
    if (started) return smp_online_count();
    if (!apic_is_enabled()) return -1;
    if (smp_probe() <= 0) return -1;

    /* Vector 0x40 for IPIs, 0xFF for LAPIC spurious interrupts. */
    idt_set(SMP_IPI_VEC, (u64)smp_ipi_isr, 0xE, 0);
    idt_set(0xFF, (u64)smp_spurious_isr, 0xE, 0);
    idt_set(AP_TIMER_VEC, (u64)isr_ap_timer_preempt, 0xE, 0);
    /* Calibrate the LAPIC timer once on the BSP (before SIPIs so
     * APs read a stable count); failure just leaves APs
     * cooperative-only. */
    ap_timer_count = 0;
    apic_timer_calibrate(&ap_timer_count);

    u32 bsp = apic_local_id();
    for (int i = 0; i < SMP_MAX_CPUS; i++) {
        ap_seen_id[i] = 0xFFFFFFFFu;
        ap_probe_id[i] = -1;
    }
    for (int i = 0; i < cpu_count; i++)
        if (cpu_apic_ids[i] == bsp) {
            online[i] = 1;
            ap_stage[i] = 4;
            ap_seen_id[i] = bsp;
        }

    u32 size = (u32)(ap_tramp_end - ap_tramp_start);
    if (size == 0 || size > 0x1000) return -1;
    u8 *dst = (u8 *)(unsigned long long)AP_TRAMP_BASE;
    for (u32 i = 0; i < size; i++) dst[i] = ap_tramp_start[i];

    smp_ap_cr3 = paging_pml4_phys();

    for (int i = 0; i < cpu_count; i++) {
        if (online[i]) continue;
        smp_ap_stack = (u64)(ap_stacks[i] + sizeof(ap_stacks[i]));
        smp_ap_cpu = (u64)i;
        smp_ap_stagep = (u64)&ap_stage[i];
        __asm__ volatile("mfence" ::: "memory");
        apic_send_init(cpu_apic_ids[i]);
        delay_ticks(10);                      /* long INIT assert */
        ap_esr_init = apic_esr();
        apic_send_init_deassert(cpu_apic_ids[i]);
        delay_ticks(5);
        apic_send_sipi(cpu_apic_ids[i], AP_TRAMP_VEC);
        delay_ticks(5);
        ap_esr_sipi1 = apic_esr();
        apic_send_sipi(cpu_apic_ids[i], AP_TRAMP_VEC);
        delay_ticks(5);
        ap_esr_sipi2 = apic_esr();
        u64 t0 = tick;
        while (!online[i] && tick - t0 < 100)
            __asm__ volatile("pause");
    }

    started = 1;
    return smp_online_count();
}

/* Diagnostic: for each still-offline slot, try INIT/SIPI against
 * candidate APIC ids 1..15 looking for a CPU that actually enters
 * the trampoline.  Records the answering id in ap_probe_id. */
void smp_scan(void) {
    if (!started && smp_start() < 0) return;
    u32 bsp = apic_local_id();
    static const u32 cands[] = { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,130,131 };
    for (int i = 0; i < cpu_count; i++) {
        if (online[i]) continue;
        for (unsigned ci = 0; ci < sizeof(cands)/sizeof(cands[0]) && !online[i]; ci++) {
            u32 cand = cands[ci];
            if (cand == bsp) continue;
            ap_stage[i] = 0;
            ap_seen_id[i] = 0xFFFFFFFFu;
            smp_ap_stack = (u64)(ap_stacks[i] + sizeof(ap_stacks[i]));
            smp_ap_cpu = (u64)i;
            smp_ap_stagep = (u64)&ap_stage[i];
            __asm__ volatile("mfence" ::: "memory");
            apic_send_init(cand);
            delay_ticks(2);
            apic_send_init_deassert(cand);
            delay_ticks(1);
            apic_send_sipi(cand, AP_TRAMP_VEC);
            delay_ticks(1);
            apic_send_sipi(cand, AP_TRAMP_VEC);
            u64 t0 = tick;
            while (!online[i] && ap_stage[i] == 0 && tick - t0 < 100)
                __asm__ volatile("pause");
            if (ap_stage[i] > 0 && !online[i]) {
                u64 t1 = tick;
                while (!online[i] && tick - t1 < 100)
                    __asm__ volatile("pause");
            }
            ap_probe_id[i] = (int)cand;
            if (online[i]) break;
        }
        if (!online[i]) {
            /* last resort: shorthand INIT/SIPI to all but self */
            ap_stage[i] = 0;
            ap_seen_id[i] = 0xFFFFFFFFu;
            smp_ap_stack = (u64)(ap_stacks[i] + sizeof(ap_stacks[i]));
            smp_ap_cpu = (u64)i;
            smp_ap_stagep = (u64)&ap_stage[i];
            __asm__ volatile("mfence" ::: "memory");
            apic_send_init_short();
            delay_ticks(2);
            apic_send_init_short_deassert();
            delay_ticks(1);
            apic_send_sipi_short(AP_TRAMP_VEC);
            delay_ticks(1);
            apic_send_sipi_short(AP_TRAMP_VEC);
            u64 t0 = tick;
            while (!online[i] && ap_stage[i] == 0 && tick - t0 < 100)
                __asm__ volatile("pause");
            ap_probe_id[i] = 100; /* shorthand */
        }
    }
}

int smp_cpu_count(void) {    smp_probe();
    return cpu_count;
}

int smp_online_count(void) {
    int n = 0;
    for (int i = 0; i < cpu_count; i++)
        if (online[i]) n++;
    return n;
}

/* APIC ids of online CPUs (BSP first when present). */
int smp_online_apic_ids(u32 *out, int max) {
    int n = 0;
    u32 bsp = apic_is_enabled() ? apic_local_id() : 0;
    for (int i = 0; i < cpu_count && n < max; i++)
        if (online[i] && cpu_apic_ids[i] == bsp) out[n++] = cpu_apic_ids[i];
    for (int i = 0; i < cpu_count && n < max; i++)
        if (online[i] && cpu_apic_ids[i] != bsp) out[n++] = cpu_apic_ids[i];
    return n;
}

void smp_ping(void) {
    if (!started) return;
    u32 self = apic_local_id();
    for (int i = 0; i < cpu_count; i++) {
        if (!online[i] || cpu_apic_ids[i] == self) continue;
        apic_send_ipi(cpu_apic_ids[i], SMP_IPI_VEC);
    }
}

void smp_info(void) {
    smp_probe();
    u32 ecx = 0, msr_lo = 0, msr_hi = 0, edx1 = 0, maxleaf = 0, cores = 0, ncidx = 255;
    u32 l1ebx = 0, l4eax = 0;
    __asm__ volatile("cpuid" : "=a"(msr_hi), "=b"(l1ebx), "=c"(ecx), "=d"(edx1) : "a"(1));
    __asm__ volatile("rdmsr" : "=a"(msr_lo), "=d"(msr_hi) : "c"(0x1B));
    {
        u32 ml2 = 0, ec2 = 0;
        __asm__ volatile("cpuid" : "=a"(maxleaf) : "a"(0) : "ebx", "ecx", "edx");
        __asm__ volatile("cpuid" : "=a"(ml2) : "a"(0x80000000u) : "ebx", "ecx", "edx");
        if (ml2 >= 0x80000008u) {
            __asm__ volatile("cpuid" : "=c"(ec2) : "a"(0x80000008u) : "ebx", "edx");
            cores = (ec2 & 0xFFu) + 1;
            ncidx = ec2 & 0xFFu;
        }
        if (maxleaf >= 4) {
            u32 dum_ebxx = 0;
            __asm__ volatile("cpuid" : "=a"(l4eax), "=b"(dum_ebxx) : "a"(4), "c"(0) : "edx");
        }
    }
    ser_puts("SMP: cpus=");
    ser_dec((u64)cpu_count);
    ser_puts(" online=");
    ser_dec((u64)smp_online_count());
    ser_puts(" bsp_apic=");
    ser_dec(apic_local_id());
    ser_puts(" x2apic=");
    ser_dec((ecx >> 21) & 1);
    ser_puts(" msr1b_lo=");
    ser_hex(msr_lo);
    ser_puts(" esr=");
    ser_hex(apic_esr());
    ser_puts(" cores=");
    ser_dec(cores);
    ser_puts(" ncid=");
    ser_dec(ncidx);
    ser_puts(" l4cores=");
    ser_dec(((l4eax >> 26) & 0x3F) + 1);
    ser_puts(" maxids=");
    ser_dec((l1ebx >> 16) & 0xFF);
    ser_puts(" initid=");
    ser_dec((edx1 >> 24) & 0xF);
    ser_puts(" esrI=");
    ser_hex(ap_esr_init);
    ser_puts(" esrS1=");
    ser_hex(ap_esr_sipi1);
    ser_puts(" esrS2=");
    ser_hex(ap_esr_sipi2);
    (void)maxleaf;
    ser_putc('\n');
    for (int i = 0; i < cpu_count; i++) {
        ser_puts("  cpu");
        ser_dec((u64)i);
        ser_puts(" apic=");
        ser_dec(cpu_apic_ids[i]);
        ser_puts(online[i] ? " online" : " offline");
        ser_puts(" ipi=");
        ser_dec(ipi_count[i]);
        ser_puts(" stage=");
        ser_dec(ap_stage[i]);
        ser_puts(" seen=");
        if (ap_seen_id[i] == 0xFFFFFFFFu) ser_putc('-');
        else ser_dec(ap_seen_id[i]);
        ser_puts(" via=");
        if (ap_probe_id[i] < 0) ser_putc('-');
        else ser_dec((u64)ap_probe_id[i]);
        ser_putc('\n');
    }
    for (int k = 0; k < madt_n; k++) {
        ser_puts("  madt#");
        ser_dec((u64)k);
        ser_puts(" t=");
        ser_dec(madt_type[k]);
        ser_puts(" len=");
        ser_dec(madt_len[k]);
        ser_puts(" b2=");
        ser_dec(madt_b2[k]);
        ser_puts(" b3=");
        ser_dec(madt_b3[k]);
        ser_puts(" f=");
        ser_hex(madt_flags[k]);
        ser_putc('\n');
    }
}
