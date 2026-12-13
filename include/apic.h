#ifndef APIC_H
#define APIC_H

int apic_init(void);
int apic_is_enabled(void);
void irq_eoi(int irq);

#endif
