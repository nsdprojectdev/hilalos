#ifndef APIC_H
#define APIC_H

#include "hilalos.h"

int apic_init(void);
int apic_is_enabled(void);
void irq_eoi(int irq);

u32  apic_local_id(void);
void apic_eoi(void);
void apic_local_enable(void);
int apic_timer_calibrate(u32 *per_10ms);
void apic_timer_start(u32 vector, u32 initial_count);
void apic_send_ipi(u32 dest, u8 vector);
void apic_send_init(u32 dest);
void apic_send_init_deassert(u32 dest);
void apic_send_init_short(void);
void apic_send_init_short_deassert(void);
void apic_send_sipi_short(u8 vector);
u32  apic_esr(void);
void apic_send_sipi(u32 dest, u8 vector);

#endif
