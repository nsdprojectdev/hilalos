#ifndef APIC_H
#define APIC_H

#include "hilalos.h"

int apic_init(void);
int apic_is_enabled(void);
void irq_eoi(int irq);

u32  apic_local_id(void);
void apic_eoi(void);
void apic_local_enable(void);
void apic_send_ipi(u32 dest, u8 vector);
void apic_send_init(u32 dest);
void apic_send_sipi(u32 dest, u8 vector);

#endif
