#ifndef ARCH_H
#define ARCH_H

#include "hilalos.h"

/* ------------------------------------------------------------------ *
 * Architecture coupling layer (HAL v1).
 *
 * Kernel code must not sprinkle raw architecture asm (cli/sti/
 * pause/hlt, port IO) through portable logic.  This header is the
 * single place those primitives are spelled for the current
 * target (x86-64).  The RISC-V backend will provide the same
 * names with RISC-V encodings (csr interrupt control, wfi,
 * MMIO instead of port IO) without callers changing.
 *
 * Deliberately NOT covered here (still arch-bound, see
 * docs/PORTING.md for the full inventory): interrupt entry/exit
 * and context-switch asm, paging, APIC/SMP bring-up, the boot
 * chain (stage1/stage2), and device drivers that talk to
 * x86-only hardware (VGA text, PS/2, PIC, UHCI...).  Those are
 * the port surface a RISC-V backend reimplements.
 * ------------------------------------------------------------------ */

static inline void arch_cli(void) {
    __asm__ volatile("cli" ::: "memory");
}

static inline void arch_sti(void) {
    __asm__ volatile("sti" ::: "memory");
}

static inline void arch_hlt(void) {
    __asm__ volatile("hlt");
}

/* Halt with interrupts masked (dead-wait in panic/exit paths). */
static inline void arch_cli_hlt(void) {
    __asm__ volatile("cli; hlt");
}

/* Idle wait with interrupts on (AP idle loops, delay polls). */
static inline void arch_sti_hlt(void) {
    __asm__ volatile("sti; hlt");
}

/* Spin hint. */
static inline void arch_pause(void) {
    __asm__ volatile("pause" ::: "memory");
}

/* x86 port-mapped IO (RISC-V backend: MMIO window accesses). */
static inline u8 arch_inb(u16 port) {
    u8 v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void arch_outb(u16 port, u8 v) {
    __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port));
}

/* Store/load ordering (x86 TSO makes most of this cheap; the
 * explicit fences keep the intent portable). */
static inline void arch_wmb(void) {
    __asm__ volatile("mfence" ::: "memory");
}

static inline void arch_rmb(void) {
    __asm__ volatile("lfence" ::: "memory");
}

#endif
