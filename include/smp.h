#ifndef SMP_H
#define SMP_H

#include "hilalos.h"

/* Bring up application processors via MADT + INIT-SIPI-SIPI.
 * v0.1: APs run an idle loop and answer IPIs; no task migration yet. */
int  smp_start(void);
int  smp_cpu_count(void);
int  smp_online_count(void);
int  smp_online_apic_ids(u32 *out, int max);
void smp_ping(void);
void smp_scan(void);
void smp_info(void);

#endif
